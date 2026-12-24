from http.client import HTTPConnection
from http.server import HTTPServer
from json import dumps, loads
from re import search
from threading import Thread
from unittest import TestCase, skipUnless

from .server import Lab, STOCK, WEB_UI, handler
from web.pack_h02 import H01_PATH, build_h02, verify_h02


class BrowserServer(TestCase):
    legacy = False

    def setUp(self):
        self.lab = Lab(candidate=getattr(self, "candidate", None),
                       h03_candidate=getattr(self, "h03_candidate", None))
        self.server = HTTPServer(("127.0.0.1", 0), handler(self.lab, legacy=self.legacy))
        self.runner = Thread(target=self.server.serve_forever)
        self.runner.start()
        self.addCleanup(self.runner.join)
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        self.ticket = None
        status, page = self.call("GET", "/")
        self.assertEqual(status, 200)
        self.ticket = search(rb'name="control-token" content="([^"]*)"', page)[1].decode()

    def call(self, method, path, body=None, headers=None):
        client = HTTPConnection("127.0.0.1", self.server.server_port, timeout=4)
        try:
            client.request(method, path, body, headers or {})
            response = client.getresponse()
            self.policy = response.getheader("Content-Security-Policy", "")
            return response.status, response.read()
        finally:
            client.close()

    def post(self, path, data, binary=False):
        status, result = self.call("POST", path,
                                   data if binary else dumps(data).encode(), {
            "Content-Type": "application/octet-stream" if binary else "application/json",
            "X-OpenNoxon-Simulator": self.ticket,
        })
        return status, loads(result)


