"""Deterministic HTTP response fixtures for HTTP and HTTPS station URLs."""
from ctypes import (
    CDLL, POINTER, Structure, byref, c_char, c_char_p, c_int, c_size_t, c_uint,
    c_ubyte, c_uint32,
)
from pathlib import Path
from urllib.parse import urljoin, urlsplit

BUILD = Path(__file__).resolve().parents[1] / "build"
SUNSHINE_HOST = "stream.sunshine-live.de"
SIM_CONTENT_HOST = "audio.example.invalid"
AUDIO_START = b"\xff\xfb\xb0\x00"


class Response(Structure):
    _fields_ = [
        ("result", c_int), ("error", c_int), ("status", c_uint),
        ("location", c_char * 1025), ("content_length", c_uint32),
        ("has_content_length", c_uint), ("seen", c_uint), ("bytes", c_uint),
        ("line_length", c_uint), ("fields", c_uint), ("pending_cr", c_uint),
        ("line", c_ubyte * 1152),
    ]


class Streams:
    def __init__(self):
        library = CDLL(str(BUILD / "radio_http.so"))
        self.init = library.radio_http_init
        self.init.argtypes = [POINTER(Response)]
        self.init.restype = None
        self.feed = library.radio_http_feed
        self.feed.argtypes = [POINTER(Response), c_char_p, c_size_t, POINTER(c_size_t)]
        self.feed.restype = c_int

    @staticmethod
    def wire(host, available):
        if not available:
            return b"HTTP/1.1 503 Service Unavailable\r\n\r\n"
        if host == SUNSHINE_HOST:
            return (b"HTTP/1.0 302 Found\r\n"
                    b"Location: https://audio.example.invalid/sunshine-live.mp3\r\n\r\n")
        return b"HTTP/1.0 200 OK\r\nContent-Type: audio/mpeg\r\n\r\n" + AUDIO_START

    def open(self, url, available):
        statuses = []
        allowed = {"ice1.somafm.com", SUNSHINE_HOST, SIM_CONTENT_HOST}
        for _ in range(3):
            parsed = urlsplit(url)
            if parsed.scheme not in ("http", "https") or parsed.hostname not in allowed:
                break
            response = Response()
            consumed = c_size_t()
            self.init(byref(response))
            packet = self.wire(parsed.hostname, available)
            # Fragment the header while keeping the first payload bytes in its final read.
            first, final = packet[:15], packet[15:]
            self.feed(byref(response), first, len(first), byref(consumed))
            result = self.feed(byref(response), final, len(final), byref(consumed))
            statuses.append(response.status)
            if result == 1:  # AUDIO
                return final[consumed.value:] == AUDIO_START, statuses
            if result != 2:  # REDIRECT
                break
            url = urljoin(url, response.location.decode("ascii"))
        return False, statuses
