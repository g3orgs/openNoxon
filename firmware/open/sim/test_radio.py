from ctypes import byref, create_string_buffer
from ipaddress import IPv4Address
from unittest import TestCase

from .radio import DhcpPeer, Journal, Lease, Radio


class Clock:
    def __init__(self):
        self.now = 0

    def __call__(self):
        return self.now


class RadioTests(TestCase):
    def setUp(self):
        self.clock = Clock()
        self.radio = Radio(self.clock)
        self.wait()

    def wait(self):
        self.clock.now += 1
        return self.radio.snapshot()

    def keys(self, *keys):
        for key in keys:
            self.radio.press(key)

    def test_playback_buffer_matches_the_simulated_stream(self):
        self.keys("stations", "play")
        self.assertIn("Puffer [----]", self.radio.snapshot()["lcd"][5])
        self.assertIn("Puffer [####]", self.wait()["lcd"][5])
        frame = bytes.fromhex(self.radio.lcd_frame())
        self.assertEqual(frame[5 * 128 + 101] & 2, 0)
        self.keys("stop")
        self.assertFalse(self.radio.snapshot()["lcd"][5].strip())

    def select_wlan_search(self):
        self.keys("up", "ok", "ok", "ok", "down")
        lines = self.radio.snapshot()["lcd"]
        self.assertEqual(lines[0].strip(), "Netzwerk")
        self.assertEqual(lines[2].strip(), "> WiFi suchen")

    def test_network_is_the_only_settings_entry_for_lan_and_wlan(self):
        self.keys("up", "right")
        settings = self.radio.snapshot()["lcd"]
        self.assertEqual([line.strip() for line in settings[1:6]],
                         ["> Netzwerk", "Helligkeit", "Tastentest", "Firmware", "Uhrzeit"])
        self.keys("right")
        lan = self.radio.snapshot()["lcd"]
        self.assertEqual([line.strip() for line in lan[1:6]],
                         ["> Modus: LAN", "IP: DHCP", "Uebernehmen", "", ""])
        self.keys("right")
        wlan = self.radio.snapshot()["lcd"]
        self.assertEqual([line.strip() for line in wlan[1:6]],
                         ["> Modus: WiFi", "WiFi suchen", "WiFi-Name", "WiFi-Schluessel", "IP: DHCP"])
        self.keys("right")
        self.assertEqual(self.radio.snapshot()["lcd"], lan)
        self.assertEqual(self.radio.config()["mode"], "lan")

    def test_wlan_scan_open_network_waits_for_confirmation_then_dhcp(self):
        self.select_wlan_search()
        self.keys("ok")
        self.clock.now += 0.25
        loading = self.radio.snapshot()["lcd"]
        self.assertEqual(loading[0].strip(), "WiFi-Netze")
        self.assertEqual(loading[6].strip(), "Suche laeuft ...")
        self.clock.now += 0.25
        results = self.radio.snapshot()["lcd"]
        self.assertIn("Testnetz", results[1])
        self.assertIn("Gastnetz", results[2])
        self.assertEqual(results[6].strip(), "Geschuetztes Netz")
        self.keys("down")
        self.assertEqual(self.radio.snapshot()["lcd"][6].strip(), "Offenes Netz")
        self.keys("ok")
        draft = self.wait()
        self.assertEqual(draft["lcd"][0].strip(), "Netzwerk")
        self.assertEqual(draft["lcd"][5].strip(), "> Verbinden")
        self.assertEqual(draft["config"]["mode"], "lan")
        self.assertEqual(draft["connected_ip"], "192.0.2.42")
        self.keys("ok")
        self.assertEqual(self.radio.snapshot()["network"], "Verbindet")
        connected = self.wait()
        self.assertEqual(connected["config"]["mode"], "wlan")
        self.assertEqual(connected["config"]["ssid"], "Gastnetz")
        self.assertTrue(connected["config"]["dhcp"])
        self.assertEqual(connected["connected_ip"], "192.0.2.43")

    def test_wlan_scan_secured_network_opens_key_editor(self):
        self.select_wlan_search()
        self.keys("right")
        self.assertIn("Testnetz", self.wait()["lcd"][1])
        self.keys("ok")
        self.assertEqual(self.radio.snapshot()["lcd"][0].strip(), "WiFi-Schluessel")
        self.assertEqual(self.radio.config()["mode"], "lan")

    def search_in_wlan(self):
        self.radio.configure_network({"mode": "wlan", "dhcp": True,
                                      "ssid": "Heimnetz", "psk": "NurImModell"})
        self.wait()
        self.radio.set_link("lan", False)
        saved = self.radio.saved
        self.keys("up", "right", "right", "down")
        self.assertEqual(self.radio.snapshot()["lcd"][2].strip(), "> WiFi suchen")
        self.keys("right")
        return saved

    def test_scan_requires_lan_and_keeps_wlan_connected(self):
        saved = self.search_in_wlan()
        self.assertIsNone(self.radio.scan)
        self.assertEqual(self.wait()["lcd"][6].strip(), "Erst LAN aktivieren")
        self.assert_original_wlan(saved)
        self.keys("back")
        self.assertEqual(self.wait()["lcd"][2].strip(), "> WiFi suchen")
        self.assert_original_wlan(saved)

    def scan_from_connected_wlan(self):
        self.radio.experimental_live_scan = True
        saved = self.search_in_wlan()
        self.assertEqual(self.radio.snapshot()["lcd"][6].strip(), "Suche laeuft ...")
        self.assert_original_wlan(saved)
        return saved

    def assert_original_wlan(self, saved):
        state = self.radio.snapshot()
        self.assertEqual(state["config"]["mode"], "wlan")
        self.assertEqual(state["config"]["ssid"], "Heimnetz")
        self.assertEqual(state["network"], "Verbunden")
        self.assertEqual(state["connected_ip"], "192.0.2.43")
        self.assertEqual(self.radio.saved, saved)
        self.assertNotIn("NurImModell", str(state))

    def test_running_scan_and_new_wlan_draft_can_be_discarded(self):
        saved = self.scan_from_connected_wlan()
        self.keys("back")
        self.assertEqual(self.wait()["lcd"][2].strip(), "> WiFi suchen")
        self.assert_original_wlan(saved)
        self.keys("right")
        self.assertIn("Testnetz", self.wait()["lcd"][1])
        self.keys("right")
        editor = self.radio.snapshot()
        self.assertEqual(editor["lcd"][0].strip(), "WiFi-Schluessel")
        self.assertEqual(editor["lcd"][2].strip(), "")
        self.keys(*"23456789", "play")
        self.assertEqual(self.radio.snapshot()["lcd"][6].strip(), "Testnetz")
        self.assert_original_wlan(saved)
        self.keys("back")
        self.assertEqual(self.wait()["lcd"][0].strip(), "Einstellungen")
        self.assert_original_wlan(saved)

    def test_wlan_switch_saves_new_profile_only_after_dhcp(self):
        saved = self.scan_from_connected_wlan()
        self.assertIn("Testnetz", self.wait()["lcd"][1])
        self.keys("right", *"23456789", "play", "down", "down")
        self.assertEqual(self.radio.snapshot()["lcd"][5].strip(), "> Verbinden")
        self.assert_original_wlan(saved)
        self.keys("right")
        self.assertEqual(self.radio.snapshot()["network"], "Verbindet")
        self.assertEqual(self.radio.saved, saved)
        connected = self.wait()
        self.assertEqual(connected["config"]["ssid"], "Testnetz")
        self.assertEqual(connected["config"]["mode"], "wlan")
        self.assertEqual(connected["connected_ip"], "192.0.2.43")
        self.assertNotIn(b"NurImModell", self.radio.saved)
        self.assertIn(b"adgjmptw", self.radio.saved)
        self.assertNotIn("adgjmptw", str(connected))
        self.radio.startup(self.radio.saved)
        self.assertEqual(self.wait()["config"], connected["config"])

    def test_failed_wlan_switch_reconnects_previous_profile_without_lan(self):
        saved = self.scan_from_connected_wlan()
        self.wait()
        self.keys("right", *"23456789", "play", "down", "down", "right")
        self.assertEqual(self.radio.snapshot()["network"], "Verbindet")
        self.radio.set_link("wlan", False)
        self.assertEqual(self.radio.config()["ssid"], "Heimnetz")
        self.assertEqual(self.radio.saved, saved)
        self.radio.set_link("wlan", True)
        self.wait()
        self.assert_original_wlan(saved)

    def test_manual_wlan_name_and_key_work_without_scanning(self):
        self.select_wlan_search()
        self.keys("down", "right", "2", "3", "4", "play")
        self.keys("down", "right", *"23456789", "play")
        self.assertIsNone(self.radio.scan)
        self.assertEqual(self.radio.config()["mode"], "lan")
        self.keys("down", "down", "right")
        state = self.wait()
        self.assertEqual(state["config"]["ssid"], "adg")
        self.assertEqual(state["connected_ip"], "192.0.2.43")
        self.assertIn(b"adgjmptw", self.radio.saved)
        self.assertNotIn("adgjmptw", str(state))

    def test_scan_reuses_matching_key_and_preserves_static_ipv4(self):
        profile = {"mode": "lan", "dhcp": False, "ssid": "Testnetz",
                   "ip": "192.0.2.63", "mask": "255.255.255.0",
                   "gateway": "192.0.2.1", "dns": "192.0.2.1"}
        self.radio.configure_network({**profile, "psk": "NurImModell"})
        self.wait()
        self.select_wlan_search()
        self.keys("right")
        self.wait()
        self.keys("right")
        draft = self.radio.snapshot()
        self.assertEqual(draft["lcd"][4].strip(), "> WiFi-Schluessel")
        self.assertEqual(draft["lcd"][5].strip(), "IP: Fest")
        self.assertEqual(draft["config"]["mode"], "lan")
        for field in ("IP: Fest", "IP-Adresse", "Netzmaske", "Gateway", "DNS", "Verbinden"):
            self.keys("down")
            self.assertIn("> " + field, [line.strip() for line in self.radio.snapshot()["lcd"]])
        self.keys("right")
        state = self.wait()
        self.assertEqual(state["connected_ip"], profile["ip"])
        self.assertEqual(state["config"], {**profile, "mode": "wlan"})
        self.assertIn(b"NurImModell", self.radio.saved)
        self.assertNotIn("NurImModell", str(state))

    def test_wlan_scan_empty_and_late_results_after_back(self):
        self.select_wlan_search()
        self.keys("ok", "back")
        menu = self.wait()["lcd"]
        self.assertEqual(menu[0].strip(), "Netzwerk")
        self.assertEqual(menu[2].strip(), "> WiFi suchen")
        self.radio.set_link("wlan", False)
        self.keys("ok")
        state = self.wait()
        self.assertEqual(state["lcd"][6].strip(), "Keine Netze gefunden")
        self.assertIn("Erneut suchen", state["lcd"][1])
        self.assertEqual(state["connected_ip"], "192.0.2.42")
        self.radio.set_link("wlan", True)
        self.keys("ok")
        self.assertIn("Testnetz", self.wait()["lcd"][1])

    def test_wlan_key_masks_current_character_in_remote_pixels(self):
        self.select_wlan_search()
        self.keys("down", "down", "ok")
        self.assertEqual(self.radio.snapshot()["lcd"][0].strip(), "WiFi-Schluessel")
        empty = self.radio.lcd_frame()
        self.keys("down")
        masked = self.radio.lcd_frame()
        self.assertNotEqual(masked, empty)
        self.assertEqual(self.radio.snapshot()["lcd"][2].strip(), "*")
        self.keys("down")  # Change the character under the same cursor.
        self.assertEqual(self.radio.lcd_frame(), masked)
        self.assertEqual(self.radio.snapshot()["lcd"][2].strip(), "*")

    def test_remote_multitap_uses_press_time_even_without_screen_polling(self):
        self.select_wlan_search()
        self.keys("down", "ok", "2")
        state = self.radio.snapshot()
        self.assertEqual(state["edit_field"], 1)
        self.assertEqual(state["lcd"][2].strip(), "a")
        self.clock.now += 0.875
        self.keys("2")
        self.assertEqual(self.radio.snapshot()["lcd"][2].strip(), "b")
        self.clock.now += 0.875
        self.keys("2")
        self.clock.now += 1
        self.keys("2", "3")
        self.assertEqual(self.radio.snapshot()["lcd"][2].strip(), "cad")
        volume = self.radio.snapshot()["volume"]
        self.keys("louder", "2", "2")
        self.assertEqual(self.radio.snapshot()["lcd"][2].strip(), "cadB")
        self.keys("previous")
        self.assertEqual(self.radio.snapshot()["lcd"][2].strip(), "cad")
        self.keys("louder", "1", "1", "9", "0", "0", "2")
        self.assertEqual(self.radio.snapshot()["lcd"][2].strip(), "cad.w a")
        self.assertEqual(self.radio.snapshot()["volume"], volume)
        self.keys("back")
        self.assertEqual(self.radio.snapshot()["edit_field"], 0)

    def test_remote_multitap_key_stays_masked_and_front_presets_do_not_type(self):
        self.select_wlan_search()
        self.keys("ok")
        self.wait()
        self.keys("ok", "preset-1", "preset-5")
        self.assertEqual(self.radio.snapshot()["edit_field"], 2)
        self.assertEqual(self.radio.snapshot()["lcd"][2].strip(), "")
        self.keys("2")
        first = self.radio.lcd_frame()
        self.keys("2", "2")
        self.assertEqual(self.radio.lcd_frame(), first)
        self.keys("3", "2", "3", "2", "3", "2", "3")
        self.assertEqual(self.radio.snapshot()["lcd"][2].strip(), "********")
        self.keys("play", "down", "down", "right")
        state = self.wait()
        self.assertEqual(state["config"]["ssid"], "Testnetz")
        self.assertIn(b"cdadadad", self.radio.saved)
        self.assertNotIn("cdadadad", str(state))
        self.assertEqual(state["player"], "Gestoppt")

    def test_sunshine_stop_and_previous_next(self):
        self.assertEqual(self.radio.snapshot()["connected_ip"], "192.0.2.42")
        self.keys("stations", "previous")
        self.assertEqual(self.radio.snapshot()["selected"], 5)
        self.keys("play")
        status = self.wait()
        self.assertEqual(status["player"], "Wiedergabe")
        self.assertEqual(status["http_statuses"], [302, 200])
        self.keys("next")
        self.assertEqual(self.wait()["selected"], 0)
        self.keys("previous", "stop")
        self.assertEqual(self.wait()["player"], "Gestoppt")

    def test_saved_presets_volume_brightness_and_network_after_restart(self):
        self.radio.configure_network({"mode": "wlan", "dhcp": True,
                                      "ssid": "Testnetz", "psk": "Nur-fuer-den-Simulator"})
        state = self.wait()
        self.assertEqual(state["connected_ip"], "192.0.2.43")
        self.assertNotIn("Nur-fuer-den-Simulator", str(state))
        self.keys("stations", "down", "preset-save", "2", "quieter")
        expected_volume = self.radio.core.nx_volume()
        self.assertTrue(self.radio.set_brightness(30))
        self.radio.run()
        saved = self.radio.saved
        self.assertIsNotNone(saved)
        self.radio.startup(saved)
        state = self.wait()
        self.assertEqual((state["brightness"], state["connected_ip"], state["volume"]),
                         (30, "192.0.2.43", expected_volume))
        self.assertEqual(state["player"], "Gestoppt")
        self.keys("2")
        state = self.wait()
        self.assertEqual((state["player"], state["selected"]), ("Wiedergabe", 1))

    def test_interruption_never_restarts_playback(self):
        self.keys("stations", "play")
        self.assertEqual(self.wait()["player"], "Wiedergabe")
        self.radio.set_link("lan", False)
        self.assertEqual(self.wait()["connected_ip"], "")
        self.assertEqual(self.wait()["player"], "Wiedergabefehler")
        self.keys("stop")
        self.radio.set_link("lan", True)
        self.assertEqual(self.wait()["connected_ip"], "192.0.2.42")
        self.assertEqual(self.wait()["player"], "Gestoppt")

    def test_change_interface_invalidates_old_playback(self):
        self.keys("stations", "play")
        self.assertEqual(self.wait()["player"], "Wiedergabe")
        self.radio.configure_network({"mode": "wlan", "dhcp": True,
                                      "ssid": "Testnetz", "psk": "Nur-fuer-den-Simulator"})
        state = self.wait()
        self.assertEqual(state["connected_ip"], "192.0.2.43")
        self.assertEqual(state["player"], "Wiedergabefehler")
        self.keys("stop", "play")
        self.assertEqual(self.wait()["player"], "Wiedergabe")

    def test_bad_settings_are_rejected_and_static_ipv4_works(self):
        data = {"mode": "lan", "dhcp": False, "mask": "255.255.255.0",
                "ip": "192.0.2.63", "gateway": "192.0.2.1", "dns": "192.0.2.1"}
        good = self.radio.snapshot()
        for invalid in (
            {**data, "ip": "999.1.1.1"},
            {**data, "mask": "255.0.255.0"},
            {**data, "dhcp": "true"},
            {**data, "ssid": "abc\0def"},
        ):
            with self.assertRaises(ValueError):
                self.radio.configure_network(invalid)
            self.assertEqual(self.radio.snapshot(), good)
        self.radio.configure_network(data)
        self.assertEqual(self.wait()["connected_ip"], data["ip"])

    def test_physical_key_commands_are_distinct_and_pass_through(self):
        self.keys("up", "ok", "down", "down", "ok")
        self.assertEqual(self.radio.snapshot()["page"], 6)
        for key in ("preset-1", "preset-2", "preset-3", "preset-4", "preset-5",
                    "previous", "next", *"0123456789"):
            snapshots = []
            for flags in ({}, {"held": True}, {"released": True}):
                self.radio.press(key, **flags)
                snapshots.append(tuple(self.radio.snapshot()["lcd"]))
            self.assertEqual(len(set(snapshots)), 3)
        self.keys("back")
        self.assertEqual(self.radio.snapshot()["page"], 3)

    def test_repeated_streams_aborts_and_link_changes(self):
        for attempt in range(120):
            self.keys("stations")
            for _ in range(attempt % 6):
                self.keys("next")
            self.keys("play")
            if attempt % 4 == 0:
                # Abort while still waiting for the HTTP headers.
                self.keys("stop")
            else:
                self.assertEqual(self.wait()["player"], "Wiedergabe")
                if attempt % 4 == 1:
                    self.radio.set_link("lan", False)
                    self.assertEqual(self.wait()["player"], "Wiedergabefehler")
                    self.radio.set_link("lan", True)
                self.keys("stop")
            self.clock.now += 60
            state = self.radio.snapshot()
            self.assertEqual((state["player"], state["connected_ip"]), ("Gestoppt", "192.0.2.42"))


