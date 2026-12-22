#!/usr/bin/env python3
"""Combine a release application and the owner's original 6921 package."""

import argparse
from datetime import datetime
from hashlib import sha256
import json
from pathlib import Path
import sys

KIT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(KIT / "firmware/open"))
from update.package import build_bcd
from update.recovery import PackageError


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stock", type=Path, help="TerraTec 6921 ZIP or BCD for the NOXON 90elf")
    parser.add_argument("--output", type=Path, default=Path("openNoxon-90elf-v1.4.bcd"))
    args = parser.parse_args()
    try:
        release = json.loads((KIT / "release.json").read_text(encoding="utf-8"))
        application = (KIT / "openNoxon.bin").read_bytes()
        if sha256(application).hexdigest() != release["application_sha256"]:
            raise PackageError("Die Anwendung stimmt nicht mit dem Release überein.")
        stock = args.stock.read_bytes()
        bcd = build_bcd(stock, application, build=6921,
                        timestamp=datetime.fromisoformat(release["timestamp"]))
        digest = sha256(bcd).hexdigest()
        if digest != release["bcd_sha256"]:
            raise PackageError("Die erzeugte BCD stimmt nicht mit dem Geräte-Testpaket überein.")
        with args.output.open("xb") as file:
            file.write(bcd)
    except (OSError, ValueError, KeyError) as error:
        parser.exit(1, f"{error}\n")
    print(f"{args.output}: {len(bcd)} Bytes, SHA-256 {digest}")


if __name__ == "__main__":
    main()
