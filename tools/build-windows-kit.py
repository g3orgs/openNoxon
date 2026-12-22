#!/usr/bin/env python3
"""Add the double-click launcher and verified CPython runtime to a release kit."""

import argparse
from hashlib import sha256
from pathlib import Path, PurePosixPath
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

# Python 3.14.11 embeddable package (32-bit) from python.org.
PYTHON_SHA256 = "f1543601436a99754e06c366269424551fe78fd204a17d08b159ff6e64ac0128"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("install_zip", type=Path, help="published openNoxon install ZIP")
    parser.add_argument("python_zip", type=Path, help="python-3.14.11-embed-win32.zip")
    parser.add_argument("output_zip", type=Path, help="new Windows ZIP")
    args = parser.parse_args()
    if sha256(args.python_zip.read_bytes()).hexdigest() != PYTHON_SHA256:
        parser.error("The CPython archive does not match the published SHA-256.")

    launcher = Path(__file__).resolve().parent / "windows"
    with ZipFile(args.install_zip) as install, ZipFile(args.python_zip) as python:
        root = args.install_zip.stem
        files = [member for member in install.infolist() if not member.is_dir()]
        if any(PurePosixPath(member.filename).parts[0] != root for member in files):
            parser.error("Expected the published install ZIP with one top-level folder.")
        for path in ("openNoxon.bin", "release.json", "tools/prepare-bcd.py"):
            if f"{root}/{path}" not in install.namelist():
                parser.error(f"The install kit is missing {path}.")

        with ZipFile(args.output_zip, "x", ZIP_DEFLATED) as windows:
            for member in files:
                name = member.filename.removeprefix(f"{root}/")
                if name != "README.md":
                    windows.writestr(ZipInfo(name), install.read(member), ZIP_DEFLATED)
            for member in python.infolist():
                windows.writestr(ZipInfo(f"runtime/{member.filename}"), python.read(member), ZIP_DEFLATED)

            for name in ("BCD erstellen.cmd", "START-HIER.txt"):
                content = (launcher / name).read_text(encoding="utf-8")
                encoding = "utf-8" if name.endswith(".cmd") else "utf-8-sig"
                windows.writestr(ZipInfo(name), content.replace("\n", "\r\n").encode(encoding), ZIP_DEFLATED)


if __name__ == "__main__":
    main()
