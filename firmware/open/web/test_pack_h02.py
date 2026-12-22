"""Verify variable-length H02 web resources without contacting a device."""

from pathlib import Path
from struct import pack_into, unpack_from
import sys
import unittest
from zlib import crc32

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from web.pack_h02 import (
    H01_PATH, HEADER_CRC_SIZE, ROOT_BODY_MAX, ROOT_PATH, STOCK_WEB_SIZE,
    TRAILER_SIZE, WEB_START, WebPackageError, build_h02, pack_resources,
    parse_web, serialize_web, verify_h02,
)


STAMP = "20261221074500"


class PackageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.base = H01_PATH.read_bytes()
        cls.start, _, size, _ = unpack_from("<4I", cls.base, 0x70)
        cls.resources = cls.base[cls.start:cls.start + size]
        cls.original_web = cls.resources[WEB_START:WEB_START + STOCK_WEB_SIZE]
        cls.entries = parse_web(cls.original_web)

    def test_exact_serialize_and_binary_assets(self):
        self.assertEqual(serialize_web(self.entries), self.original_web)
        entries = dict(self.entries)
        self.assertIn(b"\0", entries[b"/1005/.DS_Store"])
        self.assertIn(b"<%", entries[ROOT_PATH])
        self.assertIn(b"/1003/firmware_update_prepare.asp", entries)

    def test_root_smaller_and_larger(self):
        for html in (b"<!doctype html><h1>openNoxon</h1>",
                     b"<!doctype html><h1>openNoxon</h1><!--" + b"-" * 8001 + b"-->"):
            result = build_h02(self.base, html, STAMP)
            root = verify_h02(self.base, result)
            self.assertTrue(root.startswith(html))
            self.assertLessEqual(len(root) - len(html), 3)
            self.assertEqual(root[len(html):], b" " * (len(root) - len(html)))
            self.assertEqual(result[0xB8:self.start], self.base[0xB8:self.start])

            size, = unpack_from("<I", result, 0x78)
            web_size, = unpack_from("<I", result, 0x94)
            self.assertEqual(size, WEB_START + web_size + TRAILER_SIZE)
            self.assertEqual(web_size % 4, 0)
            web = result[self.start + WEB_START:self.start + WEB_START + web_size]
            expected = tuple((path, root if path == ROOT_PATH else body)
                             for path, body in self.entries)
            self.assertEqual(parse_web(web), expected)

    def test_limit_at_sector_edge(self):
        html = b"<!doctype html><h1>openNoxon</h1>"
        page = html + b" " * (ROOT_BODY_MAX - len(html))
        candidate = build_h02(self.base, page, STAMP)
        self.assertEqual(verify_h02(self.base, candidate), page)
        size, = unpack_from("<I", candidate, 0x78)
        self.assertEqual(0x640080 + size, 0x6F0000)
        with self.assertRaises(WebPackageError):
            build_h02(self.base, page + b" ", STAMP)

    def test_malformed_rejected(self):
        for html in (b"", b"bad\0", b"\xff"):
            with self.assertRaises(WebPackageError):
                build_h02(self.base, html, STAMP)
        for stamp in ("20261301000000", "", "20261221074500  "):
            with self.assertRaises(WebPackageError):
                build_h02(self.base, b"openNoxon", stamp)
        web = bytearray(self.original_web)
        pack_into("<I", web, 4, len(web) + 1)
        with self.assertRaises(WebPackageError):
            parse_web(bytes(web))
        with self.assertRaises(WebPackageError):
            pack_resources(self.resources[:-1], b"openNoxon")

    def test_reject_other_asset_even_with_valid_crcs(self):
        new = bytearray(build_h02(self.base, b"<!doctype html><h1>openNoxon</h1>", STAMP))
        start, _, size, _ = unpack_from("<4I", new, 0x70)
        offset, = unpack_from("<I", new, start + WEB_START + 4)
        new[start + WEB_START + offset + 6] ^= 1
        pack_into("<I", new, 0x7C, crc32(new[start:start + size]))
        pack_into("<I", new, 0x2C, 0)
        pack_into("<I", new, 0x2C, crc32(new[:HEADER_CRC_SIZE]))
        with self.assertRaises(WebPackageError):
            verify_h02(self.base, bytes(new))


if __name__ == "__main__":
    unittest.main()
