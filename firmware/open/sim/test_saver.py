from json import dumps, loads
from unittest import TestCase

from .radio import Radio
from .test_radio import Clock


class SaverTests(TestCase):
    def setUp(self):
        self.time = Clock()
        self.radio = Radio(self.time)
        self.advance(1)

    def advance(self, seconds):
        self.time.now += seconds
        self.radio.run()

    def control(self, action, **fields):
        return self.radio.device_web_control(dumps(dict(action=action, **fields)).encode())

    def state(self):
        return loads(self.radio.public_web_state(device=True))

    def test_idle_enters_clock_while_stream_keeps_playing(self):
        self.control("saver", seconds=2)
        self.control("play", station=5)
        self.advance(1)
        request = self.radio.core.nx_player_request()
        self.assertEqual(self.state()["player"]["status"], "Wiedergabe")
        self.assertFalse(self.state()["clock_view"])
        self.advance(1.05)
        self.assertTrue(self.state()["clock_view"])
        self.assertEqual(self.state()["player"]["station"], 5)
        self.assertEqual(self.radio.core.nx_player_request(), request)
        self.radio.press("back")
        self.assertEqual(self.state()["screen"][0].strip(), "Wiedergabe")
        self.advance(1.4)
        self.control("volume", value=-43)
        self.advance(1.3)
        self.assertFalse(self.state()["clock_view"])
        self.advance(.8)
        self.assertTrue(self.state()["clock_view"])
        self.assertEqual(self.radio.core.nx_player_request(), request)

    def test_duration_persistence_zero_and_validation(self):
        self.control("saver", seconds=3600)
        self.assertEqual(self.radio.saved[4], 7)
        self.radio.startup(self.radio.saved)
        self.assertEqual(self.state()["saver_seconds"], 3600)
        for value in (-1, 3601):
            with self.assertRaises(ValueError):
                self.control("saver", seconds=value)
        self.assertEqual(self.state()["saver_seconds"], 3600)
        self.control("saver", seconds=0)
        self.advance(3601)
        self.assertFalse(self.state()["clock_view"])
        self.assertEqual(self.state()["saver_seconds"], 0)

    def test_brightness_and_duration_web_update_is_atomic_and_persistent(self):
        self.assertEqual(self.state()["saver_brightness"], 100)
        normal_brightness = self.state()["brightness"]
        self.control("saver", seconds=90, brightness=27)
        for seconds, brightness in ((120, -1), (120, 101), (3601, 45)):
            with self.assertRaises(ValueError):
                self.control("saver", seconds=seconds, brightness=brightness)
        state = self.state()
        self.assertEqual((state["saver_seconds"], state["saver_brightness"]), (90, 27))
        self.assertEqual(state["brightness"], normal_brightness)

        self.control("saver", seconds=90, brightness=0)
        self.control("saver", seconds=0)
        self.radio.startup(self.radio.saved)
        state = self.state()
        self.assertEqual((state["saver_seconds"], state["saver_brightness"]), (0, 0))
        self.assertEqual(state["brightness"], normal_brightness)

    def test_radio_number_input_has_no_timeout_or_preset_action(self):
        self.control("preset_save", slot=1, station=5)
        self.control("saver", seconds=2)
        self.radio.press("settings")
        for _ in range(10):
            view = self.state()["screen"]
            if any(row.startswith("> Bildschirmschoner") for row in view):
                break
            self.radio.press("down")
        self.radio.press("play")
        self.assertEqual(self.state()["screen"][0].strip(), "Bildschirmschoner")
        self.advance(10)
        self.assertFalse(self.state()["clock_view"])
        self.radio.press("1")
        self.radio.press("2")
        self.radio.press("down")
        self.radio.press("3")
        self.radio.press("0")
        self.radio.press("play")
        self.assertEqual(self.state()["saver_seconds"], 12)
        self.assertEqual(self.state()["saver_brightness"], 30)
        self.assertEqual(self.state()["player"]["status"], "Gestoppt")
        self.radio.press("home")
        self.advance(12.1)
        self.assertTrue(self.state()["clock_view"])
        self.assertEqual(self.radio.snapshot()["backlight"], 30)
        self.radio.press("back")
        self.assertEqual(self.radio.snapshot()["backlight"], self.radio.snapshot()["brightness"])
        self.radio.startup(self.radio.saved)
        self.assertFalse(self.state()["clock_view"])
        self.advance(12.1)
        self.assertEqual(self.radio.snapshot()["backlight"], 30)
