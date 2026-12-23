"""Station management via the real C API and memory-backed NOR journal."""
from ctypes import create_string_buffer
from json import dumps, loads
from unittest import TestCase
from zlib import crc32

from .radio import Radio
from .test_radio import Clock


class StationManager(TestCase):
    def setUp(self):
        self.clock = Clock()
        self.radio = Radio(self.clock)
        self.clock.now = 1

    def state(self):
        return loads(self.radio.public_web_state(device=True))

    def control(self, action, **args):
        body = dumps(dict(action=action, **args)).encode()
        self.assertEqual(self.radio.device_web_control(body), {"ok": True})

    def reboot(self):
        self.radio.startup(self.radio.saved)
        self.clock.now += 1
        return self.state()

    def test_move_edit_delete_during_playback(self):
        self.control("preset_save", slot=1, station=0)
        self.control("preset_save", slot=2, station=5)
        self.control("play", station=5)
        self.control("station_move", station=5, value=0)
        self.clock.now += 1
        self.assertEqual(self.state()["player"]["status"], "Wiedergabe")
        self.assertEqual(self.state()["player"]["station"], 0)
        self.assertEqual(self.state()["presets"][:2], [1, 0])
        url = self.state()["station_urls"][0]
        self.control("station_edit", station=0, name="Live", url=url)
        self.assertEqual(self.state()["player"]["status"], "Wiedergabe")
        self.control("station_move", station=0, value=4)
        self.control("station_delete", station=0)
        self.assertEqual(self.state()["presets"][:2], [-1, 3])
        self.assertEqual(self.state()["player"]["station"], 3)
        self.control("station_edit", station=3, name="Live", url=url+"?new=1")
        self.assertEqual(self.state()["player"]["status"], "Gestoppt")
        after = self.reboot()
        self.assertEqual(after["stations"][3], "Live")
        self.assertEqual(after["station_urls"][3], url+"?new=1")
        self.assertEqual(after["presets"][:2], [-1, 3])
        self.control("preset_play", slot=2)
        self.control("station_delete", station=3)
        self.assertEqual(self.state()["player"]["status"], "Gestoppt")
        self.assertEqual(self.reboot()["presets"][1], -1)

    def test_same_url_match_and_empty_list(self):
        url = self.state()["station_urls"][0]
        self.control("station_add", name="Copy", url=url)
        self.control("preset_save", slot=3, station=6)
        self.control("preset_save", slot=4, station=0)
        self.control("station_import", stations=[["Copy", url], ["New title", url]])
        self.assertEqual(self.reboot()["presets"][2:4], [0, 1])
        self.control("play", station=0)
        self.control("station_import", stations=[])
        self.assertEqual(self.state()["player"]["station"], -1)
        for key in ["previous", "next", "play", "stations", "up", "down", "play"]:
            self.radio.press(key)
        self.radio.press("preset-2", held=True)
        self.assertEqual(self.state()["player"]["status"], "Gestoppt")
        self.assertEqual(self.radio.snapshot()["selected"], 0)
        after = self.reboot()
        self.assertEqual(after["stations"], [])
        self.assertEqual(after["presets"], [-1]*9)
        self.control("station_add", name="One", url=url)
        self.assertEqual(self.reboot()["stations"], ["One"])

    def test_another_browser_reordered_list(self):
        stale = self.state()["station_revision"]
        self.control("station_move", station=0, value=1, revision=stale)
        current = self.state()
        self.assertNotEqual(stale, current["station_revision"])
        with self.assertRaises(ValueError):
            self.control("station_delete", station=0, revision=stale)
        self.assertEqual(self.state(), current)
        self.assertEqual(self.reboot()["station_revision"], current["station_revision"])

    def test_validation_is_atomic(self):
        self.control("language", value=2)
        before, record = self.state(), self.radio.saved
        url = "http://example.test/a"
        for command in [
            dict(action="station_move", station=-1, value=2),
            dict(action="station_move", station=1, value=6),
            dict(action="station_delete", station=6),
            dict(action="station_edit", station=0, name="  ", url=url),
            dict(action="station_edit", station=1, name="A", url="https://:443/"),
            dict(action="station_edit", station=1, name="A", url="https://example.test:0/"),
            dict(action="station_edit", station=1, name="A", url="https://example.test:65536/"),
            dict(action="station_edit", station=1, name="A", url="https://user@example.test/"),
            dict(action="station_edit", station=1, name="A", url="https:/example.test/"),
            dict(action="station_edit", station=0, name="A", url=url+" "*2),
            dict(action="station_import", stations=[["Valid", url], ["Bad","file://local"]]),
            dict(action="station_import", stations=[["Valid", url], ["X"*33,url]]),
            dict(action="station_import", stations=[["Y",url+"a"*192]]),
            dict(action="station_import", stations=[["A",url]]*15),
            dict(action="station_import", stations=[["A",url],["missing"]]),
            dict(action="station_import", stations=[["A",url]], station=2),
            dict(action="language", value=4),
        ]:
            with self.subTest(command=command):
                with self.assertRaises(ValueError):
                    self.radio.device_web_control(dumps(command).encode())
                self.assertEqual(self.state(), before)
                self.assertEqual(self.radio.saved, record)

    def test_https_station_survives_restart_and_http_import(self):
        url = "HtTpS://stream.sunshine-live.de:443/live/mp3-192?quality=High"
        self.control("station_add", name="Sunshine HTTPS", url=url)
        self.control("preset_save", slot=1, station=6)
        self.assertEqual(self.reboot()["station_urls"][6], url)
        self.control("preset_play", slot=1)
        self.clock.now += 1
        self.assertEqual(self.state()["player"]["status"], "Wiedergabe")
        self.assertEqual(self.radio.snapshot()["http_statuses"], [302, 200])

        mixed = [["HTTP", "http://example.test/a"], ["Sunshine HTTPS", url]]
        self.control("station_import", stations=mixed)
        state = self.reboot()
        self.assertEqual(list(map(list, zip(state["stations"], state["station_urls"]))), mixed)
        self.assertEqual(state["presets"][0], 1)

    def test_maximum_escaped_import_language_and_bank_rollover(self):
        self.control("language", value=3)
        url = "http://example.test/"
        entries = [[str(i).ljust(32, '"'), url.ljust(191, chr(92))] for i in range(14)]
        self.control("station_import", stations=entries)
        self.assertEqual(len(self.radio.saved),4096)
        self.assertGreater(len(self.radio.public_web_state(device=True)),4096)
        for i in range(33):
            self.control("preset_save", slot=5, station=i%14)
        after = self.reboot()
        self.assertEqual(after["station_limit"],14)
        self.assertEqual(after["language"],"fr")
        self.assertEqual(after["presets"][4],4)
        self.assertEqual(list(map(list,zip(after["stations"],after["station_urls"]))),entries)
        with self.assertRaises(ValueError):
            self.control("station_add", name="No space", url=url)
        self.control("station_import", stations=entries[:8])
        self.assertEqual(len(self.radio.saved),2048)
        self.assertEqual(self.reboot()["stations"],[e[0] for e in entries[:8]])

    def test_v2_upgrade_preserves_wlan_seed_lan_and_adaptive_stream(self):
        # Reconstruct a pre-manager 2048-byte NXCF v2 fixture with one custom station.
        record = bytearray(2048)
        record[:9] = b"NXCF"+bytes([2,1,1,60,35])
        record[9] = 7
        record[14:18] = b"Test"
        record[47:57] = b"OnlyInTest"
        record[176:178] = bytes([1,0])
        for offset,addr in enumerate([0xc0000250,0xffffff00,0xc0000201,0xc0000202]):
            pos = 178+offset*4
            record[pos:pos+4] = addr.to_bytes(4,"little")
        record[194:199] = b"Extra"
        url = b"http://example.test/one"
        record[227:227+len(url)] = url
        seed = b"SensitiveSeed".ljust(32,b"-")
        record[1994:2026] = seed
        record[-4:] = crc32(record[:-4]).to_bytes(4,"little")
        self.radio.journal.write(bytes(record))
        state = self.reboot()
        self.assertEqual(state["language"],"de")
        self.assertEqual(state["presets"][0],6)
        self.assertEqual(state["stations"][6],"Extra")
        self.assertEqual(state["station_urls"][6],url.decode())
        self.assertEqual(state["lan_profile"],dict(dhcp=False,ip="192.0.2.80",mask="255.255.255.0",
                                                  gateway="192.0.2.1",dns="192.0.2.2"))
        self.control("language",value=1)
        self.control("station_move",station=5,value=2)
        self.assertEqual(self.radio.saved[4],3)
        state = self.reboot()
        self.assertEqual(state["language"],"en")
        self.assertTrue(state["station_urls"][2].endswith("mp3-192"))
        self.assertTrue(self.radio.core.nx_station_url(2).endswith(b"mp3-128"))
        self.assertEqual(state["network"]["ssid"],"Test")
        self.assertTrue(state["network"]["has_key"])
        for secret in [b"OnlyInTest",seed]:
            self.assertIn(secret,self.radio.saved)
            self.assertNotIn(secret,self.radio.public_web_state(device=True))
        self.radio.core.nx_wlan_get_seed.argtypes = [type(create_string_buffer(32))]
        saved = create_string_buffer(32)
        self.assertTrue(self.radio.core.nx_wlan_get_seed(saved))
        self.assertEqual(saved.raw,seed)
