"""Loopback MQTT transport for the simulator. The radio logic stays in C."""

from collections import deque
from ctypes import POINTER, Structure, c_char, c_char_p, c_int, c_size_t, c_uint, create_string_buffer


class BrokerProfile(Structure):
    _fields_ = [
        ("host", c_char * 64), ("username", c_char * 33), ("password", c_char * 65),
        ("port", c_uint), ("enabled", c_int), ("base_topic", c_char * 63), ("discovery", c_int),
    ]


class Mqtt:
    OFF, WAITING, CONNECTING, CONNECTED, UNREACHABLE, AUTH_FAILED = range(6)
    DEVICE_ID = b"020000000001"

    def __init__(self, core, *, loopback=False):
        self.core = core
        self.loopback = loopback
        self.paho = None
        if loopback:
            try:
                from paho.mqtt import client
            except ImportError as exc:
                raise RuntimeError("--mqtt-loopback benötigt paho-mqtt 2.x.") from exc
            self.paho = client
        self.base = "opennoxon/" + self.DEVICE_ID.decode("ascii")
        for name, result, args in (
            ("nx_web_set_mqtt_available", None, (c_char_p,)),
            ("nx_web_set_mqtt_state", None, (c_int,)),
            ("nx_mqtt_config", POINTER(BrokerProfile), ()),
            ("nx_mqtt_revision", c_uint, ()),
            ("nx_mqtt_app_reset", None, ()),
            ("nx_mqtt_app_receive", c_int, (c_char_p, c_size_t)),
            ("nx_mqtt_app_tick", None, ()),
            ("nx_mqtt_app_result", c_size_t, (c_char_p, c_size_t)),
            ("nx_mqtt_app_result_sent", None, ()),
            ("nx_mqtt_app_state", c_size_t, (c_char_p, c_size_t)),
            ("nx_mqtt_discovery", c_size_t, (c_uint, c_char_p, c_char_p, c_char_p, c_char_p)),
        ):
            function = getattr(core, name)
            function.argtypes = args
            function.restype = result
        self.client = None
        self.commands = deque(maxlen=4)
        self.buffer = create_string_buffer(257)

    def close(self):
        if self.client:
            if self.client.is_connected():
                self.client.publish(self.base + "/availability", "offline", qos=1, retain=True)
            self.client.disconnect()
            self.client.loop_write()
            self.client = None
        self.commands.clear()

    def reset(self, *, discovery_clear=False):
        self.close()
        config = self.core.nx_mqtt_config().contents
        self.broker_address = (config.host, config.port)
        self.discovery = bool(config.discovery)
        self.discovery_clear = discovery_clear
        self.discovery_next = None
        self.base = config.base_topic.decode("ascii") or ("opennoxon/" + self.DEVICE_ID.decode("ascii"))
        self.revision = self.core.nx_mqtt_revision()
        self.core.nx_mqtt_app_reset()
        self.core.nx_web_set_mqtt_available(self.DEVICE_ID)
        self.status(self.OFF)
        self.retry_at = self.state_at = 0
        self.delay = 1
        self.last_state = b""

    def status(self, value):
        self.current = value
        self.core.nx_web_set_mqtt_state(value)

    def joined(self, client, _data, _flags, reason, _props):
        if reason.is_failure:
            self.status(self.AUTH_FAILED if reason.value in (134, 135) else self.UNREACHABLE)
        else:
            client.subscribe(self.base + "/set", qos=1)

    def subscribed(self, client, _data, _mid, reasons, _props):
        if not reasons or reasons[0].is_failure:
            self.status(self.AUTH_FAILED)
            return
        self.status(self.CONNECTED)
        self.delay = 1
        self.state_at = 0
        self.last_state = b""
        self.discovery_next = 0 if self.discovery or self.discovery_clear else None
        client.publish(self.base + "/availability", "online", qos=1, retain=True)

    def received(self, _client, _data, message):
        if message.topic == self.base + "/set" and not message.retain and 0 < len(message.payload) <= 256:
            self.commands.append(message.payload)

    def connect(self, config, now):
        paho = self.paho
        self.client = paho.Client(paho.CallbackAPIVersion.VERSION2, "simnoxon-" + self.DEVICE_ID.decode(),
                                  clean_session=True, protocol=paho.MQTTv311, reconnect_on_failure=False)
        self.client.connect_timeout = 0.3
        self.client.max_inflight_messages_set(4)
        self.client.max_queued_messages_set(8)
        self.client.on_connect = self.joined
        self.client.on_subscribe = self.subscribed
        self.client.on_message = self.received
        self.client.will_set(self.base + "/availability", "offline", qos=1, retain=True)
        if config.username:
            self.client.username_pw_set(config.username.decode(), config.password or None)
        self.status(self.CONNECTING)
        self.deadline = now + 5
        try:
            self.client.connect("127.0.0.1", config.port, keepalive=30)
        except OSError:
            self.status(self.UNREACHABLE)

    def poll(self, now, network_up):
        config = self.core.nx_mqtt_config().contents
        revision = self.core.nx_mqtt_revision()
        if revision != self.revision:
            erase = (config.enabled and not config.discovery and
                     (self.discovery or self.discovery_clear) and
                     self.broker_address == (config.host, config.port))
            self.reset(discovery_clear=erase)
        if not config.enabled:
            return
        # A browser request in the simulator can never contact a remote broker.
        if not (self.loopback and network_up):
            self.close()
            self.status(self.WAITING)
            return
        if config.host not in (b"127.0.0.1", b"localhost"):
            self.status(self.UNREACHABLE)
            return
        if not self.client and now >= self.retry_at:
            self.connect(config, now)
        if not self.client:
            return
        rc = self.client.loop(timeout=0)
        if rc or (self.current == self.CONNECTING and now >= self.deadline) or self.current in (
                self.AUTH_FAILED, self.UNREACHABLE):
            reason = self.AUTH_FAILED if self.current == self.AUTH_FAILED else self.UNREACHABLE
            self.close()
            self.status(reason)
            self.retry_at = now + self.delay
            self.delay = min(60, self.delay * 2)
            return
        self.core.nx_mqtt_app_tick()
        if self.current != self.CONNECTED:
            return
        if self.discovery_next is not None:
            topic, payload = create_string_buffer(80), create_string_buffer(512)
            size = self.core.nx_mqtt_discovery(self.discovery_next, self.DEVICE_ID,
                                              self.base.encode("ascii"), topic, payload)
            if size:
                body = b"" if self.discovery_clear else payload.raw[:size]
                message = self.client.publish(topic.value.decode("ascii"), body, qos=1, retain=True)
                if message.rc == 0:
                    self.discovery_next += 1
            else:
                self.discovery_next = None
                self.discovery_clear = False
        if self.commands:
            command = self.commands.popleft()
            self.core.nx_mqtt_app_receive(command, len(command))
        size = self.core.nx_mqtt_app_result(self.buffer, len(self.buffer))
        if size and self.publish("result", self.buffer.raw[:size]):
            self.core.nx_mqtt_app_result_sent()
        if now >= self.state_at:
            self.state_at = now + 0.25
            size = self.core.nx_mqtt_app_state(self.buffer, len(self.buffer))
            state = self.buffer.raw[:size]
            if state and state != self.last_state and self.publish("state", state, retain=True):
                self.last_state = state

    def publish(self, suffix, payload, retain=False):
        return self.client.publish(self.base + "/" + suffix, payload, qos=1, retain=retain).rc == 0
