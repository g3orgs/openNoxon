#!/usr/bin/env python3
"""Combine the tested H03 radio application and start page for the NOXON 90elf."""

import argparse
from hashlib import sha256
from pathlib import Path
from struct import pack_into, unpack_from
import sys
from zlib import crc32

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from update.recovery import (
    APPLICATION, CONFIG, HEADER_CRC_SIZE, HEADER_SIZE, Package, RESOURCES, WEB_LENGTH_FIELD,
    read_package,
)
from web.pack_h02 import (
    ROOT_BODY_MAX, ROOT_PATH, WEB_START, WebPackageError, parse_web, serialize_web,
    validate_html,
)


HERE = Path(__file__).resolve().parent
H02_PATH = HERE / "build/openNoxon-6921-H02.bcd"
H02_HASH = "50f61d846e27a5393e4b47d6fc2efbe6c0651b7da6d5f5bc0f84f702d4dcadba"
H03_PATH = HERE / "build/openNoxon-6921-H03.bcd"
H03_APP_PATH = HERE.parent / "hardware-test/build/h03/openNoxon-6921-H03-app.bcd"
H03_ROOT_PATH = HERE / "build/H03-root.html"
H03_STAMP = b"20261221085000"
H03_APP_HASH = "f0ef2224612ac50cb41385c72381c54d9870e69e30e46702d3b7196bf0919fec"
H03_ROOT_HASH = "99e859fa8747811a0b7d922f2f55df8ddf8dbcd1e7a1ca02b69266aa6da69e37"


def digest(blob: bytes) -> str:
    return sha256(blob).hexdigest()


def project_package(blob: bytes, kind: str, *, custom_web: bool = True) -> Package:
    package_hash = digest(blob)
    web_sizes = {package_hash: unpack_from("<I", blob, WEB_LENGTH_FIELD)[0]} if (
        custom_web and len(blob) >= HEADER_SIZE
    ) else None
    return read_package(blob, project_hashes={package_hash: kind}, verified_web_sizes=web_sizes)


def check_h02(h02: bytes) -> Package:
    if digest(h02) != H02_HASH:
        raise WebPackageError("H03 benötigt das am Gerät geprüfte H02 als Basis.")
    return project_package(h02, "openNoxon H02")


def check_application(payload: bytes) -> None:
    if digest(payload) != H03_APP_HASH:
        raise WebPackageError("Die Anwendung entspricht nicht dem geprüften H03-ARM-Build.")


def check_root(root: bytes) -> None:
    if validate_html(root) != root or digest(root) != H03_ROOT_HASH:
        raise WebPackageError("Die Startseite entspricht nicht der geprüften H03-Version.")


def verify_h03(h02: bytes, candidate: bytes) -> bytes:
    """Check the H03 application, root and update footprint before simulation."""
    baseline = check_h02(h02)
    update = project_package(candidate, "openNoxon H03")
    application, config, resources = (segment.payload for segment in update.segments)
    _, old_config, old_resources = (segment.payload for segment in baseline.segments)
    check_application(application)
    if candidate[8:22] != H03_STAMP or candidate[22:24] != h02[22:24]:
        raise WebPackageError("Der Zeitstempel gehört nicht zu H03.")
    header_deltas = (
        range(8, 22), range(0x2C, 0x30), range(0x38, 0x40), range(0x50, 0x54),
        range(0x70, 0x74), range(0x78, 0x80), range(WEB_LENGTH_FIELD, WEB_LENGTH_FIELD + 4),
    )
    mutable = {offset for field in header_deltas for offset in field}
    if any(old != new and i not in mutable
           for i, (old, new) in enumerate(zip(h02[:HEADER_SIZE], candidate[:HEADER_SIZE], strict=True))):
        raise WebPackageError("Im BCD-Kopf wurde ein unerwartetes Feld geändert.")
    if config != old_config or any(old.sectors != new.sectors
                                  for old, new in zip(baseline.segments, update.segments, strict=True)):
        raise WebPackageError("Werkseinstellungen oder Zielsektoren weichen von H02 ab.")
    if len(candidate) % 1024:
        raise WebPackageError("Die BCD ist nicht auf 1024 Byte ausgerichtet.")

    old_end = WEB_START + unpack_from("<I", h02, WEB_LENGTH_FIELD)[0]
    new_end = WEB_START + unpack_from("<I", candidate, WEB_LENGTH_FIELD)[0]
    if resources[:WEB_START] != old_resources[:WEB_START] or resources[new_end:] != old_resources[old_end:]:
        raise WebPackageError("Die Ressourcen außerhalb des Webordners weichen von H02 ab.")
    before = parse_web(old_resources[WEB_START:old_end])
    after = parse_web(resources[WEB_START:new_end])
    root = dict(after).get(ROOT_PATH, b"")
    check_root(root)
    if after != tuple((path, root if path == ROOT_PATH else body) for path, body in before):
        raise WebPackageError("Eine weitere Webdatei oder deren Eintrag weicht von H02 ab.")
    return root


def build_h03(h02: bytes, app_bcd: bytes, html: bytes) -> bytes:
    baseline = check_h02(h02)
    app_package = project_package(app_bcd, "openNoxon H03 Anwendung", custom_web=False)
    application = app_package.segments[0].payload
    check_application(application)
    _, config, resources = (segment.payload for segment in baseline.segments)
    if app_package.segments[1].payload != config:
        raise WebPackageError("Der H03-Anwendungsbuild verwendet andere Werkseinstellungen.")
    root = validate_html(html)
    check_root(root)
    old_end = WEB_START + unpack_from("<I", h02, WEB_LENGTH_FIELD)[0]
    entries = parse_web(resources[WEB_START:old_end])
    web = serialize_web(tuple((path, root if path == ROOT_PATH else body) for path, body in entries))
    resources = resources[:WEB_START] + web + resources[old_end:]

    header = bytearray(h02[:HEADER_SIZE])
    header[8:22] = H03_STAMP
    pack_into("<II", header, APPLICATION.header_offset + 8, len(application), crc32(application))
    pack_into("<I", header, CONFIG.header_offset, HEADER_SIZE + len(application))
    pack_into("<I", header, RESOURCES.header_offset, HEADER_SIZE + len(application) + len(config))
    pack_into("<II", header, RESOURCES.header_offset + 8, len(resources), crc32(resources))
    pack_into("<I", header, WEB_LENGTH_FIELD, len(web))
    pack_into("<I", header, 0x2C, 0)
    pack_into("<I", header, 0x2C, crc32(header[:HEADER_CRC_SIZE]))
    candidate = bytes(header) + application + config + resources
    candidate += b"\xff" * (-len(candidate) % 1024)
    verify_h03(h02, candidate)
    return candidate


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", type=Path, default=H02_PATH)
    parser.add_argument("--app", type=Path, default=H03_APP_PATH)
    parser.add_argument("--root", type=Path, default=H03_ROOT_PATH)
    parser.add_argument("--output", type=Path, default=H03_PATH)
    args = parser.parse_args()
    with args.root.open("rb") as html:
        candidate = build_h03(args.base.read_bytes(), args.app.read_bytes(), html.read(ROOT_BODY_MAX + 1))
    with args.output.open("xb") as output:
        output.write(candidate)
    print(f"{args.output.name}, {len(candidate)} Byte, SHA-256 {digest(candidate)}")


if __name__ == "__main__":
    main()
