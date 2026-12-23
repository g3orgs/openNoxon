"""Drive the device C API through the simulator library, without sockets."""
from ctypes import c_int, create_string_buffer
from json import dumps, loads
from unittest import TestCase

from .radio import Radio
from .test_radio import Clock


class WebApiTests(TestCase):
    def setUp(self):
        self.clock = Clock()
        self.radio = Radio(self.clock)
        self.clock.now = 1

    def state(self):
        return loads(self.radio.public_web_state())

    def configure(self, data):
        return loads(self.radio.public_web_configure(dumps(data).encode("ascii")))

    def device_state(self):
        return loads(self.radio.public_web_state(device=True))

    def control(self, action, **fields):
        body = dumps({"action": action, **fields}).encode()
        self.assertEqual(self.radio.device_web_control(body), {"ok": True})

    def test_alarm_duration_is_optional_validated_and_persistent(self):
        profile = dict(slot=1, time="08:15", station=5, volume=40, brightness=20, alarm_enabled=True)
        self.assertEqual(self.device_state()["alarms"][0]["duration"], 0)
        self.control("alarm", **profile, duration=1440)
        saved = self.device_state()["alarms"][0]
        self.assertEqual(saved["duration"], 1440)
        profile.update(time="08:16", volume=55)
        for duration in (-1, 1441, 15.5, None):
            with self.assertRaises(ValueError):
                self.control("alarm", **profile, duration=duration)
        self.assertEqual(self.device_state()["alarms"][0], saved)

        self.control("alarm", **profile)
        self.radio.startup(self.radio.saved)
        alarm = self.device_state()["alarms"][0]
        self.assertEqual((alarm["time"], alarm["volume"], alarm["duration"]), ("08:16", 55, 1440))
        self.control("alarm", **profile, duration=0)
        self.assertEqual(self.device_state()["alarms"][0]["duration"], 0)

    def test_device_controls_follow_the_same_event_loop(self):
        first = self.device_state()
        self.assertEqual(first["connected_ip"], "192.0.2.42")
        self.assertTrue(first["capabilities"]["wlan"])
        self.assertEqual(first["player"]["station"], -1)
        self.control("play", station=5)
        self.assertEqual(self.device_state()["player"]["status"], "Lädt")
        self.clock.now += 1
        self.assertEqual(self.device_state()["player"]["status"], "Wiedergabe")
        self.assertEqual(self.radio.http_statuses, [302, 200])
        self.control("stop")
        self.control("mute", value=1)
        self.control("volume", value=-48)
        self.control("brightness", value=80)
        self.control("station_add", name="Internes Radio", url="http://ice1.somafm.com/test.mp3")
        self.control("preset_save", slot=3, station=6)
        self.control("preset_play", slot=3)
        self.clock.now += 1
        state = self.device_state()
        self.assertEqual(state["brightness"], 80)
        self.assertEqual(state["stations"][6], "Internes Radio")
        self.assertEqual(state["presets"][2], 6)
        self.assertEqual(state["player"]["station"], 6)
        self.assertEqual(state["player"]["volume"], -48)
        self.assertEqual(state["screen"], self.radio.snapshot()["lcd"])
        self.assertEqual(state["player"]["muted"], self.radio.snapshot()["muted"])

    def test_device_favorites_and_virtual_remote(self):
        self.control("key", value=31)
        self.control("key", value=34)
        self.assertEqual(self.device_state()["favorites"], [0])
        self.control("station_move", station=0, value=2)
        self.assertEqual(self.device_state()["favorites"], [2])
        self.radio.startup(self.radio.saved)
        self.clock.now += 1
        self.assertEqual(self.device_state()["favorites"], [2])
        self.control("key", value=33)
        self.assertEqual(self.device_state()["screen"][0].strip(), "Favoriten")
        self.control("key", value=8)
        self.clock.now += 1
        self.assertEqual(self.device_state()["player"]["status"], "Wiedergabe")
        request = self.radio.core.nx_player_request()
        self.control("key", value=36)
        state = self.device_state()
        self.assertTrue(state["clock_view"])
        self.assertEqual(state["screen"][0].strip(), "Uhrzeit")
        self.assertIn("%", state["screen"][7])
        self.assertEqual(self.radio.core.nx_player_request(), request)
        self.control("key", value=36)
        self.assertFalse(self.device_state()["clock_view"])
        self.assertEqual(self.radio.core.nx_player_request(), request)
        self.control("favorite", station=2, value=0)
        self.assertEqual(self.device_state()["favorites"], [])
        self.control("key", value=7)
        self.assertEqual(self.device_state()["screen"][0].strip(), "openNoxon")
        self.control("key", value=37)
        self.assertEqual(self.device_state()["screen"][0].strip(), "Wiedergabe")
        self.assertEqual(self.radio.core.nx_player_request(), request)
        for action, value in (("key", 39), ("key", 0), ("key_hold", 36), ("key_hold", 38)):
            with self.assertRaises(ValueError):
                self.control(action, value=value)

        self.assertFalse(self.device_state()["standby"])
        self.control("key", value=38)
        standby = self.device_state()
        self.assertTrue(standby["standby"])
        self.assertEqual(standby["player"]["status"], "Gestoppt")
        self.assertEqual(self.radio.lcd_frame(), "00" * 1024)
        self.control("key", value=38)
        awake = self.device_state()
        self.assertFalse(awake["standby"])
        self.assertEqual(awake["player"]["status"], "Gestoppt")
        self.assertEqual(awake["screen"][0].strip(), "Wiedergabe")
        self.control("key", value=38)
        self.control("play", station=2)
        self.clock.now += 1
        self.assertFalse(self.device_state()["standby"])
        self.assertEqual(self.device_state()["player"]["status"], "Wiedergabe")
        self.assertEqual(self.device_state()["player"]["station"], 2)

    def test_device_profile_staging_and_validation(self):
        profile = {"mode": "wlan", "dhcp": True, "stage": True,
                   "ssid": "Testnetz", "psk": "NurBeimSchreiben"}
        raw = dumps(profile).encode()
        self.assertEqual(self.radio.device_network(raw, len(raw), 0), 1)
        self.assertEqual(self.device_state()["network"]["ssid"], "")
        self.assertEqual(self.radio.device_web_configure(raw), {"ok": True})
        state = self.device_state()
        self.assertEqual(state["network"]["mode"], "lan")
        self.assertEqual(state["connected_ip"], "192.0.2.42")
        self.assertEqual(state["network"]["ssid"], profile["ssid"])
        self.assertNotIn(profile["psk"], str(state))
        self.radio.device_web_configure(b'{"mode":"wlan","dhcp":true,"ssid":"Testnetz"}')
        self.clock.now += 1
        self.assertEqual(self.device_state()["connected_ip"], "192.0.2.43")
        self.assertIn(profile["psk"].encode(), self.radio.saved)

    def test_device_controls_reject_invalid_json_before_mutation(self):
        first = self.device_state()
        for body in (b"", b"[]", b'{"action":"stop",}', b'{"action":"stop","action":"play"}',
                     b'{"action":"play","station":99}', b'{"action":"volume","value":-4.5}',
                     b'{"action":"volume","value":-10}', b'{"action":"mute","value":true}',
                     b'{"action":"preset_save","slot":10,"station":0}',
                     b'{"action":"station_add","name":"X","url":"file:///test.mp3"}',
                     b'{"action":"stop"}' + b" " * 2048):
            with self.subTest(payload=body):
                with self.assertRaises(ValueError):
                    self.radio.device_web_control(body)
                self.assertEqual(first, self.device_state())

    def test_device_scan_works_on_lan_after_stop(self):
        self.control("play", station=0)
        self.control("scan")
        denied = self.device_state()
        self.assertEqual(denied["scan"], {"status": "failed", "networks": []})
        self.assertEqual(denied["screen"][6].strip(), "Bitte erst Stop")
        self.assertEqual(denied["player"]["station"], 0)
        self.control("stop")
        self.control("scan")
        self.assertEqual(self.device_state()["scan"]["status"], "running")
        self.clock.now += 1
        results = self.device_state()
        self.assertEqual(results["network"]["mode"], "lan")
        self.assertEqual(results["scan"]["status"], "complete")
        self.assertIn({"ssid": "Testnetz", "secured": True}, results["scan"]["networks"])

    def test_device_scan_and_back_preserve_connected_wlan(self):
        profile = {"mode": "wlan", "dhcp": True, "ssid": "Testnetz", "psk": "NurImModell"}
        self.radio.device_web_configure(dumps(profile).encode())
        self.clock.now += 1
        original = self.device_state()
        self.assertEqual(original["connected_ip"], "192.0.2.43")
        saved = self.radio.saved
        self.control("scan")
        refused = self.device_state()
        self.assertEqual(refused["scan"], {"status": "failed", "networks": []})
        self.assertEqual(refused["screen"][6].strip(), "Erst LAN aktivieren")
        self.radio.press("back")
        self.radio.experimental_live_scan = True
        self.control("scan")
        running = self.device_state()
        self.assertEqual(running["scan"]["status"], "running")
        self.clock.now += 1
        results = self.device_state()
        self.assertEqual(results["scan"]["status"], "complete")
        self.assertIn({"ssid": "Testnetz", "secured": True}, results["scan"]["networks"])
        self.assertIn({"ssid": "Gastnetz", "secured": False}, results["scan"]["networks"])
        self.radio.press("back")
        cancelled = self.device_state()
        self.assertEqual(cancelled["scan"], {"status": "idle", "networks": []})
        for state in (refused, running, results, cancelled):
            self.assertEqual(state["connected_ip"], original["connected_ip"])
            self.assertEqual(state["network"], original["network"])
            self.assertNotIn(profile["psk"], str(state))
        self.assertEqual(self.radio.saved, saved)

    def test_device_wpa2_requires_and_keeps_browser_seed_private(self):
        setup = self.radio.core.nx_web_set_device_storage
        setup.argtypes = [c_int, c_int]
        setup.restype = None
        setup(1, 1)
        try:
            request = {"mode": "wlan", "dhcp": True, "ssid": "Testnetz", "psk": "NurBeimSchreiben"}
            seed = "a579" * 16
            for body in (request, {**request, "seed": "0" * 64}, {**request, "seed": "zu kurz"},
                         {**request, "seed": seed, "psk": ""}):
                raw = dumps(body).encode()
                self.assertEqual(self.radio.device_network(raw, len(raw), 0), -1)
                self.assertEqual(self.device_state()["network"]["mode"], "lan")
            raw = dumps({**request, "seed": seed}).encode()
            self.assertEqual(self.radio.device_network(raw, len(raw), 0), 1)
            self.assertEqual(self.radio.device_web_configure(raw), {"ok": True})
            state = self.device_state()
            self.assertTrue(state["capabilities"]["durable_settings"])
            self.assertTrue(state["capabilities"]["wlan_seed"])
            self.assertNotIn(seed, str(state))
            self.assertNotIn(request["psk"], str(state))
        finally:
            setup(0, 0)

    def test_device_status_and_our_station_list(self):
        state = self.state()
        self.assertEqual(state["network"]["mode"], "lan")
        self.assertFalse(state["capabilities"]["playback"])
        self.assertEqual(state["connected_ip"], "192.0.2.42")
        self.assertTrue(state["network"]["dhcp"])
        self.assertEqual(state["stations"][-1], "Sunshine Live")

    def test_wlan_secret_is_write_only_and_static_ipv4_persists(self):
        test_key = 'Laborschluessel"0123\\!'
        names = 'WLAN "Test" \\'
        data = {"mode": "wlan", "dhcp": False, "ssid": names, "psk": test_key,
                "ip": "192.0.2.70", "mask": "255.255.255.0",
                "gateway": "192.0.2.1", "dns": "192.0.2.5"}
        self.configure(data)
        self.clock.now += 1
        state = self.state()
        self.assertEqual(state["network"]["ssid"], names)
        self.assertEqual(state["connected_ip"], data["ip"])
        self.assertNotIn("psk", state["network"])
        self.assertNotIn(test_key, str(state))
        record = self.radio.saved
        self.assertIn(test_key.encode(), record)

        self.configure({"mode": "wlan", "dhcp": False})
        self.assertIn(test_key.encode(), self.radio.saved)
        self.radio.startup(self.radio.saved)
        self.clock.now += 1
        self.assertEqual(self.state()["network"]["gateway"], data["gateway"])

        other = {"mode": "wlan", "dhcp": True, "ssid": "anderes Netz"}
        for candidate, has_key in ((other, False), ({**other, "psk": test_key}, True),
                                   ({**other, "psk": ""}, False)):
            previous = self.radio.saved
            self.configure(candidate)
            self.assertEqual(self.radio.saved, previous)
            self.clock.now += 1
            connected = self.state()
            self.assertEqual(connected["connected_ip"], "192.0.2.43")
            self.assertEqual(connected["network"]["ssid"], other["ssid"])
            self.assertEqual(test_key.encode() in self.radio.saved, has_key)
            self.assertNotIn(test_key, str(connected))

    def test_bad_requests_leave_configuration_alone(self):
        previous = self.state()["network"]
        for malformed in (b"", b"[]", b"{}", b'{"mode":"wlan","dhcp":true,}',
                          b'{"mode":"wlan","dhcp":true,"dhcp":false}',
                          b'{"mode":"lan","dhcp":"true"}',
                          b'{"mode":"lan","dhcp":true,"extra":null}',
                          b'{"mode":"wlan","dhcp":true,"ssid":"\\u0000"}',
                          b'{"mode":"wlan","dhcp":false,"ssid":"x","ip":"192.0.2.99","mask":"255.0.255.0"}',
                          b'{"mode":"wlan","dhcp":true,"ssid":"Name","psk":"short"}',
                          b" " * 2049):
            with self.subTest(payload=malformed):
                with self.assertRaises(ValueError):
                    self.radio.public_web_configure(malformed)
                self.assertEqual(previous, self.state()["network"])

    def test_short_output_buffer_fails_safely(self):
        buffer = create_string_buffer(b"\xff" * 7, 8)
        self.assertEqual(self.radio.api_state(buffer, 3), 0)
        self.assertEqual(buffer.raw[2:4], b"\0\xff")
        self.assertEqual(self.radio.api_state(buffer, 0), 0)
