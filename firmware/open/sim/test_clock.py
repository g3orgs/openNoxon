"""Radio clock, public controls and persistent settings. No live time service."""
from ctypes import POINTER, byref, c_uint, c_uint32
from datetime import datetime, timezone
from json import dumps, loads
from unittest import TestCase

from .radio import Radio
from .test_radio import Clock


class ClockTests(TestCase):
    def setUp(self):
        self.counter = Clock()
        self.radio = Radio(self.counter)
        self.sync = self.radio.core.nx_clock_sync
        self.sync.argtypes = [c_uint]

    def read(self):
        return loads(self.radio.public_web_state(device=True))

    def configure(self, **args):
        data = dict(action="clock", ntp=True, server="pool.ntp.org", time="--:--", offset=60, dst=True)
        data.update(args)
        return self.radio.device_web_control(dumps(data).encode())

    def test_manual_midnight_timer_wrap_and_restart(self):
        self.counter.now = 4294950
        self.configure(ntp=False, time="23:59")
        record = self.radio.saved
        self.assertFalse(self.sync(1780000000))
        self.counter.now += 59
        self.assertEqual(self.read()["clock"]["time"], "23:59")
        self.counter.now += 1
        self.assertEqual(self.read()["clock"]["time"], "00:00")
        self.assertEqual(self.radio.saved, record)
        self.radio.startup(record)
        self.assertEqual(self.read()["clock"]["time"], "23:59")
        self.assertFalse(self.read()["clock"]["ntp"])

    def test_european_transitions_and_fractional_offset(self):
        self.assertEqual(self.read()["clock"]["time"], "--:--")
        for month, day, before, after in ((3, 29, "01:59", "03:00"), (10, 25, "02:59", "02:00")):
            utc = int(datetime(2026, month, day, 0, 59, 59, tzinfo=timezone.utc).timestamp())
            self.assertTrue(self.sync(utc))
            self.assertEqual(self.read()["clock"]["time"], before)
            self.counter.now += 1
            self.assertEqual(self.read()["clock"]["time"], after)
        self.configure(offset=345, dst=False)
        self.assertEqual(self.read()["clock"]["time"], "06:45")
        self.configure(offset=-210, dst=False)
        self.assertEqual(self.read()["clock"]["time"], "21:30")
        self.assertTrue(self.read()["clock"]["synced"])
        self.configure(server="time.example.test")
        self.assertFalse(self.read()["clock"]["synced"])
        self.assertEqual(self.read()["clock"]["time"], "--:--")

    def test_utc_requires_network_time_and_keeps_ticking(self):
        utc = self.radio.core.nx_clock_utc
        utc.argtypes = [POINTER(c_uint32)]
        epoch = c_uint32()
        self.assertFalse(utc(byref(epoch)))
        from_ntp = 1780000000
        self.assertTrue(self.sync(from_ntp))
        self.assertTrue(utc(byref(epoch)))
        self.assertEqual(epoch.value, from_ntp)
        self.counter.now += 60
        self.read()
        self.assertTrue(utc(byref(epoch)))
        self.assertEqual(epoch.value, from_ntp + 60)
        self.configure(ntp=False, time="13:37")
        self.assertFalse(utc(byref(epoch)))

    def test_radio_digits_and_cancel(self):
        for key in ("settings", "down", "down", "down", "down", "right", "right",
                    "down", "1", "3", "3", "7", "right"):
            self.radio.press(key)
        self.assertEqual(self.read()["clock"]["time"], "13:37")
        self.assertFalse(self.read()["clock"]["ntp"])
        for key in ("right", "right", "back"):
            self.radio.press(key)
        self.assertFalse(self.read()["clock"]["ntp"])

    def test_invalid_is_atomic(self):
        self.configure(ntp=False, time="09:10")
        record = self.radio.saved
        for args in (dict(ntp=False, time="24:00"), dict(ntp=False, time="03:60"),
                     dict(ntp=False, time="10:3"), dict(offset=75, server="x..y"),
                     dict(offset=-735), dict(offset=841), dict(offset=14),
                     dict(server="1.2.3.999"), dict(server=""), dict(server="-bad"),
                     dict(server="a"*64), dict(server="http://example.test/"), dict(dst=1)):
            with self.subTest(args=args), self.assertRaises(ValueError):
                self.configure(**args)
            self.assertEqual(self.radio.saved, record)
            self.assertEqual(self.read()["clock"]["time"], "09:10")

    def test_upgrade_v3_at_eight_and_fourteen_rows(self):
        for count in (8, 14):
            rows = [[str(i), "http://example.test/" + str(i)] for i in range(count)]
            self.configure()
            self.radio.device_web_control(dumps(dict(action="station_import", stations=rows)).encode())
            legacy = self.radio.saved
            self.assertEqual(legacy[4], 3)
            self.radio.startup(legacy)
            self.configure(server="time.example.test", offset=345, dst=False)
            upgraded = self.radio.saved
            self.assertEqual(upgraded[4], 4)
            self.radio.startup(upgraded)
            data = self.read()
            self.assertEqual(list(map(list, zip(data["stations"], data["station_urls"]))), rows)
            self.assertEqual(data["clock"], dict(ntp=True, server="time.example.test", time="--:--",
                                                offset=345, dst=False, synced=False))
