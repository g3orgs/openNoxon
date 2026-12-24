"""Loopback HTTP interface for openNoxon simulation and recovery rehearsals."""
import argparse
from base64 import b64encode
from dataclasses import asdict
from datetime import datetime
from hashlib import sha256
from http.server import BaseHTTPRequestHandler, HTTPServer
from json import JSONDecodeError, dumps, loads
from pathlib import Path
import re
from secrets import compare_digest, token_urlsafe
from struct import unpack_from
from sys import stderr
from urllib.parse import urlsplit

from .radio import Radio
from update.package import build_bcd
from update.recovery import (
    MAX_UPLOAD_SIZE, T08_HASH, WEB_LENGTH_FIELD, RecoveryModel, RecoveryState, inspection,
    read_package,
)
from web.pack_h02 import H01_PATH, verify_h02

SIM = Path(__file__).resolve().parent
WEB_UI = SIM.parent / "web/ui/index.html"
DEVICE_UI = SIM.parent / "web/ui/device.html"
STOCK = SIM.parents[1] / "original/TerraTec_NOXON_90elf_Firmware_6921.zip"
FIXTURE_HASHES = {T08_HASH: "Testbuild T08"}
SMALL_REQUEST = 4096
CSP = "default-src 'self'; frame-ancestors 'none'; form-action 'self'; base-uri 'none'"


def product_page(policy_token, embedded=None, *, source=WEB_UI):
    data = (embedded if embedded is not None else
            source.read_bytes().replace(b"{{LOCAL_TOKEN}}", policy_token.encode("ascii")))
    directives = []
    for tag in (b"style", b"script"):
        parts = re.findall(rb"<"+tag+rb">([\s\S]*?)</"+tag+rb">", data)
        allowed = " ".join("'sha256-" + b64encode(sha256(part).digest()).decode() + "'" for part in parts)
        directives.append(tag.decode() + "-src 'self' " + allowed)
    return data, CSP + "; " + "; ".join(directives)


