#!/usr/bin/env python3
"""Wrap the standalone application in the known NOXON 90elf BCD envelope."""
from argparse import ArgumentParser
from datetime import datetime
from hashlib import sha256
from pathlib import Path
import sys

OPEN = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(OPEN))

from update.package import build_bcd
from update.recovery import PackageError, read_package

STOCK = OPEN.parent / "original/TerraTec_NOXON_90elf_Firmware_6921.zip"
MAX_APPLICATION = 0x32FF80  # Keep project-owned settings sectors 71 and 72 outside the image.


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("application", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--stock", type=Path, default=STOCK,
                        help="local NOXON 90elf stock firmware 6921 (ZIP or BCD)")
    parser.add_argument("--timestamp", type=datetime.fromisoformat, required=True)
    args = parser.parse_args()
    try:
        image = args.application.read_bytes()
        if b"openNoxon standalone: NOR entry\r\n" not in image[:4096]:
            raise PackageError("Die Anwendung hat keinen eigenständigen NOR-Einstieg.")
        if len(image) > MAX_APPLICATION:
            raise PackageError("Die Anwendung belegt einen NOR-Sektor der Geräteeinstellungen.")
        data = build_bcd(args.stock.read_bytes(), image, build=6921, timestamp=args.timestamp)
        digest = sha256(data).hexdigest()
        package = read_package(data, project_hashes={digest: "openNoxon Standalone Lab"})
        args.output.write_bytes(data)
    except (OSError, PackageError) as error:
        parser.exit(1, f"{error}\n")
    print(f"{args.output}: {len(data)} bytes, SHA-256 {digest}")
    for segment in package.segments:
        print(f"{segment.partition.name}: {len(segment.payload)} bytes")


if __name__ == "__main__":
    main()
