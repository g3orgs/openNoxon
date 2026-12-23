"""Simulated hardware services for the same C user interface built for ARM."""
from ctypes import (
    CDLL, CFUNCTYPE, POINTER, Structure, addressof, byref, c_bool, c_char, c_char_p, c_int, c_size_t,
    c_uint, c_uint8, c_uint16, c_uint32, c_void_p, create_string_buffer, memmove, string_at,
)
from dataclasses import dataclass
from ipaddress import IPv4Address
from pathlib import Path
from secrets import randbits
from struct import pack
from time import monotonic

from .stream import Streams
from .mqtt import Mqtt

BUILD = Path(__file__).resolve().parents[1] / "build"
KEYS = dict(zip(
    ("up", "down", "left", "right", "ok", "back", "home", "play", "stop",
     "louder", "quieter", "previous", "next", "preset-1", "preset-2", "preset-3",
     "preset-4", "preset-5", "mute", "preset-save", *"0123456789",
     "stations", "settings", "favorites", "favorite-toggle", "favorite-remove", "info", "playback", "power"),
    range(1, 39), strict=True,
))
NETWORK = ("Getrennt", "Verbindet", "Verbunden", "Netzwerkfehler")
PLAYER = ("Gestoppt", "Verbindet", "Wiedergabe", "Wiedergabefehler")
BUFFER_LEVEL_MAX = 4
SNAPSHOT = 4096
SECTOR_SIZE = 65536
PRESET_KEYS = frozenset([f"preset-{slot}" for slot in range(1, 6)] + list("123456789"))


def _bind(lib, name, result, *args):
    func = getattr(lib, name)
    func.argtypes = args
    func.restype = result
    return func


class WlanNetwork(Structure):
    _fields_ = [("ssid", c_char * 33), ("secured", c_int)]


# Fixed radio environment for the simulator. No host Wi-Fi access.
WLAN_NETWORKS = (WlanNetwork * 2)((b"Testnetz", 1), (b"Gastnetz", 0))


class Lease(Structure):
    _fields_ = [(name, 4 * c_uint8) for name in
                ("address", "mask", "router", "dns", "server")] + [("seconds", c_uint32)]


class Endpoint(Structure):
    _fields_ = [("mac", c_uint8 * 6), ("ip", c_uint8 * 4), ("port", c_uint16)]

    def __init__(self, mac, ip, port):
        super().__init__((c_uint8 * 6)(*mac), (c_uint8 * 4)(*ip), port)


class UdpPacket(Structure):
    _fields_ = [("source", Endpoint), ("dest", Endpoint), ("identification", c_uint16),
                ("ttl", c_uint8), ("checksummed", c_uint8),
                ("payload", c_void_p), ("size", c_size_t)]