class Lab:
    def __init__(self, radio=None, candidate=None, h03_candidate=None):
        self.radio = radio if radio is not None else Radio()
        self.stock_bytes = STOCK.read_bytes() if STOCK.is_file() else None
        self.nor = RecoveryModel(read_package(self.stock_bytes)) if self.stock_bytes else None
        self.package = None
        self.ticket = None
        self.recent_recovery = (self.nor.state if self.nor is not None else
                                RecoveryState(True, False, "openNoxon-Simulator", ()))
        self.hashes = dict(FIXTURE_HASHES)
        self.verified_web_sizes = {}
        self.embedded_page = None
        if candidate is not None:
            page = verify_h02(H01_PATH.read_bytes(), candidate)
            expected = WEB_UI.read_bytes().replace(b"{{LOCAL_TOKEN}}", b"")
            if page.rstrip(b" ") != expected or b"{{LOCAL_TOKEN}}" in page:
                raise ValueError("Die H02-Datei gehört zu einer anderen Weboberfläche.")
            self._register_verified(candidate, page, "openNoxon H02")
        if h03_candidate is not None:
            from web.pack_h03 import H02_PATH, verify_h03

            page = verify_h03(H02_PATH.read_bytes(), h03_candidate)
            self._register_verified(h03_candidate, page, "openNoxon H03")

    def _register_verified(self, candidate, page, kind):
        digest = sha256(candidate).hexdigest()
        web_size, = unpack_from("<I", candidate, WEB_LENGTH_FIELD)
        package = read_package(candidate, project_hashes={digest: kind},
                               verified_web_sizes={digest: web_size})
        self.hashes[package.digest] = package.kind
        self.verified_web_sizes[package.digest] = web_size
        self.embedded_page = page

    def snapshot(self):
        return {
            **self.radio.snapshot(),
            "flash_model": {
                "available": self.nor is not None,
                "image": self.recent_recovery.installed,
                "bootable": self.recent_recovery.bootable,
                "recoverable": self.recent_recovery.recovery_available,
            },
        }

    def inspect(self, data):
        # A failed upload must not allow resubmitting a previously staged file.
        self.package, self.ticket = None, None
        if self.nor is None:
            raise ValueError("Für das Flash-Modell fehlt das lokale TerraTec-Paket 6921.")
        return self.stage(read_package(data, project_hashes=self.hashes,
                                       verified_web_sizes=self.verified_web_sizes))

    def stage(self, package):
        self.package, self.ticket = package, token_urlsafe(24)
        return {**inspection(package), "ticket": self.ticket}

    def stage_prototype(self):
        if self.stock_bytes is None:
            raise ValueError("Für das Flash-Modell fehlt das lokale TerraTec-Paket 6921.")
        # This marker is only a model payload. Its BCD stays in server memory.
        marker = b"openNoxon NOR simulation, independent application placeholder"
        marker += b"\xff" * (-len(marker) % 4)
        bcd = build_bcd(self.stock_bytes, marker, build=1, timestamp=datetime(2026, 12, 20))
        image = read_package(bcd, project_hashes={sha256(bcd).hexdigest(): "openNoxon im Modell"})
        return self.stage(image)

    def action(self, route, data):
        if route == "/key":
            self.radio.press(data.get("key"), data.get("held", False), data.get("released", False))
        elif route == "/network":
            self.radio.configure_network(data)
        elif route == "/brightness":
            value = data.get("value")
            if type(value) is not int or not self.radio.set_brightness(value):
                raise ValueError("Helligkeit muss im erlaubten Bereich liegen.")
            self.radio.run()
        elif route == "/condition":
            self.radio.set_link(data.get("link"), data.get("up"))
        elif route == "/restart":
            self.radio.startup(self.radio.saved)
        elif route == "/stage-model":
            return self.stage_prototype()
        elif route == "/apply":
            ticket, interrupted = data.get("ticket"), data.get("interrupted", False)
            if (self.ticket is None or not isinstance(ticket, str) or not ticket.isascii()
                    or not compare_digest(self.ticket, ticket) or type(interrupted) is not bool):
                raise ValueError("Datei zuerst prüfen und anschließend bestätigen.")
            package = self.package
            self.package, self.ticket = None, None
            self.recent_recovery = self.nor.install(package, interrupt_after=20 if interrupted else None)
            self.radio.factory()  # Model the settings reset associated with the tested packages.
            return asdict(self.recent_recovery)
        else:
            raise LookupError(route)
        return self.snapshot()


