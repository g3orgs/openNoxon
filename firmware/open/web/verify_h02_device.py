#!/usr/bin/env python3
"""Verify the installed H02 and all sixteen boot sectors through J1."""

from argparse import ArgumentParser
from hashlib import sha256
import os
from pathlib import Path
import re
from struct import pack, unpack_from
import sys

import serial

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parents[2] / "tools"), str(HERE.parent), str(HERE)]
from backup_noxon import BASE, BLOCK, OUT, PORT, SECTOR, read_block
from pack_h02 import DIRECTORY, FILE_COUNT, H01_PATH, ROOT_PATH, WEB_START, parse_web, verify_h02
from update.recovery import PART_HEADER_SIZE, RESOURCES, read_package
from verify_uart_t01 import command, compare, switch_rate


H02_PATH = HERE / "build/openNoxon-6921-H02.bcd"
H02_HASH = "50f61d846e27a5393e4b47d6fc2efbe6c0651b7da6d5f5bc0f84f702d4dcadba"
BOOT_HASH = "5d77f07786b0aa17b6e39b26032fbfd3fb88683938e248973ce52221fec90f66"
BOOT_SECTORS = (0, *range(5, 20))
NORMAL_BAUD = 115200
READ_BAUD = 460800


def read_nor(port, address: int, length: int) -> bytes:
    # Use SDS word-mode rows even for odd file offsets and trailing lengths.
    start = address & ~15
    end = (address + length + 15) & ~15
    data = b"".join(
        read_block(port, cursor, min(BLOCK, end - cursor))
        for cursor in range(start, end, BLOCK)
    )
    skip = address - start
    return data[skip:skip + length]


def verify_identity(version: bytes) -> None:
    for label, rule in (
        ("laufende Anwendung", rb"APP:rDMP/HW:Noxon iRadio2 .*6912"),
        ("Hardware 13063.2", rb"Hardware +N/A +N/A +13063 +2 "),
        ("Bootloader 6856", rb"Bootloader .* +2 +6856 +0 0x40050080"),
        ("Image 36.6921 vom 20261221 072000",
         rb"Image +20261221 +072000 +36 +6921 +0 0x40140080"),
    ):
        if not re.search(rule, version):
            raise ValueError(f"Unerwartete Gerätekennung für {label}")
    print("NOXON 13063.2 · Bootloader 6856 · H02 Image 36.6921 / 20261221 072000", flush=True)


def verify_metadata(port, package, bcd: bytes) -> None:
    for segment in (package.segments[0], package.segments[2]):
        partition = segment.partition
        _, base, size, crc = unpack_from("<4I", bcd, partition.header_offset)
        expected = pack("<3I", BASE + base + PART_HEADER_SIZE, size, crc)
        actual = read_nor(port, BASE + base + 0x20, len(expected))
        compare(f"{partition.name}: NOR-Metadaten Adresse/Länge/CRC {crc:08x}", actual, expected)

    sizes = unpack_from("<8I", bcd, 0x90)
    starts = []
    cursor = RESOURCES.base + PART_HEADER_SIZE
    for size in sizes:
        starts.append(cursor)
        cursor += size
    expected = pack("<18I", 0x48, BASE, *starts, *sizes)
    actual = read_nor(port, BASE + RESOURCES.base + 0x38, len(expected))
    compare("Ressourcen-Teilbereiche im NOR", actual, expected)


def verify_root(port, resources: bytes, web_size: int, root: bytes) -> None:
    web = resources[WEB_START:WEB_START + web_size]
    web_addr = BASE + RESOURCES.base + PART_HEADER_SIZE + WEB_START
    directory_size = (FILE_COUNT + 1) * DIRECTORY.size
    compare("NOR-Webdateiverzeichnis", read_nor(port, web_addr, directory_size), web[:directory_size])
    index = next(i for i, (name, _) in enumerate(parse_web(web)) if name == ROOT_PATH)
    path_offset, body_offset, size = DIRECTORY.unpack_from(web, index * DIRECTORY.size)
    actual = read_nor(port, web_addr + path_offset, body_offset + size + 1 - path_offset)
    prefix_size = body_offset - path_offset
    compare("NOR-Dateiname", actual[:prefix_size], ROOT_PATH + b"\0")
    compare("NOR /index.asp", actual[prefix_size:-1], root)
    if actual[-1:] != b"\0":
        raise ValueError("NOR /index.asp hat keinen Dateiabschluss.")


def verify(read_baud: int = READ_BAUD) -> None:
    os.umask(0o077)
    bcd = H02_PATH.read_bytes()
    if sha256(bcd).hexdigest() != H02_HASH:
        raise ValueError("H02-Datei hat eine unerwartete SHA-256.")
    root = verify_h02(H01_PATH.read_bytes(), bcd)
    web_size, = unpack_from("<I", bcd, 0x94)
    package = read_package(
        bcd, project_hashes={H02_HASH: "H02"}, verified_web_sizes={H02_HASH: web_size},
    )

    previous = (OUT / "uart-h01-boot-after.bin").read_bytes()
    factory = (OUT / "nor-factory-incomplete.bin").read_bytes()
    reference = b"".join(factory[s * SECTOR:(s + 1) * SECTOR] for s in BOOT_SECTORS)
    if sha256(previous).hexdigest() != BOOT_HASH:
        raise ValueError("H01-Bootreferenz hat eine unerwartete SHA-256.")
    compare("H01-Bootreferenz gegen Werkssicherung", previous, reference)

    with serial.Serial(PORT, NORMAL_BAUD, timeout=4, write_timeout=2, exclusive=True) as port:
        command(port, "")
        verify_identity(command(port, "sys ver"))
        boot = bytearray()
        try:
            if read_baud != NORMAL_BAUD:
                switch_rate(port, read_baud)
            print(f"NOR-Prüfung bei {read_baud} Baud", flush=True)
            verify_metadata(port, package, bcd)
            verify_root(port, package.segments[2].payload, web_size, root)
            for sector in BOOT_SECTORS:
                start = sector * SECTOR
                block = read_nor(port, BASE + start, SECTOR)
                compare(f"Bootsektor S{sector} gegen Werkssicherung", block, factory[start:start + SECTOR])
                boot.extend(block)
            compare("S0 und S5–S19 bytegleich mit H01", boot, previous)
        finally:
            if port.baudrate != NORMAL_BAUD:
                switch_rate(port, NORMAL_BAUD)
                print("J1 wieder bei 115200 Baud", flush=True)

    output = OUT / "uart-h02-boot-after.bin"
    try:
        with output.open("xb") as file:
            file.write(boot)
    except FileExistsError:
        pass
    compare(output.name, output.read_bytes(), boot)
    print("H02 im NOR bestätigt. Alle 16 Bootsektoren unverändert.", flush=True)


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--baud", type=int, choices=(NORMAL_BAUD, READ_BAUD, 921600), default=READ_BAUD)
    verify(parser.parse_args().baud)