class BrowserTests(BrowserServer):
    def test_device_recovery_guide(self):
        path = "/geraet/1003/firmware_update_prepare.asp?dlang=1003/"
        page = self.call("GET", "/geraet")[1]
        self.assertIn(f'href="{path}"'.encode(), page)
        for target in (b"exportSettings", b"exportCsv"):
            self.assertIn(b'id="' + target + b'"', page)
        for index, code in enumerate(("de", "en", "es", "fr")):
            status, _ = self.post("/geraet/api/control", {"action": "language", "value": index})
            self.assertEqual(status, 200)
            status, guide = self.call("GET", path)
            self.assertEqual(status, 200)
            self.assertIn(f"<html lang={code}>".encode(), guide)
            self.assertLess(guide.index(b"#exportSettings"), guide.index(b"Reset"))
            self.assertIn(b"#exportCsv", guide)
            self.assertIn(b"style-src 'self' 'sha256-", self.policy.encode())
        self.assertEqual(self.call("GET", "/1003/firmware_update_prepare.asp")[0], 303)

    def test_device_console_is_separate_and_authorized(self):
        self.assertNotIn("img-src 'self' data:", self.policy)
        status, page = self.call("GET", "/geraet")
        self.assertEqual(status, 200)
        self.assertIn(b'name="viewport"', page)
        self.assertIn(b'data:image/png;base64,', page)
        self.assertIn(b'alt="openNoxon by DM1OK"', page)
        self.assertIn(f'name="control-token" content="{self.ticket}"'.encode(), page)
        self.assertIn("img-src 'self' data:", self.policy)
        self.assertIn("script-src 'self' 'sha256-", self.policy)
        self.assertNotIn("unsafe-inline", self.policy)
        self.assertEqual(self.call("GET", "/geraet/"), (200, page))
        state = loads(self.call("GET", "/geraet/api/state")[1])
        self.assertTrue(state["capabilities"]["playback"])
        self.assertEqual(len(state["screen"]), 8)
        self.assertEqual(len(state["presets"]), 9)
        status, debug = self.call("GET", "/geraet/api/debug")
        self.assertEqual(status, 200)
        self.assertEqual(loads(debug), {"available": False})
        classic = loads(self.call("GET", "/api/state")[1])
        self.assertFalse(classic["capabilities"]["playback"])
        self.assertNotIn("player", classic)
        self.assertEqual(self.post("/api/control", {"action": "stop"})[0], 404)

        headers = {"Content-Type": "application/json", "X-OpenNoxon-Simulator": self.ticket}
        for path in ("/geraet/api/control", "/geraet/api/network"):
            self.assertEqual(self.call("POST", path, b"{}")[0], 403)
            self.assertEqual(self.call("POST", path, b"{}", {
                **headers, "Origin": "http://different.local"})[0], 403)
            self.assertEqual(self.call("POST", path, b"{}", {
                **headers, "Content-Type": "text/plain"})[0], 415)
            self.assertEqual(self.call("POST", path, b'{"missing":', headers)[0], 400)
        self.assertEqual(self.post("/geraet/api/control", {"action": "mute", "value": 1}),
                         (200, {"ok": True}))
        self.assertTrue(loads(self.call("GET", "/state")[1])["muted"])
        self.assertTrue(loads(self.call("GET", "/geraet/api/state")[1])["player"]["muted"])

    def test_device_console_passive_scan_preserves_lan(self):
        now = self.lab.radio.clock() + 1
        self.lab.radio.clock = lambda: now
        state = loads(self.call("GET", "/geraet/api/state")[1])
        self.assertTrue(state["capabilities"]["wlan_scan"])
        self.assertEqual(self.post("/geraet/api/control", {"action": "scan"}), (200, {"ok": True}))
        now += 1
        updated = loads(self.call("GET", "/geraet/api/state")[1])
        self.assertEqual(updated["connected_ip"], state["connected_ip"])
        self.assertEqual(updated["scan"], {"status": "complete", "networks": [
            {"ssid": "Testnetz", "secured": True}, {"ssid": "Gastnetz", "secured": False},
        ]})

    def test_device_console_keeps_mqtt_credentials_scoped_and_write_only(self):
        state_path = "/geraet/api/state"
        control_path = "/geraet/api/control"
        before = loads(self.call("GET", state_path)[1])["mqtt"]
        self.assertFalse(before["enabled"])
        self.assertEqual(before["port"], 1883)
        self.assertTrue(before["topic"].startswith("opennoxon/"))
        settings = {"action": "mqtt", "enabled": True, "host": "broker.example.test", "username": "radio"}
        secret = "NurFuerMQTT!123"
        for invalid in (
            {**settings, "port": 65536},
            {**settings, "host": "mqtt://broker.example.test"},
            {**settings, "username": "", "password": secret},
            {**settings, "base_topic": "haus/+/radio"},
            {**settings, "base_topic": "haus//radio"},
        ):
            status, body = self.post(control_path, invalid)
            self.assertEqual(status, 400)
            self.assertNotIn(secret, str(body))
        self.assertEqual(loads(self.call("GET", state_path)[1])["mqtt"], before)
        self.assertEqual(self.post(control_path, {**settings, "password": secret, "base_topic": "haus/radio",
                                                  "discovery": True}), (200, {"ok": True}))
        self.assertIn(secret.encode(), self.lab.radio.saved)

        updated = loads(self.call("GET", state_path)[1])["mqtt"]
        self.assertTrue(updated["has_password"])
        self.assertEqual(updated["host"], settings["host"])
        self.assertEqual(updated["port"], 1883)
        self.assertEqual(updated["username"], settings["username"])
        self.assertEqual(updated["topic"], "haus/radio")
        self.assertTrue(updated["discovery"])
        self.assertNotIn("password", updated)
        for path in (state_path, "/api/state", "/state"):
            self.assertNotIn(secret.encode(), self.call("GET", path)[1])

        # A saved password can only be reused for the same broker and account.
        self.assertEqual(self.post(control_path, {**settings, "enabled": False}), (200, {"ok": True}))
        self.assertTrue(loads(self.call("GET", state_path)[1])["mqtt"]["has_password"])
        for changes in ({"host": "other.example.test"}, {"port": 65535}, {"username": "other"}):
            self.assertEqual(self.post(control_path, {**settings, **changes})[0], 400)
        self.assertEqual(self.post(control_path, {**settings, "port": 32123, "password": ""}), (200, {"ok": True}))
        config = loads(self.call("GET", state_path)[1])["mqtt"]
        self.assertEqual(config["port"], 32123)
        self.assertFalse(config["has_password"])

    def test_device_console_keeps_key_write_only_across_routes(self):
        values = {"mode": "wlan", "dhcp": True, "ssid": "Testnetz", "psk": "NurFuerDasModell!"}
        self.assertEqual(self.post("/geraet/api/network", values), (200, {"ok": True}))
        self.assertIn(values["psk"].encode(), self.lab.radio.saved)
        invalid = {**values, "ssid": "anderes Netz", "psk": "kurz"}
        status, error = self.post("/geraet/api/network", invalid)
        self.assertEqual(status, 400)
        self.assertNotIn(invalid["psk"], str(error))
        for path, key in (("/geraet/api/state", "network"), ("/api/state", "network"),
                          ("/state", "config")):
            status, body = self.call("GET", path)
            self.assertEqual(status, 200)
            self.assertNotIn(values["psk"].encode(), body)
            network = loads(body)[key]
            self.assertNotIn("psk", network)
            self.assertEqual(network["ssid"], values["ssid"])

    def test_lcd_frame_opt_in_for_state_and_buttons(self):
        self.assertNotIn("lcd_frame", loads(self.call("GET", "/state")[1]))
        status, page = self.call("GET", "/werkstatt?view=lcd")
        self.assertEqual(status, 200)
        logo = self.lab.radio.lcd_frame(logo=True)
        self.assertEqual(len(bytes.fromhex(logo)), 1024)
        self.assertIn(f'data-logo="{logo}"'.encode(), page)
        headers = {"X-OpenNoxon-LCD": "1"}
        state = loads(self.call("GET", "/state", headers=headers)[1])
        self.assertEqual(state["lcd_frame"], self.lab.radio.lcd_frame())
        self.assertEqual(len(bytes.fromhex(state["lcd_frame"])), 1024)
        headers.update({"X-OpenNoxon-Simulator": self.ticket, "Content-Type": "application/json"})
        status, body = self.call("POST", "/key", b'{"key":"stations"}', headers)
        self.assertEqual(status, 200)
        stations = loads(body)
        self.assertEqual(stations["page"], 1)
        self.assertNotEqual(stations["lcd_frame"], state["lcd_frame"])
        self.assertEqual(stations["lcd_frame"], self.lab.radio.lcd_frame())

    @skipUnless(STOCK.is_file(), "local TerraTec 6921 archive required")
    def test_endpoint_checks_and_update_recovery_flow(self):
        status, _ = self.call("GET", "/", headers={"Host": "invalid.local"})
        self.assertEqual(status, 403)
        status, _ = self.call("POST", "/condition")
        self.assertEqual(status, 403)
        stock = STOCK.read_bytes()
        status, payload = self.post("/inspect", stock, binary=True)
        self.assertEqual((status, payload["kind"]), (200, "Original 6921"))
        stale = payload["ticket"]
        self.assertEqual(self.post("/inspect", b"invalid image", binary=True)[0], 400)
        self.assertEqual(self.post("/apply", {"ticket": stale})[0], 400)
        status, prototype = self.post("/stage-model", {})
        self.assertEqual((status, prototype["kind"]), (200, "openNoxon im Modell"))
        status, installed = self.post("/apply", {"ticket": prototype["ticket"]})
        self.assertEqual((status, installed["installed"], installed["bootable"]),
                         (200, "openNoxon im Modell", True))
        status, payload = self.post("/inspect", stock, binary=True)
        status, state = self.post("/apply", {"ticket": payload["ticket"], "interrupted": True})
        self.assertEqual((status, state["bootable"], state["recovery_available"]), (200, False, True))
        status, payload = self.post("/inspect", stock, binary=True)
        status, state = self.post("/apply", {"ticket": payload["ticket"]})
        self.assertEqual((status, state["installed"], state["bootable"]),
                         (200, "Original 6921", True))
        self.assertEqual(self.post("/apply", {"ticket": payload["ticket"]})[0], 400)

    def test_network_and_secret_not_in_status(self):
        status, data = self.post("/network", {
            "mode": "wlan", "dhcp": True, "ssid": "Testnetz", "psk": "Simulationsschluessel",
        })
        self.assertEqual(status, 200)
        self.assertNotIn("Simulationsschluessel", str(data))
        self.assertNotIn("psk", data["config"])
        self.assertEqual(self.post("/brightness", {"value": 20})[1]["brightness"], 20)
        self.assertEqual(self.post("/key", {"key": "stations"})[1]["page"], 1)
        self.assertEqual(self.post("/key", {"key": "stop"})[1]["player"], "Gestoppt")

    def test_native_web_home_and_network(self):
        for path in ("/", "/index.asp"):
            status, html = self.call("GET", path)
            self.assertEqual(status, 200)
            self.assertIn(b"<h1>openNoxon</h1>", html)
            self.assertIn(b"Senderliste", html)
            self.assertIn(b"Netzwerk", html)
            self.assertNotIn(b"My NOXON", html)
        status, _ = self.call("GET", "/1003/firmware_update_prepare.asp?dlang=1003/")
        self.assertEqual(status, 303)
        first = loads(self.call("GET", "/api/state")[1])
        self.assertTrue(first["network"]["dhcp"])
        self.assertIn("Sunshine Live", first["stations"])
        values = {"mode": "wlan", "dhcp": False, "ssid": "Testnetz", "psk": "Nur-der-Labortest",
                  "ip": "192.0.2.77", "mask": "255.255.255.0",
                  "gateway": "192.0.2.1", "dns": "192.0.2.1"}
        status, _ = self.call("POST", "/api/network", dumps(values).encode(), {
            "Content-Type": "application/json", "X-OpenNoxon-Simulator": self.ticket,
            "Origin": "http://different.local",
        })
        self.assertEqual(status, 403)
        self.assertEqual(loads(self.call("GET", "/api/state")[1])["network"], first["network"])
        status, data = self.post("/api/network", values)
        self.assertEqual(status, 200)
        self.assertEqual(data["network"]["ip"], "192.0.2.77")
        self.assertNotIn(values["psk"], str(data))
        self.assertNotIn("psk", data["network"])
        self.assertEqual(self.post("/api/network", {**values, "ip": "300.1.1.1"})[0], 400)
        self.assertEqual(loads(self.call("GET", "/api/state")[1])["network"]["ip"], "192.0.2.77")