class DhcpPeer:
    """One deterministic offer and acknowledgement, transported as packet bytes."""

    mac = bytes.fromhex("020000000001")

    def __init__(self):
        dhcp = CDLL(str(BUILD / "dhcp.so"))
        self.initial = _bind(dhcp, "dhcp_initial", c_size_t, c_void_p, c_size_t,
                             c_uint32, c_char_p, POINTER(Lease))
        self.reply = _bind(dhcp, "dhcp_reply", c_int, c_char_p, c_size_t, c_uint32,
                           c_char_p, c_char_p, POINTER(Lease))
        self.udp_build = _bind(dhcp, "nx_udp_build", c_size_t, c_void_p, c_size_t, POINTER(UdpPacket))
        self.udp_parse = _bind(dhcp, "nx_udp_parse", c_int, c_void_p, c_size_t, POINTER(UdpPacket))

    def transport(self, body, src, dst):
        payload = create_string_buffer(body, len(body))
        tx = UdpPacket(src, dst, 1, 64, 1, addressof(payload), len(body))
        frame = create_string_buffer(1514)
        size = self.udp_build(frame, len(frame), byref(tx))
        rx = UdpPacket()
        if not size or not self.udp_parse(frame, size, byref(rx)):
            raise RuntimeError("DHCP-Frame konnte nicht übertragen werden.")
        expected = (bytes(src.mac), bytes(dst.mac), bytes(src.ip), bytes(dst.ip), src.port, dst.port)
        seen = (bytes(rx.source.mac), bytes(rx.dest.mac), bytes(rx.source.ip),
                bytes(rx.dest.ip), rx.source.port, rx.dest.port)
        if not rx.checksummed or seen != expected:
            raise RuntimeError("DHCP-Frame hat einen ungeeigneten Empfänger.")
        received = string_at(rx.payload, rx.size)
        if received != body:
            raise RuntimeError("DHCP-Frame weicht beim Empfänger ab.")
        return received

    @staticmethod
    def response(xid, mac, address, router, kind):
        header = bytearray(240)
        header[:4] = b"\x02\x01\x06\x00"
        header[4:8] = pack("!I", xid)
        header[16:20] = address
        header[28:34] = mac
        header[236:240] = b"\x63\x82\x53\x63"

        def option(number, data):
            return bytes((number, len(data))) + data

        return bytes(header) + b"".join((
            option(53, bytes((kind,))), option(54, router),
            option(1, b"\xff\xff\xff\x00"), option(3, router),
            option(6, router), option(51, pack("!I", 3600)), b"\xff",
        ))

    def lease(self, access_point):
        xid = randbits(32)
        address = IPv4Address("192.0.2.43" if access_point else "192.0.2.42").packed
        router = IPv4Address("192.0.2.1").packed
        client = Endpoint(self.mac, bytes(4), 68)
        broadcast_server = Endpoint(b"\xff" * 6, b"\xff" * 4, 67)
        server = Endpoint(bytes.fromhex("020000000002"), router, 67)
        broadcast_client = Endpoint(b"\xff" * 6, b"\xff" * 4, 68)
        output = create_string_buffer(300)
        if self.initial(output, len(output), xid, self.mac, None) != len(output):
            raise RuntimeError("DHCP DISCOVER konnte nicht erzeugt werden.")
        self.transport(output.raw, client, broadcast_server)
        offer = Lease()
        packet = self.response(xid, self.mac, address, router, 2)
        packet = self.transport(packet, server, broadcast_client)
        if self.reply(packet, len(packet), xid, self.mac, None, byref(offer)) != 2:
            raise RuntimeError("DHCP-Angebot wurde verworfen.")
        if self.initial(output, len(output), xid, self.mac, byref(offer)) != len(output):
            raise RuntimeError("DHCP REQUEST konnte nicht erzeugt werden.")
        self.transport(output.raw, client, broadcast_server)
        ack = Lease()
        packet = self.response(xid, self.mac, address, router, 5)
        packet = self.transport(packet, server, broadcast_client)
        if self.reply(packet, len(packet), xid, self.mac, bytes(offer.server), byref(ack)) != 5:
            raise RuntimeError("DHCP-Bestätigung wurde verworfen.")
        return str(IPv4Address(bytes(ack.address)))


class Journal:
    """Two model slots. In the hardware implementation slots need separate erase units."""

    def __init__(self):
        library = CDLL(str(BUILD / "journal.so"))
        self.prepare = _bind(library, "nx_journal_prepare", None, c_void_p, c_uint32, c_char_p)
        self.select = _bind(library, "nx_journal_select", c_int, c_char_p, c_char_p,
                            POINTER(c_uint32), c_void_p)
        self.slots = [b"\xff" * 256, b"\xff" * 256]

    def scan(self):
        generation = c_uint32()
        payload = create_string_buffer(192)
        selected = self.select(*self.slots, byref(generation), payload)
        return selected, generation.value, payload.raw

    def write(self, payload, interrupted=None):
        if len(payload) != 192:
            raise ValueError("Größe des Datensatzes stimmt nicht.")
        active, generation, _ = self.scan()
        record = create_string_buffer(256)
        self.prepare(record, (generation + 1) & 0xFFFFFFFF, payload)
        written = 256 if interrupted is None else interrupted
        if not 0 <= written <= 256:
            raise ValueError("Ungültige Unterbrechungsposition.")
        self.slots[0 if active < 0 else 1 - active] = record.raw[:written].ljust(256, b"\xff")


