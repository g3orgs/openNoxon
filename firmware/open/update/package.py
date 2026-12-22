"""Assemble the known NOXON 90elf BCD v2 layout in memory."""

from datetime import datetime
from hashlib import sha256
from struct import pack_into
from zlib import crc32

from .recovery import (
    APPLICATION, HEADER_CRC_SIZE, HEADER_SIZE, MAX_BCD_SIZE, PackageError,
    _bcd_from_upload, read_package,
)


FILE_ALIGNMENT = 1024


def build_bcd(stock_upload: bytes, application: bytes, *, build: int,
              timestamp: datetime) -> bytes:
    """Combine application bytes with the verified 6921 header, CnE and resources.

    The application is supplied as a word-aligned byte sequence. The
    timestamp uses seconds and the given calendar and clock fields.
    """
    if not isinstance(application, bytes) or not application or len(application) % 4:
        raise PackageError("Die Anwendung braucht eine positive, durch vier teilbare Bytezahl.")
    if len(application) > APPLICATION.max_payload:
        raise PackageError("Die Anwendung überschreitet die geprüften Zielsektoren S20–S72.")
    if not isinstance(build, int) or isinstance(build, bool) or not 1 <= build <= 0xffffffff:
        raise PackageError("Die Build-Nummer muss zwischen 1 und 4.294.967.295 liegen.")
    if not isinstance(timestamp, datetime):
        raise PackageError("Ein Datum mit Uhrzeit wird für den BCD-Header benötigt.")

    stock_data = _bcd_from_upload(stock_upload)
    stock = read_package(stock_data)
    _, config, resources = stock.segments

    image = bytearray(stock_data[:HEADER_SIZE])
    stamp = (f"{timestamp.year:04d}{timestamp.month:02d}{timestamp.day:02d}"
             f"{timestamp.hour:02d}{timestamp.minute:02d}{timestamp.second:02d}  ")
    image[8:24] = stamp.encode("ascii")
    pack_into("<I", image, 0x1C, build)
    for partition, payload in ((APPLICATION, application), (config.partition, config.payload),
                               (resources.partition, resources.payload)):
        pack_into("<4I", image, partition.header_offset, len(image), partition.encoded_base,
                  len(payload), crc32(payload))
        image.extend(payload)
    image.extend(b"\xff" * (-len(image) % FILE_ALIGNMENT))
    if len(image) > MAX_BCD_SIZE:
        raise PackageError("Das BCD überschreitet die geprüfte Puffergröße.")

    pack_into("<I", image, 0x2C, 0)
    pack_into("<I", image, 0x2C, crc32(image[:HEADER_CRC_SIZE]))
    result = bytes(image)

    # This digest only enables a local format check of the returned bytes.
    validated = read_package(result, project_hashes={sha256(result).hexdigest(): "Layoutprüfung"})
    if (validated.segments[0].payload != application or
        tuple(segment.payload for segment in validated.segments[1:]) !=
        (config.payload, resources.payload)):
        raise PackageError("BCD-Rundprüfung findet abweichende Abschnittsdaten.")
    return result