def handler(lab, *, legacy=False):
    token = token_urlsafe(32)
    home, home_policy = product_page("" if legacy else token, lab.embedded_page if legacy else None)
    if not legacy:
        device, device_policy = product_page(token, source=DEVICE_UI)
        # Keep the older console's recovery link pointing at the flash model.
        device = device.replace(b'href="/1003/firmware_update_prepare.asp',
                                b'href="/geraet/1003/firmware_update_prepare.asp')
        device_policy += "; img-src 'self' data:"

    class Handler(BaseHTTPRequestHandler):
        def setup(self):
            super().setup()
            self.connection.settimeout(8)

        def log_message(self, _format, *_args):
            pass  # Access logs must not receive network credentials.

        def host_allowed(self):
            return self.headers.get("Host") in {
                f"127.0.0.1:{self.server.server_port}",
                f"localhost:{self.server.server_port}",
            }

        def respond(self, status, data, mime="application/json; charset=utf-8", policy=CSP):
            if isinstance(data, dict):
                if "lcd" in data and self.headers.get("X-OpenNoxon-LCD") == "1":
                    data = {**data, "lcd_frame": lab.radio.lcd_frame()}
                data = dumps(data, ensure_ascii=False).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", mime)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.send_header("Referrer-Policy", "no-referrer")
            self.send_header("Content-Security-Policy", policy)
            try:
                self.end_headers()
                self.wfile.write(data)
            except (BrokenPipeError, ConnectionResetError):
                # The browser may leave the page before reading this response.
                return

        def redirect(self, destination):
            self.send_response(303)
            self.send_header("Location", destination)
            self.send_header("Content-Length", "0")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()

        def do_GET(self):
            if not self.host_allowed():
                self.respond(403, {"error": "Nur lokaler Zugriff ist vorgesehen."})
                return
            path = urlsplit(self.path).path
            if not legacy and path in ("/geraet", "/geraet/"):
                if lab.recent_recovery.bootable:
                    self.respond(200, device, "text/html; charset=utf-8", device_policy)
                else:
                    self.redirect("/1000/bl_firmware_update.asp")
                return
            if not legacy and path == "/geraet/1003/firmware_update_prepare.asp":
                if lab.recent_recovery.bootable:
                    guide, policy = product_page("", embedded=lab.radio.recovery_page())
                    self.respond(200, guide, "text/html; charset=utf-8", policy)
                else:
                    self.redirect("/1000/bl_firmware_update.asp")
                return
            if path in ("/", "/index.asp"):
                if lab.recent_recovery.bootable:
                    self.respond(200, home, "text/html; charset=utf-8", home_policy)
                else:
                    self.redirect("/1000/bl_firmware_update.asp")
                return
            if path in ("/wiederherstellung", "/1003/firmware_update_prepare.asp",
                        "/1000/bl_firmware_update.asp"):
                self.redirect("/werkstatt#wiederherstellung")
                return
            if path == "/1003/wireless_network_config.asp":
                self.redirect("/werkstatt#netzwerk")
                return
            if path in ("/api/state", "/geraet/api/state"):
                if legacy:
                    self.respond(404, {"error": "Nur die originalen Netzeinstellungen sind verfügbar."})
                elif not lab.recent_recovery.bootable:
                    self.respond(503, {"error": "Bootloader-Recovery aktiv."})
                else:
                    self.respond(200, lab.radio.public_web_state(device=path == "/geraet/api/state"))
                return
            if path in ("/api/debug", "/geraet/api/debug"):
                if legacy:
                    self.respond(404, {"error": "Nur die originalen Netzeinstellungen sind verfügbar."})
                elif not lab.recent_recovery.bootable:
                    self.respond(503, {"error": "Bootloader-Recovery aktiv."})
                else:
                    self.respond(200, {"available": False})
                return
            if path == "/1003/status_information.asp":
                status = "connected" if lab.radio.snapshot()["connected_ip"] else "disconnected"
                row = f"<tr><td>Verbindungsstatus</td><td>{status}</td></tr>"
                page = "<!doctype html><meta charset=utf-8><title>Gerätestatus</title><table>" + row + "</table>"
                self.respond(200, page.encode(), "text/html; charset=utf-8")
                return
            if path == "/1003/wireless_network_config_current.asp":
                status = "Got IP address from a DHCP server" if lab.radio.config()["dhcp"] else "disabled"
                row = f"<tr><td>DHCP Status:</td><td>{status}</td></tr>"
                page = "<!doctype html><meta charset=utf-8><title>Netzwerkprofil</title><table>" + row + "</table>"
                self.respond(200, page.encode(), "text/html; charset=utf-8")
                return
            if path == "/state":
                self.respond(200, lab.snapshot())
                return
            files = {
                "/werkstatt": ("index.html", "text/html; charset=utf-8"),
                "/style.css": ("style.css", "text/css; charset=utf-8"),
                "/interface.js": ("interface.js", "text/javascript; charset=utf-8"),
            }
            if path in files:
                name, mime = files[path]
                data = (SIM / name).read_bytes()
                if path == "/werkstatt":
                    data = data.replace(b"{{LOCAL_TOKEN}}", token.encode())
                    data = data.replace(b"{{LCD_LOGO}}", lab.radio.lcd_frame(logo=True).encode())
                self.respond(200, data, mime)
            else:
                self.respond(404, {"error": "Seite nicht gefunden."})

        def do_POST(self):
            supplied = self.headers.get("X-OpenNoxon-Simulator", "")
            origin = self.headers.get("Origin")
            if (not self.host_allowed() or not supplied.isascii() or not compare_digest(supplied, token)
                    or (origin is not None and origin != "http://" + self.headers["Host"])):
                self.respond(403, {"error": "Die Browserseite im Simulator öffnen."})
                return
            limit = MAX_UPLOAD_SIZE if self.path == "/inspect" else SMALL_REQUEST
            if self.path == "/geraet/api/control":
                limit = 8192  # NX_WEB_IMPORT_LIMIT
            expected_type = "application/octet-stream" if self.path == "/inspect" else "application/json"
            if self.headers.get_content_type() != expected_type or "Transfer-Encoding" in self.headers:
                self.respond(415, {"error": "Unzulässiges Anfrageformat."})
                return
            try:
                length = int(self.headers.get("Content-Length", "-1"))
                if not 0 <= length <= limit:
                    self.respond(413, {"error": "Die Anfrage ist zu groß oder hat keine Längenangabe."})
                    return
                body = self.rfile.read(length)
                if len(body) != length:
                    raise ValueError("Anfrage ist unvollständig.")
                if self.path == "/inspect":
                    result = lab.inspect(body)
                elif self.path in ("/api/network", "/geraet/api/network", "/geraet/api/control"):
                    if legacy:
                        self.respond(404, {"error": "Nur die originalen Netzeinstellungen sind verfügbar."})
                        return
                    if not lab.recent_recovery.bootable:
                        self.respond(503, {"error": "Bootloader-Recovery aktiv."})
                        return
                    if self.path == "/geraet/api/control":
                        result = lab.radio.device_web_control(body)
                    elif self.path == "/geraet/api/network":
                        result = lab.radio.device_web_configure(body)
                    else:
                        result = lab.radio.public_web_configure(body)
                else:
                    data = loads(body.decode("utf-8"))
                    if not isinstance(data, dict):
                        raise ValueError("Ein Objekt mit Einstellungen wird erwartet.")
                    result = lab.action(self.path, data)
                self.respond(200, result)
            except (JSONDecodeError, UnicodeError):
                self.respond(400, {"error": "Ungültige JSON-Daten."})
            except ValueError as exc:
                self.respond(400, {"error": str(exc)})
            except LookupError:
                self.respond(404, {"error": "Aktion nicht gefunden."})
            except TimeoutError:
                self.respond(408, {"error": "Zeitlimit für die Anfrage erreicht."})

    return Handler


