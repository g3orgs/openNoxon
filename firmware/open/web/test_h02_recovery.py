"""Rehearse the full H02 → 6921 rollback at each simulated write boundary."""
from hashlib import sha256
from pathlib import Path
from struct import unpack_from
from unittest import TestCase

from update.recovery import PackageError, RecoveryModel, WEB_LENGTH_FIELD, load_package, read_package
from web.pack_h02 import H01_PATH, build_h02, verify_h02


HERE = Path(__file__).resolve().parent
STOCK = HERE.parents[1] / "original/TerraTec_NOXON_90elf_Firmware_6921.zip"


class H02RecoveryTests(TestCase):
    @classmethod
    def setUpClass(cls):
        base = H01_PATH.read_bytes()
        html = (HERE / "ui/index.html").read_bytes().replace(b"{{LOCAL_TOKEN}}", b"")
        cls.candidate = build_h02(base, html, "20261221072000")
        assert verify_h02(base, cls.candidate).rstrip(b" ") == html
        digest = sha256(cls.candidate).hexdigest()
        cls.identity = {digest: "openNoxon H02"}
        (size,) = unpack_from("<I", cls.candidate, WEB_LENGTH_FIELD)
        cls.h02 = read_package(cls.candidate, project_hashes=cls.identity, verified_web_sizes={digest:size})
        cls.original = load_package(STOCK)

    def test_hash_list_alone_does_not_allow_web_layout_changes(self):
        with self.assertRaisesRegex(PackageError, "Web-Metadaten"):
            read_package(self.candidate, project_hashes=self.identity)

    def test_6921_retries_after_every_h02_rollback_interruption(self):
        expected = RecoveryModel(self.h02).install(self.original)
        for cut in range(len(expected.events)):
            with self.subTest(cut=cut):
                model = RecoveryModel(self.h02)
                protected = model.boot_digest()
                partial = model.install(self.original, interrupt_after=cut)
                self.assertEqual(partial.events, (*expected.events[:cut], "power-loss"))
                self.assertTrue(partial.recovery_available)
                self.assertEqual(model.boot_digest(), protected)
                self.assertEqual(model.install(self.original), expected)
                self.assertEqual(model.boot_digest(), protected)
        print(f"Rollback H02 → 6921 verified at {len(expected.events)} simulated interruption points.")
