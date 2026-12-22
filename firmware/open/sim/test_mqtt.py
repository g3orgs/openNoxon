"""Use a password-protected local Mosquitto with the simulator's C controls."""

import json
import os
from pathlib import Path
from secrets import token_urlsafe
import socket
import subprocess
from tempfile import TemporaryDirectory
from time import monotonic, sleep
from unittest import TestCase

from paho.mqtt import client as paho

from .radio import Radio


class Broker:
    def __init__(self, address="127.0.0.1", port=0):
        self.address = address
        self.username = "noxon-test"
        self.password = token_urlsafe(18)
        if not port:
            with socket.socket() as sock:
                sock.bind((address, 0))
                port = sock.getsockname()[1]
        self.port = port
        self.temp = TemporaryDirectory(prefix="opennoxon-broker-")
        self.path = Path(self.temp.name)
        self.proc = None

    def start(self):
        password_file = self.path / "passwords"
        password_file.write_text(f"{self.username}:{self.password}\n")
        password_file.chmod(0o600)
        subprocess.run([os.environ.get("MOSQUITTO_PASSWD", "mosquitto_passwd"), "-U", str(password_file)],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        config = self.path / "broker.conf"
        config.write_text(f"listener {self.port} {self.address}\nallow_anonymous false\n"
                          f"password_file {password_file}\npersistence false\n")
        self.proc = subprocess.Popen([os.environ.get("MOSQUITTO", "mosquitto"), "-c", str(config)],
                                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def stop(self):
        if self.proc:
            if self.proc.poll() is None:
                self.proc.terminate()
                try:
                    self.proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    self.proc.kill()
                    self.proc.wait(timeout=3)
            self.proc = None

    def close(self):
        self.stop()
        self.temp.cleanup()


class MqttTests(TestCase):
    def setUp(self):
        self.broker = Broker()
        self.addCleanup(self.broker.close)
        self.broker.start()
        self.radio = Radio(mqtt_loopback=True)
        self.addCleanup(self.radio.mqtt.close)
        self.base = self.radio.mqtt.base
        self.messages = []
        self.peer = paho.Client(paho.CallbackAPIVersion.VERSION2, "opennoxon-test-controller",
                                protocol=paho.MQTTv311, reconnect_on_failure=False)
        self.addCleanup(self.peer.disconnect)
        self.peer.username_pw_set(self.broker.username, self.broker.password)
        self.peer.on_connect = lambda client, *_: client.subscribe(self.base + "/#", qos=1)
        self.peer.on_message = lambda _client, _data, message: self.messages.append(
            (message.topic.rsplit("/", 1)[-1], message.payload))
        deadline = monotonic() + 3
        while True:
            try:
                self.peer.connect(self.broker.address, self.broker.port)
                break
            except ConnectionRefusedError:
                if self.broker.proc.poll() is not None or monotonic() >= deadline:
                    raise
                sleep(0.03)
        self.wait(self.peer.is_connected)

    def control(self, action, **fields):
        return self.radio.device_web_control(json.dumps(dict(action=action, **fields)).encode())

    def web_state(self):
        return json.loads(self.radio.public_web_state(device=True))

    def wait(self, condition, seconds=5):
        deadline = monotonic() + seconds
        while monotonic() < deadline:
            self.peer.loop(timeout=0)
            self.radio.run()
            result = condition()
            if result:
                return result
            sleep(0.01)
        self.fail("Zeitlimit für MQTT-Test erreicht")

    def publish(self, message, retain=False):
        publish = self.peer.publish(self.base + "/set", json.dumps(message), qos=1, retain=retain)
        self.wait(publish.is_published)

    def result(self, ident, status):
        return any(topic == "result" and json.loads(payload) == {"id": ident, "status": status}
                   for topic, payload in self.messages)

    def states(self):
        return [json.loads(payload) for topic, payload in self.messages if topic == "state"]

    def profile(self, password, enabled=True):
        self.control("mqtt", enabled=enabled, host=self.broker.address, port=self.broker.port,
                     username=self.broker.username, password=password)

    def test_alarm_and_retained_messages(self):
        command = dict(id="alarm-1", action="play", preset=1, volume=40, brightness=20, muted=False)
        self.control("preset_save", slot=1, station=5)
        self.radio.core.nx_use_fine_brightness()
        before = self.web_state()
        self.publish(dict(command, id="old-alarm"), retain=True)
        self.profile(self.broker.password)
        self.wait(lambda: ("availability", b"online") in self.messages)
        self.wait(lambda: self.states() and self.states()[-1]["player"] == "stopped")
        self.assertNotIn(self.broker.password, str(self.web_state()))
        self.assertEqual(self.web_state()["brightness"], before["brightness"])
        self.assertIsNone(self.radio.playing)
        self.publish(dict(command, id="invalid", volume=101))
        self.wait(lambda: self.result("invalid", "invalid_command"))
        self.assertEqual(self.web_state()["brightness"], before["brightness"])
        self.publish(dict(command, id="empty", preset=2))
        self.wait(lambda: self.result("empty", "empty_preset"))
        saved = self.radio.saved
        self.publish(command)
        self.wait(lambda: self.result("alarm-1", "accepted"))
        opening = self.web_state()
        self.assertEqual((opening["brightness"], opening["player"]["volume"]), (20, -42))
        self.assertEqual(opening["player"]["station"], 5)
        self.wait(lambda: self.result("alarm-1", "playing"))
        expected = dict(player="playing", station="Sunshine Live", volume=40, brightness=20, muted=False)
        self.wait(lambda: expected in self.states())
        self.assertEqual(self.radio.http_statuses, [302, 200])
        request = self.radio.core.nx_player_request()
        self.messages.clear()
        self.publish(command)
        self.wait(lambda: self.result("alarm-1", "playing"))
        self.assertEqual(self.radio.core.nx_player_request(), request)
        self.radio.press("mute")
        self.wait(lambda: dict(expected, muted=True) in self.states())
        self.publish(dict(id="night", action="stop", brightness=0))
        self.wait(lambda: self.result("night", "applied"))
        self.wait(lambda: self.states() and self.states()[-1]["brightness"] == 0)
        self.assertEqual(self.web_state()["player"]["status"], "Gestoppt")
        self.assertEqual(self.radio.saved, saved)
        self.radio.startup(saved)
        self.messages.clear()
        self.wait(lambda: ("availability", b"online") in self.messages)
        self.wait(lambda: self.states() and self.states()[-1]["player"] == "stopped")
        self.assertEqual(self.web_state()["brightness"], before["brightness"])
        self.assertIsNone(self.radio.playing)

    def test_auth_failure_and_stream_error(self):
        self.control("preset_save", slot=1, station=5)
        self.profile("invalid-password")
        self.wait(lambda: self.web_state()["mqtt"]["status"] == "auth_failed")
        self.assertNotIn(("availability", b"online"), self.messages)
        self.profile(self.broker.password)
        self.wait(lambda: ("availability", b"online") in self.messages)
        self.radio.set_link("stream", False)
        self.publish(dict(id="error", action="play", preset=1))
        self.wait(lambda: self.result("error", "accepted"))
        self.wait(lambda: self.result("error", "stream_error"))
        self.assertFalse(self.result("error", "playing"))

    def test_home_assistant_discovery_and_command_topic(self):
        routes = []
        custom = "haus/wohnzimmer/radio"
        self.peer.on_message = lambda _client, _data, message: routes.append((message.topic, message.payload))
        self.peer.subscribe([("homeassistant/+/+/config", 1), (custom + "/#", 1)])
        self.control("preset_save", slot=9, station=5)
        settings = dict(enabled=True, host=self.broker.address, port=self.broker.port,
                        username=self.broker.username, base_topic=custom, discovery=True)
        self.control("mqtt", **settings, password=self.broker.password)
        self.wait(lambda: (custom + "/availability", b"online") in routes)
        self.wait(lambda: len({name for name, value in routes if name.startswith("homeassistant/") and value}) == 14)
        configs = {name: json.loads(value) for name, value in routes if name.startswith("homeassistant/") and value}
        self.assertTrue(all(config["~"] == custom and config["avty_t"] == "~/availability"
                            for config in configs.values()))
        self.assertEqual(len({config["uniq_id"] for config in configs.values()}), 14)
        self.assertEqual(len({config["dev"]["ids"][0] for config in configs.values()}), 1)
        preset = next(config for name, config in configs.items() if name.endswith("_preset9/config"))
        message = self.peer.publish(custom + "/set", preset["payload_press"], qos=1)
        self.wait(message.is_published)
        self.wait(lambda: any(name == custom + "/state" and json.loads(value)["player"] == "playing"
                             for name, value in routes))
        self.assertEqual(self.web_state()["player"]["station"], 5)
        saved = self.radio.saved
        self.radio.startup(saved)
        self.wait(lambda: self.web_state()["mqtt"]["status"] == "connected")
        self.assertEqual(self.web_state()["mqtt"]["topic"], custom)
        self.assertTrue(self.web_state()["mqtt"]["discovery"])
        self.control("mqtt", **{**settings, "discovery": False})
        self.wait(lambda: len({name for name, value in routes if name.startswith("homeassistant/") and not value}) == 14)
        self.assertNotIn(self.broker.password.encode(), b"".join(value for _, value in routes))