class StoreIO(Structure):
    Transfer = CFUNCTYPE(c_bool, c_void_p, c_uint, c_size_t, c_void_p, c_size_t)
    Erase = CFUNCTYPE(c_bool, c_void_p, c_uint)
    _fields_ = [("context", c_void_p), ("read", Transfer), ("program", Transfer), ("erase", Erase)]


class SettingsStore:
    """Run the device's append journal against memory-backed NOR sectors."""

    def __init__(self):
        self.banks = [bytearray(b"\xff" * SECTOR_SIZE) for _ in range(2)]
        library = CDLL(str(BUILD / "journal.so"))
        self.load_record = _bind(library, "nx_store_load", c_int, POINTER(StoreIO), c_void_p,
                                 c_size_t, POINTER(c_size_t))
        self.save_record = _bind(library, "nx_store_save", c_int, POINTER(StoreIO), c_void_p, c_size_t)
        self.io = StoreIO(None, StoreIO.Transfer(self.read), StoreIO.Transfer(self.program),
                          StoreIO.Erase(self.erase))

    def read(self, _context, bank, offset, output, size):
        if bank >= len(self.banks) or offset + size > SECTOR_SIZE:
            return False
        memmove(output, bytes(self.banks[bank][offset:offset + size]), size)
        return True

    def program(self, _context, bank, offset, data, size):
        if bank >= len(self.banks) or size % 2 or offset % 2 or offset + size > SECTOR_SIZE:
            return False
        payload = string_at(data, size)
        previous = self.banks[bank][offset:offset + size]
        if any((before & after) != after for before, after in zip(previous, payload)):
            return False
        self.banks[bank][offset:offset + size] = payload
        return True

    def erase(self, _context, bank):
        if bank >= len(self.banks):
            return False
        self.banks[bank][:] = b"\xff" * SECTOR_SIZE
        return True

    def read_latest(self):
        record = create_string_buffer(SNAPSHOT)
        size = c_size_t()
        result = self.load_record(byref(self.io), record, len(record), byref(size))
        return record.raw[:size.value] if result == 0 else None

    def write(self, record):
        if self.save_record(byref(self.io), record, len(record)) != 0:
            raise RuntimeError("Die simulierten NOR-Einstellungen konnten nicht gespeichert werden.")


@dataclass
class Pending:
    deadline: float
    request: int
    url: str = ""


