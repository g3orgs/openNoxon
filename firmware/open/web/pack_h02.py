#!/usr/bin/env python3
"""Rebuild the H01 web directory with an openNoxon /index.asp."""

import argparse
from datetime import datetime
from hashlib import sha256
from pathlib import Path
import re
from struct import Struct, pack_into
import sys
from zlib import crc32

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from update.recovery import (
    HEADER_CRC_SIZE, HEADER_SIZE, MAX_BCD_SIZE, RESOURCES, read_package,
)


H01_HASH = "868e9dd5b0d00c20deb3e825d77bc062a495ef4d072d11175f8cf6c9ff13d39f"
H01_PATH = Path(__file__).resolve().parents[1] / "hardware-test/build/openNoxon-6921-H01.bcd"
ROOT_PATH = b"/index.asp"
STOCK_ROOT_SIZE = 1149
STOCK_ROOT_SHA = "37aaf754de7dd6e56c712dceb0b5017c2ea873e8be0d2549061a331d495a060b"
WEB_START = 0x3EDC8
STOCK_WEB_SIZE = 0x63ECC
TRAILER_SIZE = 0xA108
FILE_COUNT = 88
DIRECTORY = Struct("<III")
PATH = re.compile(rb"/[A-Za-z0-9._/-]+")
ROOT_BODY_MAX = STOCK_ROOT_SIZE + RESOURCES.max_payload - (
    WEB_START + STOCK_WEB_SIZE + TRAILER_SIZE
)


class WebPackageError(ValueError):
    """The resource directory or package differs from the verified layout."""


def parse_web(block: bytes) -> tuple[tuple[bytes, bytes], ...]:
    directory_end = (FILE_COUNT + 1) * DIRECTORY.size
    data_end = len(block) - 3
    if data_end <= directory_end or len(block) % 4:
        raise WebPackageError("Webbereich hat eine ungültige Länge.")
    if block[directory_end - DIRECTORY.size:directory_end] != bytes(DIRECTORY.size):
        raise WebPackageError("Ende des Web-Dateiverzeichnisses fehlt.")

    cursor = directory_end
    entries = []
    seen = set()
    for index in range(FILE_COUNT):
        path_offset, body_offset, size = DIRECTORY.unpack_from(block, index * DIRECTORY.size)
        if not (path_offset == cursor < body_offset <= body_offset + size < data_end):
            raise WebPackageError(f"Webdatei {index} liegt außerhalb des erwarteten Bereichs.")
        name = block[path_offset:body_offset - 1]
        if (block[body_offset - 1] or block[body_offset + size] or
                not PATH.fullmatch(name) or name in seen):
            raise WebPackageError(f"Dateiname oder Abschluss von Webdatei {index} ist ungültig.")
        entries.append((name, block[body_offset:body_offset + size]))
        seen.add(name)
        cursor = body_offset + size + 1
    if cursor != data_end or block[data_end:] != bytes(3):
        raise WebPackageError("Ende des Webbereichs hat ein unerwartetes Format.")
    return tuple(entries)


def serialize_web(entries: tuple[tuple[bytes, bytes], ...]) -> bytes:
    if len(entries) != FILE_COUNT:
        raise WebPackageError("Web-Dateiverzeichnis enthält eine unerwartete Anzahl an Dateien.")
    directory = bytearray((FILE_COUNT + 1) * DIRECTORY.size)
    bodies = bytearray()
    for index, (name, body) in enumerate(entries):
        path_offset = len(directory) + len(bodies)
        body_offset = path_offset + len(name) + 1
        DIRECTORY.pack_into(directory, index * DIRECTORY.size, path_offset, body_offset, len(body))
        bodies += name + b"\0" + body + b"\0"
    return bytes(directory + bodies + bytes(3))


def validate_html(html: bytes) -> bytes:
    if not html or len(html) > ROOT_BODY_MAX or b"\0" in html:
        raise WebPackageError(f"Startseite muss 1 bis {ROOT_BODY_MAX} Byte ohne NUL enthalten.")
    try:
        html.decode("utf-8")
    except UnicodeDecodeError as exc:
        raise WebPackageError("Startseite muss UTF-8 verwenden.") from exc
    # Keep the trailing locale block word-aligned, without modifying its bytes.
    return html + b" " * ((STOCK_ROOT_SIZE - len(html)) % 4)


def pack_resources(resources: bytes, html: bytes) -> tuple[bytes, int]:
    if len(resources) != WEB_START + STOCK_WEB_SIZE + TRAILER_SIZE:
        raise WebPackageError("Der Umfang der H01-Ressourcen stimmt nicht.")
    stock_web_end = WEB_START + STOCK_WEB_SIZE
    stock_entries = parse_web(resources[WEB_START:stock_web_end])
    original = dict(stock_entries).get(ROOT_PATH, b"")
    if len(original) != STOCK_ROOT_SIZE or sha256(original).hexdigest() != STOCK_ROOT_SHA:
        raise WebPackageError("Das originale /index.asp entspricht nicht H01.")
    root = validate_html(html)
    updated = tuple((path, root if path == ROOT_PATH else body) for path, body in stock_entries)
    web = serialize_web(updated)
    packed = resources[:WEB_START] + web + resources[stock_web_end:]
    if len(packed) > RESOURCES.max_payload:
        raise WebPackageError("Ressourcen überschreiten Sektor 110.")
    return packed, len(web)


