"""Local NOXON 90elf BCD inspection and a synthetic single-slot NOR model."""

import argparse
from dataclasses import dataclass
from datetime import datetime
from hashlib import sha256
from io import BytesIO
import json
from pathlib import Path
from struct import unpack_from
from typing import Mapping
from zipfile import BadZipFile, ZipFile
from zlib import crc32, error as CompressionError


BOARD = "TerraTec NOXON 90elf, Modell 36, Hardwarefamilie 13063"
MODEL = 36
HARDWARE = 13063
STOCK_HASH = "584ad8210cd0f266a49f0801d0c0f1f36b39c4b25132ead2d097a601e8d9b942"
T08_HASH = "78a8b2a46822f1970714cb43b3d4b768352f9b3cf081697b9e20c07ed06765b9"
HEADER_SIZE = 0xB8
HEADER_CRC_SIZE = 0xB0
PART_HEADER_SIZE = 0x80
SECTOR_SIZE = 0x10000
FLASH_SIZE = 0x800000
MAX_BCD_SIZE = 4_747_904
MAX_UPLOAD_SIZE = 2 * MAX_BCD_SIZE
ERASED = b"\xff" * SECTOR_SIZE
BOOT_SECTORS = (0, *range(5, 20))


class PackageError(ValueError):
    """Malformed or unapproved update file."""


@dataclass(frozen=True, slots=True)
class Partition:
    name: str
    header_offset: int
    encoded_base: int
    first_sector: int
    last_sector: int

    @property
    def base(self) -> int:
        return self.first_sector * SECTOR_SIZE

    @property
    def max_payload(self) -> int:
        return (self.last_sector - self.first_sector + 1) * SECTOR_SIZE - PART_HEADER_SIZE


# The supported test footprint is deliberately limited to the proven T08
# app/resources span and the known factory configuration sector.
APPLICATION = Partition("Anwendung", 0x30, 0x140000, 20, 72)
CONFIG = Partition("Werkseinstellungen", 0x50, 0, 2, 2)
RESOURCES = Partition("Ressourcen", 0x70, 0x640000, 100, 110)
PARTITIONS = (APPLICATION, CONFIG, RESOURCES)
WEB_LENGTH_FIELD = 0x94
WEB_PREFIX_SIZE = 0x3EDC8
WEB_SUFFIX_SIZE = 0xA108
KNOWN_WEB_SIZE = 0x63ECC
# All checked packages share these fields except for a separately verified
# length of the embedded web directory when only that directory changes.
KNOWN_HEADER_FIELDS = (
    (0x24, (0x7F510,)),
    (0x40, (0x500000, 0, 0, 0)),
    (0x60, (0x10000, 0, 0, 0)),
    (0x80, (0x1BFFFF, 0, 0, 0, WEB_PREFIX_SIZE)),
    (0x98, (WEB_SUFFIX_SIZE, 0, 0, 0, 0, 0)),
)


@dataclass(frozen=True, slots=True)
class Segment:
    partition: Partition
    file_offset: int
    payload: bytes

    @property
    def sectors(self) -> range:
        last = (self.partition.base + PART_HEADER_SIZE + len(self.payload) - 1) // SECTOR_SIZE
        return range(self.partition.first_sector, last + 1)


@dataclass(frozen=True, slots=True)
class Package:
    kind: str
    build: int
    timestamp: str
    digest: str
    size: int
    segments: tuple[Segment, ...]


def _bcd_from_upload(blob: bytes) -> bytes:
    if len(blob) > MAX_UPLOAD_SIZE:
        raise PackageError("Datei ist zu groß.")
    if not blob.startswith(b"PK\x03\x04"):
        return blob
    try:
        with ZipFile(BytesIO(blob)) as archive:
            members = [member for member in archive.infolist()
                       if not member.is_dir() and member.filename.lower().endswith(".bcd")]
            if len(members) != 1 or members[0].file_size > MAX_BCD_SIZE:
                raise PackageError("ZIP muss genau eine BCD in zulässiger Größe enthalten.")
            with archive.open(members[0]) as member:
                return member.read(MAX_BCD_SIZE + 1)
    except (BadZipFile, RuntimeError, EOFError, NotImplementedError, OSError, CompressionError) as exc:
        raise PackageError("BCD aus ZIP konnte nicht gelesen werden.") from exc


