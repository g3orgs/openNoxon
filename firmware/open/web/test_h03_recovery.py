"""Rehearse the exact H03 artifact and the 6921 return path in the simulator."""

from hashlib import sha256
from struct import pack_into, unpack_from
from unittest import TestCase
from zlib import crc32

from sim.server import Lab, STOCK, handler
from sim.test_http import BrowserServer
from update.recovery import (
    APPLICATION, BOOT_SECTORS, HEADER_CRC_SIZE, PART_HEADER_SIZE, RESOURCES,
    SECTOR_SIZE, WEB_LENGTH_FIELD,
    RecoveryModel, load_package, read_package,
)
from web.pack_h02 import WEB_START, WebPackageError, parse_web, serialize_web
from web.pack_h03 import H02_PATH, H03_PATH, verify_h03


H03_NAME = "openNoxon H03"
H02_NAME = "openNoxon H02"
ORIGINAL_NAME = "Original 6921"


def read_verified(image, kind):
    digest = sha256(image).hexdigest()
    web_size, = unpack_from("<I", image, WEB_LENGTH_FIELD)
    return read_package(image, project_hashes={digest: kind},
                        verified_web_sizes={digest: web_size})


def recompute_crcs(image, descriptor):
    offset, _, size, _ = unpack_from("<4I", image, descriptor)
    pack_into("<I", image, descriptor + 12, crc32(image[offset:offset + size]))
    pack_into("<I", image, 0x2C, 0)
    pack_into("<I", image, 0x2C, crc32(image[:HEADER_CRC_SIZE]))
    return bytes(image)