def validate_stamp(stamp: str) -> bytes:
    if not re.fullmatch(r"[0-9]{14}", stamp):
        raise WebPackageError("Zeitstempel muss YYYYMMDDhhmmss verwenden.")
    try:
        datetime.strptime(stamp, "%Y%m%d%H%M%S")
    except ValueError as exc:
        raise WebPackageError("Zeitstempel ist kein gültiges Datum.") from exc
    return stamp.encode("ascii")


def build_h02(base: bytes, html: bytes, stamp: str) -> bytes:
    if sha256(base).hexdigest() != H01_HASH:
        raise WebPackageError("H02 benötigt das verifizierte H01 als Basis.")
    reference = read_package(base, project_hashes={H01_HASH: "H01"})
    resources = reference.segments[2]
    packed, web_size = pack_resources(resources.payload, html)

    header = bytearray(base[:HEADER_SIZE])
    header[8:22] = validate_stamp(stamp)
    pack_into("<II", header, 0x78, len(packed), crc32(packed))
    pack_into("<I", header, 0x94, web_size)
    pack_into("<I", header, 0x2C, 0)
    pack_into("<I", header, 0x2C, crc32(header[:HEADER_CRC_SIZE]))

    update = header + base[HEADER_SIZE:resources.file_offset] + packed
    update.extend(bytes((255,)) * (-len(update) % 1024))
    candidate = bytes(update)
    verify_h02(base, candidate)
    return candidate


def verify_h02(base: bytes, candidate: bytes) -> bytes:
    """Compare H02 with exact H01, returning the new /index.asp body."""
    if sha256(base).hexdigest() != H01_HASH:
        raise WebPackageError("H01-Basis stimmt nicht.")
    if not HEADER_SIZE <= len(candidate) <= MAX_BCD_SIZE or len(candidate) % 1024:
        raise WebPackageError("Größe oder Ausrichtung der H02-Datei stimmt nicht.")
    validate_stamp(candidate[8:22].decode("ascii", errors="replace"))
    allowed = {*range(8, 22), *range(0x2C, 0x30), *range(0x78, 0x80), *range(0x94, 0x98)}
    if any(old != new and i not in allowed
           for i, (old, new) in enumerate(zip(base[:HEADER_SIZE], candidate[:HEADER_SIZE]))):
        raise WebPackageError("Nicht vorgesehene Änderung im BCD-Kopf.")
    declared_crc, = Struct("<I").unpack_from(candidate, 0x2C)
    if crc32(candidate[:0x2C] + bytes(4) + candidate[0x30:HEADER_CRC_SIZE]) != declared_crc:
        raise WebPackageError("H02-Kopfprüfsumme stimmt nicht.")

    start, _, size, expected_crc = Struct("<IIII").unpack_from(candidate, 0x70)
    old_size, = Struct("<I").unpack_from(base, 0x78)
    web_size, = Struct("<I").unpack_from(candidate, 0x94)
    end = start + size
    if (size != WEB_START + web_size + TRAILER_SIZE or size > RESOURCES.max_payload or
            start < HEADER_SIZE or end > len(candidate) or
            candidate[end:] != bytes((255,)) * (-end % 1024) or
            candidate[HEADER_SIZE:start] != base[HEADER_SIZE:start]):
        raise WebPackageError("H02-Ressourcenumfang, Auffüllung oder unveränderte Partitionen stimmen nicht.")
    resources = candidate[start:end]
    old = base[start:start + old_size]
    if (crc32(resources) != expected_crc or resources[:WEB_START] != old[:WEB_START] or
            resources[-TRAILER_SIZE:] != old[-TRAILER_SIZE:]):
        raise WebPackageError("Ressourcenprüfsumme oder FFS-Teile außerhalb des Webbereichs stimmen nicht.")

    before = parse_web(old[WEB_START:WEB_START + STOCK_WEB_SIZE])
    after = parse_web(resources[WEB_START:WEB_START + web_size])
    root = b""
    for (old_name, old_body), (name, body) in zip(before, after, strict=True):
        if old_name != name or (name != ROOT_PATH and old_body != body):
            raise WebPackageError("Nicht vorgesehene Änderung einer anderen Webdatei.")
        if name == ROOT_PATH:
            root = body
    if validate_html(root) != root:
        raise WebPackageError("Startseite ist nicht wortausgerichtet in den Webbereich eingebettet.")
    return root


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", type=Path, default=H01_PATH)
    parser.add_argument("--root", type=Path, required=True, help="UTF-8-HTML für /index.asp")
    parser.add_argument("--stamp", required=True, help="Datum und Zeit als YYYYMMDDhhmmss")
    parser.add_argument("--output", type=Path, required=True, help="Neue BCD-Datei")
    args = parser.parse_args()
    with args.root.open("rb") as html:
        candidate = build_h02(args.base.read_bytes(), html.read(ROOT_BODY_MAX + 1), args.stamp)
    with args.output.open("xb") as file:
        file.write(candidate)
    print(f"{args.output.name}, {len(candidate)} Byte, SHA-256 {sha256(candidate).hexdigest()}")


if __name__ == "__main__":
    main()