def read_package(blob: bytes, *, project_hashes: Mapping[str, str] | None = None,
                 verified_web_sizes: Mapping[str, int] | None = None) -> Package:
    """Validate a BCD or ZIP locally.

    An adjusted web size is accepted only for an exact release digest whose
    directory has already been compared with the known image.
    """
    data = _bcd_from_upload(blob)
    if not HEADER_SIZE <= len(data) <= MAX_BCD_SIZE:
        raise PackageError("BCD-Größe liegt außerhalb des geprüften Bereichs.")
    if data[:8] != b"bCoD\x01\x00\x00\x00" or data[0xB0:HEADER_SIZE] != b"DMP 3.x\x00":
        raise PackageError("BCD-Kennung wird nicht unterstützt.")
    model, build, hardware, _, version, header_crc = unpack_from("<6I", data, 0x18)
    if (model, hardware, version) != (MODEL, HARDWARE, 2) or not build:
        raise PackageError("BCD passt nicht zum NOXON 90elf Modell 36 und Format 2.")
    if crc32(data[:0x2C] + bytes(4) + data[0x30:HEADER_CRC_SIZE]) != header_crc:
        raise PackageError("Prüfsumme des BCD-Kopfs stimmt nicht.")
    if any(unpack_from(f"<{len(fields)}I", data, start) != fields
           for start, fields in KNOWN_HEADER_FIELDS):
        raise PackageError("Zusätzliche Metadaten entsprechen keinem geprüften BCD-Kopf.")
    digest = sha256(data).hexdigest()
    accepted_web_size = (verified_web_sizes or {}).get(digest, KNOWN_WEB_SIZE)
    if (digest == STOCK_HASH or digest not in (project_hashes or {})) and accepted_web_size != KNOWN_WEB_SIZE:
        raise PackageError("Geänderter Webbereich braucht einen geprüften Paket-Hash.")
    (web_size,) = unpack_from("<I", data, WEB_LENGTH_FIELD)
    (resource_size,) = unpack_from("<I", data, RESOURCES.header_offset + 8)
    if (web_size != accepted_web_size or not web_size or web_size % 4 or
            WEB_PREFIX_SIZE + web_size + WEB_SUFFIX_SIZE != resource_size):
        raise PackageError("Web-Metadaten entsprechen keinem geprüften Ressourcenbereich.")
    try:
        stamp = data[8:22].decode("ascii")
        if not stamp.isdecimal() or data[22:24] != b"  ":
            raise ValueError
        timestamp = datetime.strptime(stamp, "%Y%m%d%H%M%S").isoformat(sep=" ")
    except ValueError as exc:
        raise PackageError("Zeitstempel im BCD-Kopf ist ungültig.") from exc

    cursor = HEADER_SIZE
    segments = []
    for partition in PARTITIONS:
        offset, base, size, expected_crc = unpack_from("<4I", data, partition.header_offset)
        if base != partition.encoded_base or not 1 <= size <= partition.max_payload:
            raise PackageError(f"{partition.name} liegt außerhalb der zulässigen Zielsektoren.")
        if offset != cursor or size > len(data) - offset:
            raise PackageError(f"Ungültiger Dateibereich für {partition.name}.")
        payload = data[offset:offset + size]
        if crc32(payload) != expected_crc:
            raise PackageError(f"Prüfsumme für {partition.name} stimmt nicht.")
        segments.append(Segment(partition, offset, payload))
        cursor += size
    padding = data[cursor:]
    if len(padding) >= 1024 or any(byte != 0xff for byte in padding):
        raise PackageError("BCD endet mit unerwarteten Daten.")

    if digest == STOCK_HASH:
        kind = "Original 6921"
    elif project_hashes is not None and digest in project_hashes:
        kind = project_hashes[digest]
    else:
        raise PackageError("Die SHA-256-Prüfsumme gehört zu keiner freigegebenen Firmwaredatei.")
    return Package(kind, build, timestamp, digest, len(data), tuple(segments))


def load_package(path: Path | str, *, project_hashes: Mapping[str, str] | None = None) -> Package:
    with Path(path).open("rb") as package:
        return read_package(package.read(MAX_UPLOAD_SIZE + 1), project_hashes=project_hashes)


def inspection(package: Package) -> dict:
    """Serialize only safe facts for the simulator's browser."""
    return {
        "kind": package.kind,
        "board": BOARD,
        "build": package.build,
        "timestamp": package.timestamp,
        "sha256": package.digest,
        "size": package.size,
        "segments": [
            {"name": segment.partition.name, "first_sector": segment.sectors.start,
             "last_sector": segment.sectors.stop - 1, "size": len(segment.payload)}
            for segment in package.segments
        ],
    }


def inspect_for_browser(blob: bytes, *, project_hashes: Mapping[str, str] | None = None) -> dict:
    return inspection(read_package(blob, project_hashes=project_hashes))


@dataclass(frozen=True, slots=True)
class RecoveryState:
    bootable: bool
    recovery_available: bool
    installed: str | None
    events: tuple[str, ...]


