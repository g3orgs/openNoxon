"""Verify ordinary input errors and interrupted recovery in the local NOR model."""

from dataclasses import replace
from io import BytesIO
from pathlib import Path
from struct import pack_into
import unittest
from zipfile import ZipFile
from zlib import crc32

from update.recovery import (
    APPLICATION, BOOT_SECTORS, HEADER_CRC_SIZE, MAX_BCD_SIZE, MAX_UPLOAD_SIZE,
    STOCK_HASH, T08_HASH, PackageError, RecoveryModel, inspect_for_browser, load_package,
    read_package,
)


ROOT = Path(__file__).resolve().parents[3]
STOCK = ROOT / "firmware/original/TerraTec_NOXON_90elf_Firmware_6921.zip"
T08 = ROOT / "firmware/uart-smoke/build/noxon/openNoxon-6921-T08.bcd"
T08_ALLOWED = {T08_HASH: "Testbuild T08"}


def zip_members(*members):
    archive = BytesIO()
    with ZipFile(archive, "w") as output:
        for name, payload in members:
            output.writestr(name, payload)
    return archive.getvalue()


def header_value(path, offset, value):
    data = bytearray(path.read_bytes())
    pack_into("<I", data, offset, value)
    pack_into("<I", data, 0x2C, 0)
    pack_into("<I", data, 0x2C, crc32(data[:HEADER_CRC_SIZE]))
    return bytes(data)


class PackageTests(unittest.TestCase):
    @unittest.skipUnless(STOCK.is_file(), "local TerraTec 6921 archive required")
    def test_pinned_original_is_accepted_from_zip_and_bcd(self):
        source = load_package(STOCK)
        with ZipFile(STOCK) as archive:
            raw = archive.read(archive.namelist()[0])
        self.assertEqual(source, read_package(raw))
        meta = inspect_for_browser(raw)
        self.assertEqual(meta["kind"], "Original 6921")
        self.assertEqual(meta["sha256"], STOCK_HASH)
        self.assertEqual([(part["first_sector"], part["last_sector"]) for part in meta["segments"]],
                         [(20, 72), (2, 2), (100, 110)])

    @unittest.skipUnless(T08.is_file(), "local T08 test package required")
    def test_project_file_requires_configured_release_hash(self):
        with self.assertRaisesRegex(PackageError, "SHA-256"):
            load_package(T08)
        self.assertEqual(load_package(T08, project_hashes=T08_ALLOWED).digest, T08_HASH)

    @unittest.skipUnless(T08.is_file(), "local T08 test package required")
    def test_wrong_model_or_target_and_invalid_sizes(self):
        for offset, value, message in (
            (0x18, 35, "Modell"),
            (0x20, 999, "Modell"),
            (0x34, 0x50000, "Zielsektoren"),
            (0x38, 0, "Zielsektoren"),
            (0x38, APPLICATION.max_payload + 1, "Zielsektoren"),
            (0x54, 0x10000, "Zielsektoren"),
            (0x70, 0xB8, "Dateibereich"),
            (0x74, 0x40000, "Zielsektoren"),
            (0x9C, 1, "Metadaten"),
        ):
            with self.subTest(offset=offset, value=value):
                with self.assertRaisesRegex(PackageError, message):
                    read_package(header_value(T08, offset, value), project_hashes=T08_ALLOWED)

    @unittest.skipUnless(T08.is_file(), "local T08 test package required")
    def test_checksum_length_padding_and_zip_errors(self):
        valid = T08.read_bytes()
        header_corrupt = valid[:8] + bytes([valid[8] ^ 1]) + valid[9:]
        payload_corrupt = valid[:184] + bytes([valid[184] ^ 1]) + valid[185:]
        for broken, message in (
            (b"", "Größe"),
            (b"?\x00" * 100, "Kennung"),
            (b"\x00" * (MAX_UPLOAD_SIZE + 1), "groß"),
            (header_corrupt, "BCD-Kopfs"),
            (payload_corrupt, "Anwendung"),
            (valid[:200], "Dateibereich"),
            (valid + b"\x00", "unerwarteten Daten"),
            (b"PK\x03\x04", "ZIP"),
            (zip_members(("note.txt", b"no BCD")), "genau eine"),
            (zip_members(("a.bcd", b"A"), ("b.bcd", b"B")), "genau eine"),
            (zip_members(("a.bcd", bytes(MAX_BCD_SIZE + 1))), "genau eine"),
        ):
            with self.subTest(error=message):
                with self.assertRaisesRegex(PackageError, message):
                    read_package(broken, project_hashes=T08_ALLOWED)


@unittest.skipUnless(STOCK.is_file() and T08.is_file(), "local 6921 and T08 packages required")
class RecoveryTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.original = load_package(STOCK)
        cls.t08 = load_package(T08, project_hashes=T08_ALLOWED)

    def test_update_and_restore_preserve_protected_data(self):
        model = RecoveryModel(self.original)
        before = {sector: model.sector_bytes(sector)
                  for sector in (*BOOT_SECTORS, 1, 3, 4, 73, 99, 111, 127)}
        first = model.install(self.t08)
        self.assertTrue(first.bootable)
        self.assertTrue(first.recovery_available)
        self.assertEqual(first.installed, "Testbuild T08")
        restored = model.install(self.original)
        self.assertTrue(restored.bootable)
        self.assertTrue(restored.recovery_available)
        self.assertEqual(restored.installed, "Original 6921")
        self.assertEqual(restored.events[-2:], ("verify-readback", "commit-app"))
        for sector, original_bytes in before.items():
            self.assertEqual(model.sector_bytes(sector), original_bytes)

    def test_every_power_loss_phase_allows_recovery_retry(self):
        baseline = RecoveryModel(self.t08)
        expected = baseline.install(self.original)
        for cut in range(len(expected.events)):
            with self.subTest(cut=cut):
                model = RecoveryModel(self.t08)
                previous = model.boot_digest()
                try_again = model.install(self.original, interrupt_after=cut)
                self.assertEqual(try_again.events, (*expected.events[:cut], "power-loss"))
                self.assertEqual(try_again.bootable, cut == 0)
                self.assertTrue(try_again.recovery_available)
                self.assertEqual(model.boot_digest(), previous)
                self.assertEqual(model.install(self.original), expected)
                self.assertEqual(model.boot_digest(), previous)

    def test_invalid_manual_plan_leaves_installed_app_alone(self):
        model = RecoveryModel(self.original)
        package = replace(self.original, segments=self.original.segments[::-1])
        with self.assertRaisesRegex(PackageError, "Partitionsplan"):
            model.install(package)
        self.assertEqual(model.state.installed, "Original 6921")
        self.assertTrue(model.state.recovery_available)


if __name__ == "__main__":
    unittest.main()