class MqttLoopbackServer(HTTPServer):
    def service_actions(self):
        self.radio.run()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--legacy", action="store_true",
                        help="Das eingebettete Webinterface mit originalem HTTP-Dienst modellieren")
    parser.add_argument("--candidate", type=Path, help="eine aus H01 gebaute H02 für den Simulator prüfen")
    parser.add_argument("--h03-candidate", type=Path, help="eine aus H02 gebaute H03 für den Simulator prüfen")
    parser.add_argument("--mqtt-loopback", action="store_true",
                        help="MQTT mit einem Broker auf 127.0.0.1 testen (paho-mqtt 2.x)")
    args = parser.parse_args()
    candidate = args.candidate.read_bytes() if args.candidate else None
    h03_candidate = args.h03_candidate.read_bytes() if args.h03_candidate else None
    radio = Radio(mqtt_loopback=args.mqtt_loopback)
    lab = Lab(radio=radio, candidate=candidate, h03_candidate=h03_candidate)
    server_class = MqttLoopbackServer if args.mqtt_loopback else HTTPServer
    with server_class(("127.0.0.1", args.port), handler(lab, legacy=args.legacy)) as server:
        server.radio = radio
        print(f"openNoxon-Simulator auf http://127.0.0.1:{server.server_port}", file=stderr, flush=True)
        try:
            server.serve_forever(poll_interval=0.05 if args.mqtt_loopback else 0.5)
        except KeyboardInterrupt:
            pass
        finally:
            radio.mqtt.close()


if __name__ == "__main__":
    main()