class RecoveryModel:
    """A synthetic single app slot. It only changes a bytearray in RAM."""

    def __init__(self, installed_package: Package):
        self._data = bytearray(b"\xff" * FLASH_SIZE)
        for sector in range(APPLICATION.first_sector):
            start = sector * SECTOR_SIZE
            self._data[start:start + SECTOR_SIZE] = bytes([sector]) * SECTOR_SIZE
        self._boot_reference = self.boot_digest()
        self._resource_end = RESOURCES.first_sector
        self._installed = None
        self.install(installed_package)

    def boot_digest(self) -> str:
        return sha256(b"".join(self.sector_bytes(sector) for sector in BOOT_SECTORS)).hexdigest()

    def sector_bytes(self, sector: int) -> bytes:
        if not 0 <= sector < FLASH_SIZE // SECTOR_SIZE:
            raise ValueError("Sektor liegt außerhalb des NOR.")
        start = sector * SECTOR_SIZE
        return bytes(self._data[start:start + SECTOR_SIZE])

    @property
    def state(self) -> RecoveryState:
        return RecoveryState(self._installed is not None, self.boot_digest() == self._boot_reference,
                             self._installed, ())

    def install(self, package: Package, *, interrupt_after: int | None = None) -> RecoveryState:
        """Model writing via recovery; interrupt after N completed actions."""
        if interrupt_after is not None and interrupt_after < 0:
            raise ValueError("Unterbrechung benötigt eine nichtnegative Schrittnummer.")
        if not self.state.recovery_available:
            raise RuntimeError("Das Bootloader-Abbild im Modell ist beschädigt.")
        if tuple(segment.partition for segment in package.segments) != PARTITIONS or any(
                not 1 <= len(segment.payload) <= segment.partition.max_payload
                for segment in package.segments
        ):
            raise PackageError("Ungültiger Partitionsplan.")

        actions = ["invalidate-app"]
        writes: list[tuple[str, int, bytes]] = []
        new_resource_end = self._resource_end
        for segment in package.segments:
            partition = segment.partition
            # Synthetic header. The model never emits hardware bytes.
            contents = self._model_header(package, segment) + segment.payload
            end = segment.sectors.stop
            if partition == RESOURCES:
                new_resource_end = end
                end = max(end, self._resource_end)
            for sector in range(segment.sectors.start, end):
                writes.append(("erase", sector, b""))
                offset = (sector - segment.sectors.start) * SECTOR_SIZE
                chunk = contents[offset:offset + SECTOR_SIZE]
                if chunk:
                    writes.append(("program", sector, chunk))
        for operation, sector, _ in writes:
            actions.append(f"{operation}-S{sector}")
        actions.extend(("verify-readback", "commit-app"))
        completed: list[str] = []
        for index, action in enumerate(actions):
            if interrupt_after == index:
                completed.append("power-loss")
                break
            if action == "invalidate-app":
                self._installed = None
                # Track the largest possible footprint if this transfer is interrupted.
                self._resource_end = max(new_resource_end, self._resource_end)
            elif action == "verify-readback":
                for segment in package.segments:
                    start = segment.partition.base
                    expected = self._model_header(package, segment) + segment.payload
                    if self._data[start:start + len(expected)] != expected:
                        raise RuntimeError("Lesekontrolle im NOR-Modell fehlgeschlagen.")
            elif action == "commit-app":
                self._installed = package.kind
                self._resource_end = new_resource_end
            else:
                operation, sector, chunk = writes[index - 1]
                self._write_sector(operation, sector, chunk)
            completed.append(action)
        snapshot = self.state
        return RecoveryState(snapshot.bootable, snapshot.recovery_available, snapshot.installed,
                             tuple(completed))

    @staticmethod
    def _model_header(package: Package, segment: Segment) -> bytes:
        marker = f"MODEL {package.digest} {segment.partition.first_sector}".encode("ascii")
        return marker.ljust(PART_HEADER_SIZE, b"\xff")

    def _write_sector(self, operation: str, sector: int, chunk: bytes) -> None:
        if not any(part.first_sector <= sector <= part.last_sector for part in PARTITIONS):
            raise RuntimeError("Schreibversuch außerhalb des Modellbereichs.")
        start = sector * SECTOR_SIZE
        if operation == "erase":
            self._data[start:start + SECTOR_SIZE] = ERASED
        else:
            if len(chunk) > SECTOR_SIZE or self._data[start:start + len(chunk)] != ERASED[:len(chunk)]:
                raise RuntimeError("Programmierung erfordert einen gelöschten Abschnitt.")
            self._data[start:start + len(chunk)] = chunk


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file", type=Path)
    parser.add_argument("--test-t08", action="store_true", help="Auch den bekannten T08-Testbuild zulassen")
    args = parser.parse_args()
    try:
        allowed = {T08_HASH: "Testbuild T08"} if args.test_t08 else None
        package = load_package(args.file, project_hashes=allowed)
        print(json.dumps(inspection(package), indent=2, ensure_ascii=False))
    except (OSError, PackageError) as exc:
        parser.exit(1, f"{exc}\n")


if __name__ == "__main__":
    main()