class Radio:
    """One event loop for radio controls, device settings and simulated drivers."""

    def __init__(self, clock=monotonic, *, experimental_live_scan=False, mqtt_loopback=False):
        self.core = CDLL(str(BUILD / "noxon_ui.so"))
        self.clock = clock
        self.experimental_live_scan = experimental_live_scan
        self.dhcp_peer = DhcpPeer()
        self.streams = Streams()
        self.init = _bind(self.core, "nx_init", None)
        self.enable_wlan_assistant = _bind(self.core, "nx_enable_wlan_assistant", None, c_int)
        self.input_time = _bind(self.core, "nx_input_time", c_int, c_uint)
        self.key = _bind(self.core, "nx_key", None, c_int)
        self.long_key = _bind(self.core, "nx_key_long", None, c_int)
        self.key_up = _bind(self.core, "nx_key_up", None, c_int)
        self.line = _bind(self.core, "nx_line", c_char_p, c_int)
        self.draw_lcd = _bind(self.core, "nx_lcd_draw_ui_time", None, c_void_p, c_void_p, c_char_p)
        self.clock_time = _bind(self.core, "nx_clock_time", c_char_p)
        self.draw_logo = _bind(self.core, "nx_lcd_draw_logo", None, c_void_p)
        self.apply_network = _bind(self.core, "nx_apply_network", c_int, c_int, c_int,
                                   c_char_p, c_char_p, c_char_p, c_char_p, c_char_p, c_char_p)
        self.set_brightness = _bind(self.core, "nx_set_brightness", c_int, c_int)
        self.net_result = _bind(self.core, "nx_network_result_for", None,
                                c_uint, c_int, c_char_p)
        self.restore_previous_wlan = _bind(self.core, "nx_wlan_restore_previous", c_int)
        self.scan_result = _bind(self.core, "nx_wlan_scan_result", None,
                                 c_uint, c_int, POINTER(WlanNetwork), c_uint)
        self.scan_busy = _bind(self.core, "nx_wlan_scan_busy", None, c_uint, c_int)
        self.play_result = _bind(self.core, "nx_player_result_for", None, c_uint, c_int)
        self.alarm_tone_active = _bind(self.core, "nx_alarm_tone_active", c_int)
        self.stream_buffer_update = _bind(self.core, "nx_stream_buffer_update", c_int, c_uint)
        _bind(self.core, "nx_network_result", None, c_int, c_char_p)
        _bind(self.core, "nx_player_result", None, c_int)
        self.export = _bind(self.core, "nx_config_snapshot", c_int, c_void_p, c_uint)
        self.restore = _bind(self.core, "nx_config_restore", c_int, c_void_p, c_uint)
        self.api_state = _bind(self.core, "nx_web_state", c_size_t, c_void_p, c_size_t)
        self.api_configure = _bind(self.core, "nx_web_configure", c_int, c_char_p, c_size_t)
        self.device_state = _bind(self.core, "nx_web_device_state", c_size_t, c_void_p, c_size_t)
        self.recovery_page = _bind(self.core, "nx_web_recovery_page", c_char_p)
        self.device_network = _bind(self.core, "nx_web_device_network", c_int, c_char_p, c_size_t, c_int)
        self.device_control = _bind(self.core, "nx_web_control", c_int, c_char_p, c_size_t)
        self.text = _bind(self.core, "nx_config_text", c_char_p, c_int)
        for func in ("station_name", "station_url"):
            _bind(self.core, "nx_" + func, c_char_p, c_int)
        for func in ("action_url", "current_ip"):
            _bind(self.core, "nx_" + func, c_char_p)
        for func in ("page", "selected", "edit_field",
                     "poll", "action_value", "network_mode", "dhcp",
                     "network_status", "player_status", "brightness", "backlight_level", "volume", "muted",
                     "station_count"):
            _bind(self.core, "nx_" + func, c_int)
        _bind(self.core, "nx_action_id", c_uint)
        self.links = {"lan": True, "wlan": True, "stream": True}
        self.journal = SettingsStore()
        self.mqtt = Mqtt(self.core, loopback=mqtt_loopback)
        self.startup()

    def startup(self, saved=None):
        self.playing = None
        self.network = None
        self.scan = None
        self.update_requested = False
        self.http_statuses = []
        self.init()
        self.enable_wlan_assistant(1)
        if saved is not None and not self.restore(saved, len(saved)):
            raise ValueError("Gespeicherte Einstellungen sind ungültig.")
        self.mqtt.reset()
        self.run()

    @property
    def saved(self):
        return self.journal.read_latest()

    def factory(self):
        self.journal = SettingsStore()
        self.startup()

    @staticmethod
    def decode(text):
        return text.decode("utf-8", "replace") if text else ""

    def drain(self):
        for _ in range(32):
            action = self.core.nx_poll()
            if action == 0:
                return
            request = self.core.nx_action_id()
            if action == 1:  # OPEN_STREAM
                self.http_statuses = []
                self.playing = Pending(self.clock() + 0.65, request,
                                       self.decode(self.core.nx_action_url()))
            elif action == 2:  # STOP_STREAM
                self.playing = None
            elif action == 5:  # APPLY_NETWORK
                if self.core.nx_player_status() in (1, 2) and not self.alarm_tone_active():
                    self.playing = None
                    self.core.nx_player_result(3)
                self.network = Pending(self.clock() + 0.35, request)
            elif action == 6:  # SAVE
                record = create_string_buffer(SNAPSHOT)
                used = self.export(record, len(record))
                if used:
                    self.journal.write(record.raw[:used])
            elif action == 7:  # OPEN_UPDATE
                self.update_requested = True
            elif action == 8:  # SCAN_WLAN
                self.scan = None
                if self.core.nx_player_status() in (1, 2):
                    self.scan_busy(request, 1)
                elif self.core.nx_network_mode() and not self.experimental_live_scan:
                    self.scan_busy(request, 0)
                else:
                    self.scan = Pending(self.clock() + 0.5, request)
            elif action == 9:  # OPEN_TONE
                self.playing = None
                self.http_statuses = []
                self.play_result(request, 2)
        raise RuntimeError("Zu viele ausstehende Aktionen.")

    def run(self):
        self.drain()
        now = self.clock()
        self.input_time(int(now * 1000))
        link = "wlan" if self.core.nx_network_mode() else "lan"
        if self.scan and now >= self.scan.deadline:
            request = self.scan.request
            self.scan = None
            if self.links["wlan"]:
                self.scan_result(request, 1, WLAN_NETWORKS, len(WLAN_NETWORKS))
            else:
                self.scan_result(request, 1, None, 0)
        if self.network and now >= self.network.deadline:
            request = self.network.request
            self.network = None
            if self.links[link]:
                addr = (self.dhcp_peer.lease(link == "wlan") if self.core.nx_dhcp()
                        else self.decode(self.text(3)))
                self.net_result(request, 2, addr.encode("ascii"))
            elif link != "wlan" or not self.restore_previous_wlan():
                self.net_result(request, 3, b"")
        if self.playing and now >= self.playing.deadline:
            request, url = self.playing.request, self.playing.url
            self.playing = None
            available = self.core.nx_network_status() == 2 and self.links["stream"]
            received, self.http_statuses = self.streams.open(url, available)
            self.play_result(request, 2 if received else 3)
            if received:
                # The finite stream fixture arrives in one simulated delivery.
                self.stream_buffer_update(BUFFER_LEVEL_MAX)
        self.mqtt.poll(now, self.core.nx_network_status() == 2)
        self.drain()

    def press(self, key, held=False, released=False):
        if not isinstance(key, str) or key not in KEYS or type(held) is not bool or (
                type(released) is not bool or (held and released)):
            raise ValueError("Unbekannte Taste.")
        entry = self.key_up if released else self.long_key if held else self.key
        self.input_time(int(self.clock() * 1000))
        entry(KEYS[key])
        if key in PRESET_KEYS and not held and not released:
            self.key_up(KEYS[key])
        self.run()

    def set_link(self, name, up):
        if not isinstance(name, str) or name not in self.links or type(up) is not bool:
            raise ValueError("Unbekannte Testbedingung.")
        self.links[name] = up
        selected = "wlan" if self.core.nx_network_mode() else "lan"
        if not up and name == selected:
            self.network = None
            if selected != "wlan" or not self.restore_previous_wlan():
                self.core.nx_network_result(0, b"")
        if (not up and name in (selected, "stream") and self.core.nx_player_status() in (1, 2)
                and not self.alarm_tone_active()):
            self.playing = None
            self.core.nx_player_result(3)
        # Reconnect the configured interface without requesting playback.
        if up and name == selected and self.network is None:
            self.configure_network(self.config(), keeping_key=True)
        self.run()

    def config(self):
        return {
            "mode": "wlan" if self.core.nx_network_mode() else "lan",
            "dhcp": bool(self.core.nx_dhcp()),
            **{name: self.decode(self.text(field)) for name, field in (
                ("ssid", 1), ("ip", 3), ("mask", 4), ("gateway", 5), ("dns", 6),
            )},
        }

    def configure_network(self, data, keeping_key=False):
        mode, dhcp = data.get("mode"), data.get("dhcp")
        if mode not in ("lan", "wlan") or type(dhcp) is not bool:
            raise ValueError("Verbindung und Adressvergabe auswählen.")

        def field(name, limit):
            value = data.get(name, "")
            if not isinstance(value, str) or "\0" in value or len(value.encode()) > limit:
                raise ValueError("Ein Feld hat ein ungültiges Format oder ist zu lang.")
            return value.encode("utf-8")

        psk = None if keeping_key or "psk" not in data else field("psk", 64)
        ok = self.apply_network(int(mode == "wlan"), int(dhcp), field("ssid", 32), psk,
                                field("ip", 15), field("gateway", 15), field("mask", 15),
                                field("dns", 15))
        if not ok:
            raise ValueError("Netzwerkdaten prüfen. WiFi benötigt einen Namen und bei einem "
                             "geschützten Netz einen Schlüssel. Feste IPv4-Daten müssen "
                             "vollständig und gültig sein.")
        self.run()

    def lcd_frame(self, logo=False):
        frame = (c_uint8 * 1024)()
        if logo:
            self.draw_logo(frame)
        else:
            # The remote display must never call nx_local_line: only the
            # physical LCD may reveal the WLAN key's current character.
            self.input_time(int(self.clock() * 1000))
            self.draw_lcd(frame, self.line, self.clock_time())
        return bytes(frame).hex()

    def snapshot(self):
        self.run()
        return dict(
            lcd=[self.decode(self.line(i)) for i in range(8)],
            page=self.core.nx_page(), selected=self.core.nx_selected(),
            edit_field=self.core.nx_edit_field(),
            network=NETWORK[self.core.nx_network_status()],
            connected_ip=self.decode(self.core.nx_current_ip()),
            player=PLAYER[self.core.nx_player_status()],
            volume=self.core.nx_volume(), muted=bool(self.core.nx_muted()),
            brightness=self.core.nx_brightness(),
            backlight=self.core.nx_backlight_level(),
            update_requested=self.update_requested,
            http_statuses=list(self.http_statuses),
            config=self.config(), links=dict(self.links),
            stations=[self.decode(self.core.nx_station_name(i))
                      for i in range(self.core.nx_station_count())],
        )

    def public_web_state(self, *, device=False):
        self.run()
        buffer = create_string_buffer(12288)
        encode = self.device_state if device else self.api_state
        size = encode(buffer, len(buffer))
        if not size:
            raise RuntimeError("Die Geräteansicht konnte nicht erzeugt werden.")
        return buffer.raw[:size]

    def device_web_configure(self, body):
        # The simulated HTTP connection survives a change of the modeled IP.
        if self.device_network(body, len(body), 1) != 1:
            raise ValueError("Netzwerkdaten wurden abgelehnt.")
        self.run()
        return {"ok": True}

    def device_web_control(self, body):
        self.input_time(int(self.clock() * 1000))
        if self.device_control(body, len(body)) != 1:
            raise ValueError("Aktion oder Wert ungültig.")
        self.run()
        return {"ok": True}

    def public_web_configure(self, body):
        result = self.api_configure(body, len(body))
        if result == 0:
            raise ValueError("Anfrageformat ungültig. Netzwerkdaten in druckbaren ASCII-Zeichen eingeben.")
        if result == -1:
            raise ValueError("Einstellungen prüfen. Bei fester IP sind Adresse und Netzmaske erforderlich.")
        return self.public_web_state()
