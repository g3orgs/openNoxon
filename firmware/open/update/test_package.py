"""Exercise the in-memory builder with the known stock and synthetic payloads."""

from datetime import datetime
from hashlib import sha256
from struct import unpack_from
import unittest
from zipfile import ZipFile

from .package import FILE_ALIGNMENT, build_bcd
from .recovery import APPLICATION, HEADER_SIZE, STOCK_HASH, PackageError, read_package
from .test_recovery import STOCK, T08


@unittest.skipUnless(STOCK.is_file(), "local TerraTec 6921 archive required")
class BuilderTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.zip_data = STOCK.read_bytes()
        with ZipFile(STOCK) as source:
            cls.stock_data = source.read(source.namelist()[0])
        cls.stock = read_package(cls.stock_data)
        cls.stamp = datetime(2026, 12, 20, 23, 3, 5)

    def test_exact_stock_round_trip(self):
        rebuilt = build_bcd(
            self.stock_data, self.stock.segments[0].payload, build=self.stock.build,
            timestamp=datetime.fromisoformat(self.stock.timestamp),
        )
        self.assertEqual(sha256(rebuilt).hexdigest(), STOCK_HASH)
        self.assertEqual(rebuilt, self.stock_data)

    def test_synthetic_application_round_trip(self):
        application = bytes(32)
        rebuilt = build_bcd(self.zip_data, application, build=7032, timestamp=self.stamp)
        package = read_package(rebuilt, project_hashes={sha256(rebuilt).hexdigest(): "Simulation"})
        app, config, resources = package.segments
        self.assertEqual(package.kind, "Simulation")
        self.assertEqual(package.build, 7032)
        self.assertEqual(package.timestamp, "2026-12-20 23:03:05")
        self.assertEqual(len(rebuilt) % FILE_ALIGNMENT, 0)
        self.assertEqual(app.file_offset, HEADER_SIZE)
        self.assertEqual(list(app.sectors), [20])
        self.assertEqual(app.payload, application)
        self.assertEqual(config.payload, self.stock.segments[1].payload)
        self.assertEqual(resources.payload, self.stock.segments[2].payload)
        self.assertEqual(config.file_offset, app.file_offset + len(app.payload))
        self.assertEqual(resources.file_offset, config.file_offset + len(config.payload))
        self.assertEqual(unpack_from("<I", rebuilt, 0x54)[0], 0)

        payload_end = resources.file_offset + len(resources.payload)
        self.assertEqual(rebuilt[payload_end:], b"\xff" * (len(rebuilt) - payload_end))
        allowed = {*range(0x08, 0x20), *range(0x2C, 0x30), *range(0x38, 0x40),
                   *range(0x50, 0x54), *range(0x70, 0x74)}
        actual = {index for index in range(HEADER_SIZE)
                  if self.stock_data[index] != rebuilt[index]}
        self.assertLessEqual(actual, allowed)

    def test_maximum_synthetic_size_uses_last_allowed_app_sector(self):
        application = bytes(APPLICATION.max_payload)
        result = build_bcd(self.zip_data, application, build=7032, timestamp=self.stamp)
        parsed = read_package(result, project_hashes={sha256(result).hexdigest(): "Simulation"})
        self.assertEqual(parsed.segments[0].sectors, range(20, 73))

    def test_bad_inputs(self):
        if T08.is_file():
            with self.assertRaises(PackageError):
                build_bcd(T08.read_bytes(), bytes(32), build=7032, timestamp=self.stamp)
        with self.assertRaises(PackageError):
            build_bcd(self.zip_data, bytes(32), build=7032, timestamp=None)
        for build in (-1, 0, 0x100000000):
            with self.subTest(build=build), self.assertRaises(PackageError):
                build_bcd(self.zip_data, bytes(32), build=build, timestamp=self.stamp)
        for length in (0, 5, APPLICATION.max_payload + 4):
            with self.subTest(length=length), self.assertRaises(PackageError):
                build_bcd(self.zip_data, bytes(length), build=7032, timestamp=self.stamp)


if __name__ == "__main__":
    unittest.main()
