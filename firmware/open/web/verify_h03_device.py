#!/usr/bin/env python3
"""Verify H03 readback, preserved boot sectors and the live LCD buffer through J1."""

from argparse import ArgumentParser
from hashlib import sha256
import os
from pathlib import Path
import re
from struct import unpack_from

import serial

from verify_h02_device import (
    BASE, BOOT_HASH, BOOT_SECTORS, NORMAL_BAUD, OUT, PORT, READ_BAUD, SECTOR,
    command, compare, read_nor, switch_rate, verify_metadata, verify_root,
)
from inspect_display_t08 import preview, snapshot
from pack_h03 import H02_PATH, H03_PATH, H03_STAMP, project_package, verify_h03
from update.recovery import WEB_LENGTH_FIELD


HERE = Path(__file__).resolve().parent
H03_HASH = "17dea8ecc21656fff2d911a98af5a7dde139f411b9f71dc5065ce0e32505058e"
EXPECTED_MENU = HERE.parent / "hardware-test/build/h03/H03-menu.pages"
LCD_OUTPUT = HERE.parents[2] / "evidence/open-h03/lcd-h03-live"


def verify_identity(version: bytes) -> None:
    date, clock = H03_STAMP[:8], H03_STAMP[8:]
    for label, pattern in (
        ("laufende Anwendung", rb"APP:rDMP/HW:Noxon iRadio2 .*6912"),
        ("Hardware 13063.2", rb"Hardware +N/A +N/A +13063 +2 "),
        ("Bootloader 6856", rb"Bootloader .* +2 +6856 +0 0x40050080"),
        ("H03-Anwendung 36.6921",
         rb"Image +" + date + rb" +" + clock + rb" +36 +6921 +0 0x40140080"),
    ):
        if not re.search(pattern, version):
            raise ValueError(f"Unerwartete Gerätekennung für {label}")
    print("NOXON 13063.2 · Bootloader 6856 · H03 Image 36.6921 / 20261221 085000", flush=True)


def record(path: Path, data: bytes) -> None:
    try:
        with path.open("xb") as file:
            file.write(data)
    except FileExistsError:
        pass
    compare(path.name, path.read_bytes(), data)


def verify_menu(pixels: bytes, reference: bytes, selected_row: int) -> None:
    if selected_row == 0:
        compare("H03-Startmenü gegen ARM926-Referenz", pixels, reference)
        return

    # The 12 header rows carry the release label and are independent of focus.
    def header(data: bytes) -> bytes:
        return data[:128] + bytes(column & 0x0F for column in data[128:256])

    compare("H03-Menükopf gegen ARM926-Referenz", header(pixels), header(reference))


def verify(read_baud: int = READ_BAUD, lcd_output: Path = LCD_OUTPUT, require_menu: bool = False) -> None:
    os.umask(0o077)
    bcd = H03_PATH.read_bytes()
    if sha256(bcd).hexdigest() != H03_HASH:
        raise ValueError("H03-Datei hat eine unerwartete SHA-256.")
    root = verify_h03(H02_PATH.read_bytes(), bcd)
    web_size, = unpack_from("<I", bcd, WEB_LENGTH_FIELD)
    package = project_package(bcd, "openNoxon H03")
    expected_menu = EXPECTED_MENU.read_bytes()
    if len(expected_menu) != 1024:
        raise ValueError("Das H03-Referenzbild hat eine unerwartete Länge.")

    previous = (OUT / "uart-h02-boot-after.bin").read_bytes()
    factory = (OUT / "nor-factory-incomplete.bin").read_bytes()
    reference = b"".join(factory[s * SECTOR:(s + 1) * SECTOR] for s in BOOT_SECTORS)
    if sha256(previous).hexdigest() != BOOT_HASH:
        raise ValueError("H02-Bootreferenz hat eine unerwartete SHA-256.")
    compare("H02-Bootreferenz gegen Werkssicherung", previous, reference)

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
            compare("S0 und S5–S19 bytegleich mit H02", boot, previous)
        finally:
            if port.baudrate != NORMAL_BAUD:
                switch_rate(port, NORMAL_BAUD)
                print("J1 wieder bei 115200 Baud", flush=True)

        record(OUT / "uart-h03-boot-after.bin", boot)
        state, pixels = snapshot(port)

    lcd_output.parent.mkdir(parents=True, exist_ok=True)
    record(lcd_output.with_suffix(".pages"), pixels)
    record(lcd_output.with_suffix(".pbm"), preview(pixels))
    if state[1] == 1:
        verify_menu(pixels, expected_menu, state[2])
    elif require_menu:
        raise ValueError(f"H03-Startmenü ist nicht sichtbar (Ansicht {state[1]}, Zeile {state[2]}).")
    print("H03 im NOR bestätigt. Alle 16 Bootsektoren unverändert. LCD-Puffer gesichert.", flush=True)


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--baud", type=int, choices=(NORMAL_BAUD, READ_BAUD), default=READ_BAUD)
    parser.add_argument("--lcd-output", type=Path, default=LCD_OUTPUT, help="Dateipräfix für LCD-Puffer und Vorschau")
    parser.add_argument("--require-menu", action="store_true", help="Sichtbares H03-Hauptmenü verlangen")
    args = parser.parse_args()
    verify(args.baud, args.lcd_output, args.require_menu)