@skipUnless(STOCK.is_file() and H01_PATH.is_file(), "local 6921 and H01 packages required")
class CandidateBrowserTests(BrowserServer):
    """Rehearse the accepted H02 and stock packages with the product console."""

    @classmethod
    def setUpClass(cls):
        asset = WEB_UI.read_bytes().replace(b"{{LOCAL_TOKEN}}", b"")
        cls.candidate = build_h02(H01_PATH.read_bytes(), asset, "20261221072000")

    def test_actual_h02_rollback_via_product_route(self):
        status, _ = self.call("GET", "/1003/firmware_update_prepare.asp?dlang=1003/")
        self.assertEqual(status, 303)
        stock = STOCK.read_bytes()
        boot = self.lab.nor.boot_digest()
        status, staged = self.post("/inspect", self.candidate, binary=True)
        self.assertEqual((status, staged["kind"]), (200, "openNoxon H02"))
        status, state = self.post("/apply", {"ticket": staged["ticket"]})
        self.assertEqual((status, state["installed"], state["bootable"]),
                         (200, "openNoxon H02", True))
        status, rollback = self.post("/inspect", stock, binary=True)
        self.assertEqual((status, rollback["kind"]), (200, "Original 6921"))
        self.assertEqual(self.post("/apply", {"ticket": rollback["ticket"], "interrupted": True})[0], 200)
        self.assertEqual(self.call("GET", "/index.asp")[0], 303)
        self.assertEqual(self.call("GET", "/api/state")[0], 503)
        self.assertEqual(self.call("GET", "/geraet")[0], 303)
        self.assertEqual(self.call("GET", "/geraet/api/state")[0], 503)
        self.assertEqual(self.post("/geraet/api/control", {"action": "stop"})[0], 503)
        self.assertEqual(self.call("GET", "/1000/bl_firmware_update.asp")[0], 303)
        status, rollback = self.post("/inspect", stock, binary=True)
        self.assertEqual(status, 200)
        status, state = self.post("/apply", {"ticket": rollback["ticket"]})
        self.assertEqual((status, state["installed"], state["bootable"]),
                         (200, "Original 6921", True))
        self.assertEqual(self.lab.nor.boot_digest(), boot)

    def test_legacy_server_serves_the_exact_packaged_root(self):
        legacy = handler(self.lab, legacy=True)
        self.server.RequestHandlerClass = legacy
        root = verify_h02(H01_PATH.read_bytes(), self.candidate)
        self.assertEqual(self.call("GET", "/index.asp"), (200, root))
        self.assertEqual(self.call("GET", "/api/state")[0], 404)
        self.assertEqual(self.call("GET", "/geraet")[0], 404)
        self.assertEqual(self.call("GET", "/geraet/api/state")[0], 404)
        self.assertEqual(self.call("GET", "/1003/status_information.asp?dlang=1003/")[0], 200)
        self.assertIn(b'/1003/wireless_network_config.asp?dlang=1003/', root)
        self.assertIn(b'/1003/firmware_update_prepare.asp?dlang=1003/', root)