class DhcpTests(TestCase):
    def test_wire_discover_offer_request_ack(self):
        sim = DhcpPeer()
        self.assertEqual(sim.lease(False), "192.0.2.42")
        self.assertEqual(sim.lease(True), "192.0.2.43")
        discover = create_string_buffer(300)
        self.assertEqual(sim.initial(discover, len(discover), 969, sim.mac, None), 300)
        self.assertEqual(discover.raw[:3], b"\x01\x01\x06")
        self.assertEqual(discover.raw[240:243], b"\x35\x01\x01")
        self.assertEqual(sim.initial(discover, 299, 969, sim.mac, None), 0)

    def test_wrong_client_stale_transaction_truncated_and_duplicate(self):
        sim = DhcpPeer()
        router = IPv4Address("192.0.2.1").packed
        address = IPv4Address("192.0.2.42").packed
        reply = sim.response(969, sim.mac, address, router, 2)
        lease = Lease()
        self.assertEqual(sim.reply(reply, len(reply), 969, sim.mac, None, byref(lease)), 2)
        for candidate, xid, mac in (
            (reply, 968, sim.mac),
            (reply, 969, bytes(6)),
            (reply[:-1], 969, sim.mac),
            (reply[:-1] + b"\x35\x01\x02\xff", 969, sim.mac),
            (reply[:-4] + b"\x36\xff", 969, sim.mac),
        ):
            self.assertEqual(sim.reply(candidate, len(candidate), xid, mac, None,
                                       byref(lease)), 0)
            self.assertEqual(bytes(lease.address), address)
        ack = sim.response(969, sim.mac, address, router, 5)
        self.assertEqual(sim.reply(ack, len(ack), 969, sim.mac, address, byref(lease)), 0)


class JournalTests(TestCase):
    def test_interruption_at_every_byte_before_commit(self):
        first = bytes(range(192))
        second = bytes(reversed(first))
        for interrupted in range(256):
            journal = Journal()
            journal.write(first)
            journal.write(second, interrupted)
            self.assertEqual(journal.scan()[2], first)
            journal.write(second)
            self.assertEqual(journal.scan()[2], second)

    def test_corruption_and_generation_wrap(self):
        journal = Journal()
        old = b"\x33" * 192
        new = b"\x77" * 192
        # Set the last generation before wrap and install the new value.
        buf = create_string_buffer(256)
        journal.prepare(buf, 0xFFFFFFFF, old)
        journal.slots[0] = buf.raw
        journal.write(new)
        self.assertEqual(journal.scan(), (1, 0, new))
        journal.slots[1] = journal.slots[1][:20] + b"\x02" + journal.slots[1][21:]
        self.assertEqual(journal.scan(), (0, 0xFFFFFFFF, old))
