from ctypes import c_int, c_uint
from datetime import datetime, timezone
from json import dumps, loads
from unittest import TestCase

from .radio import Radio
from .test_radio import Clock


TONE_STATION = -2


class AlarmTests(TestCase):
    def setUp(self):
        self.time = Clock()
        self.radio = Radio(self.time)
        self.radio.core.nx_clock_sync.argtypes = (c_uint,)
        self.radio.core.nx_clock_sync.restype = c_int
        self.radio.core.nx_use_fine_brightness()
        self.advance(1)

    def advance(self, seconds):
        self.time.now += seconds
        self.radio.run()

    def control(self, action, **data):
        body = dumps(dict(action=action, **data)).encode()
        self.assertEqual(self.radio.device_web_control(body), {"ok": True})

    def state(self):
        return loads(self.radio.public_web_state(device=True))

    def local(self, time):
        self.control("clock", time=time, server="pool.ntp.org", ntp=False, offset=60, dst=True)

    def alarm(self, slot, time, station=5, volume=40, brightness=20, enabled=True):
        self.control("alarm", slot=slot, time=time, station=station, volume=volume, brightness=brightness,
                     alarm_enabled=enabled)

    def test_remote_alarm_edits_are_saved_without_apply(self):
        self.local("00:00")
        self.alarm(1, "07:30", station=0, enabled=False)
        self.alarm(2, "19:25", station=1, volume=60, brightness=70)
        original = self.state()["alarms"]
        press = self.radio.press

        saved = self.radio.saved
        for key in ("home", "ok", "ok"):
            press(key)
        self.assertEqual(self.state()["screen"][0].strip(), "Alarm 1")
        self.assertEqual(self.radio.saved, saved)
        for enabled in (True, False, True):
            saved = self.radio.saved
            press("ok")
            self.assertEqual(self.state()["alarms"][0]["enabled"], enabled)
            self.assertNotEqual(self.radio.saved, saved)

        saved = self.radio.saved
        press("down")
        for digit in "114":
            press(digit)
            if digit == "4":
                self.advance(2.1)  # Keep a partial minute even across the autosave delay.
            self.assertEqual(self.state()["alarms"][0]["time"], "07:30")
            self.assertEqual(self.radio.saved, saved)
        press("7")
        self.assertEqual(self.state()["alarms"][0]["time"], "11:47")
        self.assertNotEqual(self.radio.saved, saved)

        saved = self.radio.saved
        press("up")
        for digit in "2260":
            press(digit)
        self.advance(2.1)
        self.assertEqual(self.state()["alarms"][0]["time"], "11:47")
        self.assertEqual(self.radio.saved, saved)

        for key in ("down", "ok", "down"):
            press(key)
        self.assertTrue(any("Weckton" in row for row in self.state()["screen"]))
        self.advance(1.5)
        self.assertEqual(self.state()["alarms"][0]["station"], 0)
        self.assertEqual(self.radio.saved, saved)
        self.advance(0.6)
        self.assertEqual(self.state()["alarms"][0]["station"], TONE_STATION)
        self.assertNotEqual(self.radio.saved, saved)

        saved = self.radio.saved
        for key in ("ok", "down", "ok", "up"):
            press(key)
        self.assertEqual(self.state()["alarms"][0]["volume"], 40)
        self.assertEqual(self.radio.saved, saved)
        press("back")
        self.assertEqual(self.state()["screen"][0].strip(), "Alarm 1")
        self.assertEqual(self.state()["alarms"][0]["volume"], 45)
        self.assertNotEqual(self.radio.saved, saved)

        saved = self.radio.saved
        for key in ("down", "ok", "down"):
            press(key)
        self.assertEqual(self.state()["alarms"][0]["brightness"], 20)
        self.assertEqual(self.radio.saved, saved)
        press("home")
        self.assertEqual(self.state()["alarms"][0]["brightness"], 10)
        self.assertNotEqual(self.radio.saved, saved)

        for key in ("ok", "ok", "up"):
            press(key)
        self.assertNotIn("Uebernehmen", " ".join(self.state()["screen"]))
        saved = self.radio.saved
        for digit in "42":
            press(digit)
            self.assertEqual(self.state()["alarms"][0]["duration"], 0)
            self.assertEqual(self.radio.saved, saved)
        self.advance(1.5)
        self.assertEqual(self.radio.saved, saved)
        self.advance(0.6)
        self.assertEqual(self.state()["alarms"][0]["duration"], 42)
        self.assertNotEqual(self.radio.saved, saved)

        saved = self.radio.saved
        for digit in "123":
            press(digit)
            self.assertEqual(self.state()["alarms"][0]["duration"], 42)
            self.assertEqual(self.radio.saved, saved)
        press("info")
        self.assertTrue(self.state()["clock_view"])
        persisted = self.radio.saved
        self.assertNotEqual(persisted, saved)

        expected = dict(original[0], enabled=True, time="11:47", station=TONE_STATION,
                        volume=45, brightness=10, duration=123)
        self.radio.startup(persisted)
        self.assertEqual(self.state()["alarms"], [expected, *original[1:]])

    def test_schedule_starts_stream_and_keeps_settings(self):
        self.local("06:59")
        self.alarm(1, "07:00")
        self.alarm(2, "07:00", station=0, volume=60, brightness=70)
        saved = self.radio.saved
        self.radio.startup(saved)
        self.radio.core.nx_use_fine_brightness()
        self.advance(1)
        self.assertEqual(self.state()["alarms"][1]["volume"], 60)
        self.radio.press("info")
        self.assertTrue(self.state()["clock_view"])
        self.advance(59)
        state = self.state()
        self.assertEqual(state["brightness"], 20)
        self.assertEqual(state["player"]["volume"], -42)
        self.assertEqual(state["player"]["station"], 5)
        self.advance(1)
        self.assertEqual(self.state()["player"]["status"], "Wiedergabe")
        self.assertTrue(self.state()["clock_view"])
        self.control("stop")
        self.advance(2)
        self.assertEqual(self.state()["player"]["status"], "Gestoppt")
        self.assertEqual(self.radio.saved, saved)

    def test_power_dismisses_alarm_to_the_clock_before_standby(self):
        self.control("brightness", value=70)
        self.local("06:59")
        self.control("alarm", slot=1, time="07:00", station=5, volume=40, brightness=20,
                     alarm_enabled=True, duration=1)
        self.advance(60)
        self.advance(1)
        before = self.state()
        self.assertEqual(before["player"]["status"], "Wiedergabe")
        self.assertEqual(before["brightness"], 20)
        self.assertFalse(before["clock_view"])

        self.control("key", value=38)
        dismissed = self.state()
        self.assertEqual(dismissed["player"]["status"], "Gestoppt")
        self.assertEqual(dismissed["brightness"], 70)
        self.assertEqual(dismissed["screen"][3].strip(), "07:00")
        self.assertTrue(dismissed["clock_view"])
        self.assertFalse(dismissed["standby"])
        self.assertEqual(dismissed["alarms"], before["alarms"])
        self.advance(60)
        self.assertEqual(self.state()["screen"][3].strip(), "07:01")
        self.assertFalse(self.state()["standby"])
        self.control("key", value=38)
        self.assertTrue(self.state()["standby"])

    def test_alarm_expires_to_clock_even_from_playback(self):
        self.control("brightness", value=70)
        self.local("06:59")
        self.control("alarm", slot=1, time="07:00", station=5, volume=40, brightness=20,
                     alarm_enabled=True, duration=1)
        self.advance(60)
        self.advance(1)
        self.assertEqual(self.state()["player"]["status"], "Wiedergabe")
        self.assertFalse(self.state()["clock_view"])

        self.advance(59)
        expired = self.state()
        self.assertEqual(expired["player"]["status"], "Gestoppt")
        self.assertEqual(expired["screen"][3].strip(), "07:01")
        self.assertEqual(expired["brightness"], 70)
        self.assertTrue(expired["clock_view"])
        self.assertFalse(expired["standby"])

    def test_selected_tone_persists_and_expires_without_network(self):
        self.control("brightness", value=70)
        self.local("06:59")
        self.control("station_import", stations=[])
        self.assertEqual(self.state()["stations"], [])
        self.control("alarm", slot=1, time="07:00", station=TONE_STATION,
                     alarm_enabled=True, volume=40, brightness=20, duration=1)
        self.radio.set_link("lan", False)
        self.radio.startup(self.radio.saved)
        self.radio.core.nx_use_fine_brightness()
        self.assertEqual(self.state()["alarms"][0]["station"], TONE_STATION)

        self.advance(60)
        ringing = self.state()
        self.assertEqual(ringing["connected_ip"], "")
        self.assertEqual(ringing["player"]["status"], "Wiedergabe")
        self.assertTrue(ringing["player"]["alarm_tone"])
        self.assertEqual(ringing["player"]["volume"], -42)
        self.assertEqual(ringing["brightness"], 20)
        self.assertEqual(self.radio.http_statuses, [])

        self.advance(60)
        expired = self.state()
        self.assertFalse(expired["player"]["alarm_tone"])
        self.assertEqual(expired["player"]["status"], "Gestoppt")
        self.assertEqual(expired["brightness"], 70)

    def test_alarm_stream_failure_switches_to_tone_and_power_stops_it(self):
        self.local("06:59")
        self.alarm(1, "07:00")
        self.radio.set_link("stream", False)
        self.advance(60)
        self.advance(1)
        ringing = self.state()
        self.assertEqual(ringing["player"]["status"], "Wiedergabe")
        self.assertTrue(ringing["player"]["alarm_tone"])
        self.assertEqual(ringing["alarms"][0]["station"], 5)

        self.radio.set_link("lan", False)
        self.assertTrue(self.state()["player"]["alarm_tone"])
        self.control("key", value=38)
        dismissed = self.state()
        self.assertEqual(dismissed["player"]["status"], "Gestoppt")
        self.assertFalse(dismissed["player"]["alarm_tone"])
        self.assertFalse(dismissed["standby"])

    def test_playing_alarm_stream_falls_back_when_the_link_drops(self):
        self.local("06:59")
        self.alarm(1, "07:00")
        self.advance(60)
        self.advance(1)
        self.assertEqual(self.state()["player"]["status"], "Wiedergabe")
        self.assertFalse(self.state()["player"]["alarm_tone"])

        self.radio.set_link("stream", False)
        self.assertEqual(self.state()["player"]["status"], "Wiedergabe")
        self.assertTrue(self.state()["player"]["alarm_tone"])
        self.control("stop")
        self.assertFalse(self.state()["player"]["alarm_tone"])

    def test_alarm_stream_stuck_loading_switches_to_tone(self):
        self.local("06:59")
        self.alarm(1, "07:00")
        self.advance(60)
        self.radio.playing.deadline += 180
        self.assertEqual(self.state()["player"]["status"], "Lädt")
        self.advance(25)
        self.assertEqual(self.state()["player"]["status"], "Wiedergabe")
        self.assertTrue(self.state()["player"]["alarm_tone"])

    def test_remap_disable_and_long_press_stay_separate(self):
        self.local("06:59")
        self.alarm(5, "07:00")
        self.control("preset_save", slot=5, station=0)
        self.control("station_move", station=5, value=1)
        self.assertEqual(self.state()["alarms"][4]["station"], 1)
        self.radio.press("home")
        self.radio.press("play")
        self.assertEqual(self.state()["screen"][0].strip(), "Alarme")
        self.radio.key(18)
        self.radio.run()
        self.assertTrue(self.state()["alarms"][4]["enabled"])
        self.assertEqual(self.state()["player"]["status"], "Gestoppt")
        self.radio.long_key(18)
        self.radio.key_up(18)
        self.radio.run()
        current = self.state()
        self.assertFalse(current["alarms"][4]["enabled"])
        self.assertEqual(current["player"]["status"], "Gestoppt")
        self.control("key", value=18)
        self.assertEqual(self.state()["player"]["station"], 0)
        self.control("stop")
        self.radio.press("home")
        self.radio.press("preset-5")
        self.assertEqual(self.state()["player"]["station"], 0)
        self.control("station_delete", station=1)
        alarm = self.state()["alarms"][4]
        self.assertEqual(alarm["station"], -1)
        self.assertFalse(alarm["enabled"])

    def test_fall_back_hour_triggers_once_and_invalid_time_is_rejected(self):
        self.alarm(1, "02:30")
        before = self.state()["alarms"]
        with self.assertRaises(ValueError):
            self.alarm(1, "02:60")
        self.assertEqual(self.state()["alarms"], before)
        # 02:29 local occurs twice on the last Sunday in October.
        first = int(datetime(2026, 10, 25, 0, 29, tzinfo=timezone.utc).timestamp())
        self.assertTrue(self.radio.core.nx_clock_sync(first))
        self.advance(60)
        self.advance(1)
        self.assertEqual(self.state()["player"]["status"], "Wiedergabe")
        self.control("stop")
        self.assertTrue(self.radio.core.nx_clock_sync(first + 3600))
        self.advance(60)
        self.advance(1)
        self.assertEqual(self.state()["clock"]["time"], "02:30")
        self.assertEqual(self.state()["player"]["status"], "Gestoppt")