class H03RecoveryModelTests(TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = H02_PATH.read_bytes()
        cls.candidate = H03_PATH.read_bytes()
        cls.root = verify_h03(cls.source, cls.candidate)
        cls.h02 = read_verified(cls.source, H02_NAME)
        cls.h03 = read_verified(cls.candidate, H03_NAME)
        cls.original = load_package(STOCK)

    def test_application_digest_rejects_changed_byte_with_valid_crcs(self):
        image = bytearray(self.candidate)
        app = self.h03.segments[0]
        image[app.file_offset + len(app.payload) - 1] ^= 1
        image = recompute_crcs(image, APPLICATION.header_offset)
        self.assertNotEqual(read_verified(image, "Test").segments[0].payload, app.payload)
        with self.assertRaisesRegex(WebPackageError, "geprüften H03-ARM-Build"):
            verify_h03(self.source, image)

    def test_other_web_page_rejected_with_valid_crcs(self):
        image = bytearray(self.candidate)
        web_from = self.h03.segments[2].file_offset + WEB_START
        web_size, = unpack_from("<I", image, WEB_LENGTH_FIELD)
        web_to = web_from + web_size
        entries = parse_web(bytes(image[web_from:web_to]))
        changed = tuple(
            (path, body.replace(b"<title>Startpage</title>", b"<title>Test page</title>", 1)
             if path == b"/1003/status_information.asp" else body)
            for path, body in entries
        )
        self.assertNotEqual(changed, entries)
        serialized = serialize_web(changed)
        self.assertEqual(len(serialized), web_size)
        image[web_from:web_to] = serialized
        image = recompute_crcs(image, RESOURCES.header_offset)
        self.assertNotEqual(read_verified(image, "Test").segments[2].payload,
                            self.h03.segments[2].payload)
        with self.assertRaisesRegex(WebPackageError, "weitere Webdatei"):
            verify_h03(self.source, image)

    def test_exact_package_and_protected_sectors(self):
        self.assertIn(b"Sunshine Live", self.root)
        self.assertEqual(self.h03.timestamp, "2026-12-21 08:50:00")
        self.assertEqual(self.h03.build, 6921)
        application, config, resources = self.h03.segments
        self.assertEqual(application.sectors, range(20, 73))
        self.assertEqual(config.sectors, range(2, 3))
        self.assertEqual(resources.sectors, range(100, 111))
        self.assertEqual(config.payload, self.h02.segments[1].payload)

        model = RecoveryModel(self.h02)
        protected = (*BOOT_SECTORS, 1, 3, 4, *range(73, 100), *range(111, 128))
        before = {sector: model.sector_bytes(sector) for sector in protected}
        for package in (self.h03, self.original):
            self.assertEqual(model.install(package).installed, package.kind)
            for segment in package.segments:
                # The model places its test header before the actual binary bytes.
                data = b"".join(model.sector_bytes(sector) for sector in segment.sectors)
                self.assertEqual(data[PART_HEADER_SIZE:PART_HEADER_SIZE + len(segment.payload)],
                                 segment.payload)
            for sector, untouched in before.items():
                self.assertEqual(len(untouched), SECTOR_SIZE)
                self.assertEqual(model.sector_bytes(sector), untouched)

    def test_h03_can_be_retried_or_replaced_after_every_interruption(self):
        intact = RecoveryModel(self.h02).install(self.h03)
        for cut in range(len(intact.events)):
            with self.subTest(cut=cut):
                model = RecoveryModel(self.h02)
                boot = model.boot_digest()
                partial = model.install(self.h03, interrupt_after=cut)
                self.assertEqual(partial.events, (*intact.events[:cut], "power-loss"))
                self.assertEqual(partial.installed, H02_NAME if cut == 0 else None)
                self.assertEqual(partial.bootable, cut == 0)
                self.assertTrue(partial.recovery_available)
                self.assertEqual(model.boot_digest(), boot)

                self.assertEqual(model.install(self.h03), intact)
                self.assertEqual(model.boot_digest(), boot)

                model = RecoveryModel(self.h02)
                model.install(self.h03, interrupt_after=cut)
                rollback = model.install(self.original)
                self.assertEqual(rollback.installed, ORIGINAL_NAME)
                self.assertTrue(rollback.bootable)
                self.assertEqual(model.boot_digest(), boot)
        print(f"H02 → H03: {len(intact.events)} interruptions, retry and 6921 fallback checked.")

    def test_6921_recovery_can_be_retried_after_every_interruption(self):
        intact = RecoveryModel(self.h03).install(self.original)
        for cut in range(len(intact.events)):
            with self.subTest(cut=cut):
                model = RecoveryModel(self.h03)
                boot = model.boot_digest()
                partial = model.install(self.original, interrupt_after=cut)
                self.assertEqual(partial.events, (*intact.events[:cut], "power-loss"))
                self.assertEqual(partial.installed, H03_NAME if cut == 0 else None)
                self.assertEqual(partial.bootable, cut == 0)
                self.assertTrue(partial.recovery_available)
                self.assertEqual(model.boot_digest(), boot)

                self.assertEqual(model.install(self.original), intact)
                self.assertEqual(model.boot_digest(), boot)
        print(f"H03 → 6921: {len(intact.events)} interruptions and retries checked.")


class H03BrowserTests(BrowserServer):
    @classmethod
    def setUpClass(cls):
        cls.candidate = H02_PATH.read_bytes()
        cls.h03_candidate = H03_PATH.read_bytes()
        cls.root = verify_h03(cls.candidate, cls.h03_candidate)

    def test_exact_h02_and_h03_upload_then_interrupted_original_rollback(self):
        boot = self.lab.nor.boot_digest()
        self.assertEqual(self.call("GET", "/1003/firmware_update_prepare.asp?dlang=1003/")[0],
                         303)
        for image, name in ((self.candidate, H02_NAME), (self.h03_candidate, H03_NAME)):
            status, package = self.post("/inspect", image, binary=True)
            self.assertEqual((status, package["kind"]), (200, name))
            self.assertEqual(package["sha256"], sha256(image).hexdigest())
            status, state = self.post("/apply", {"ticket": package["ticket"]})
            self.assertEqual((status, state["installed"], state["bootable"]),
                             (200, name, True))
        stock = STOCK.read_bytes()
        status, package = self.post("/inspect", stock, binary=True)
        self.assertEqual((status, package["kind"]), (200, ORIGINAL_NAME))
        status, failed = self.post("/apply", {"ticket": package["ticket"], "interrupted": True})
        self.assertEqual((status, failed["bootable"], failed["recovery_available"]),
                         (200, False, True))
        self.assertEqual(self.call("GET", "/index.asp")[0], 303)
        self.assertEqual(self.call("GET", "/1000/bl_firmware_update.asp")[0], 303)
        self.assertEqual(self.call("GET", "/api/state")[0], 503)
        self.assertEqual(self.post("/apply", {"ticket": package["ticket"]})[0], 400)
        status, package = self.post("/inspect", stock, binary=True)
        self.assertEqual(status, 200)
        status, state = self.post("/apply", {"ticket": package["ticket"]})
        self.assertEqual((status, state["installed"], state["bootable"]),
                         (200, ORIGINAL_NAME, True))
        self.assertEqual(self.lab.nor.boot_digest(), boot)

    def test_unregistered_package_is_rejected_and_cannot_reuse_ticket(self):
        status, package = self.post("/inspect", self.h03_candidate, binary=True)
        self.assertEqual(status, 200)

        different = bytearray(self.h03_candidate)
        different[8:22] = b"20261221085001"
        pack_into("<I", different, 0x2C, 0)
        pack_into("<I", different, 0x2C, crc32(different[:HEADER_CRC_SIZE]))
        status, error = self.post("/inspect", different, binary=True)
        self.assertEqual(status, 400)
        self.assertIn("error", error)
        self.assertEqual(self.post("/apply", {"ticket": package["ticket"]})[0], 400)
        self.assertEqual(self.lab.nor.state.installed, ORIGINAL_NAME)

    def test_candidate_families_require_their_own_verifier(self):
        with self.assertRaises(ValueError):
            Lab(candidate=self.h03_candidate)
        with self.assertRaises(ValueError):
            Lab(h03_candidate=self.candidate)

    def test_legacy_mode_serves_verified_h03_root(self):
        self.server.RequestHandlerClass = handler(self.lab, legacy=True)
        self.assertEqual(self.call("GET", "/index.asp"), (200, self.root))
        self.assertEqual(self.call("GET", "/api/state")[0], 404)
        self.assertEqual(self.call("GET", "/1003/status_information.asp?dlang=1003/")[0], 200)
        self.assertIn(b"/1003/wireless_network_config.asp?dlang=1003/", self.root)
        self.assertIn(b"/1003/firmware_update_prepare.asp?dlang=1003/", self.root)
