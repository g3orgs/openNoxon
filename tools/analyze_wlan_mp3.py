#!/usr/bin/env python3
"""Analyze UART captures of a paced 44.1 kHz MPEG-1 WLAN stream.

After MP3 PCM output, capture V and v together at least every 30 seconds.
Use the same file, sender rate and WLAN for both firmware builds. Capture at
least 120 seconds to cover the observed failure after roughly 110 seconds.

    python3 tools/analyze_wlan_mp3.py baseline.uart
    python3 tools/analyze_wlan_mp3.py candidate.uart --require-seconds 120 --expect-kbps 128
"""

import argparse
import re
from dataclasses import dataclass
from pathlib import Path


MPEG_PCM_FRAMES = 1152
DMA_PCM_FRAMES = 8
SOURCE_HZ = 44100
ERRORS = ("gaps", "stalls", "underruns", "errors", "slips")
FIELDS = {
    "BOARD ": ("stream_bytes", "player", "test", "lan", "wifi", "uart_dropped"),
    "MP3 perf ": ("frames",),
    "MP3 buffers ": ("input", "prefetch", "primed"),
    "MP3 work ": ("wifi_ms", "net_ms", "audio_ms"),
    "AV PCM=": ("PCM", "queued", "packets", "ms", *ERRORS),
}


@dataclass(frozen=True)
class Sample:
    board: dict[str, int]
    decoder: dict[str, int]
    buffer: dict[str, int]
    work: dict[str, int]
    dma: dict[str, int]


def captures(lines):
    samples = []
    fields = {}
    for line in lines:
        if line.startswith("AV stopped") or line.startswith("MP3 connecting"):
            if len(samples) >= 2:
                yield samples
            samples = []
            fields.clear()
        for prefix, required in FIELDS.items():
            if line.startswith(prefix):
                if prefix == "BOARD ":
                    fields.clear()
                values = {key: int(value) for key, value in
                          re.findall(r"\b(\w+)=(\d+)(?=\s|$)", line)}
                if all(key in values for key in required):
                    fields[prefix] = values
                if prefix == "AV PCM=":
                    if all(name in fields for name in FIELDS) and fields[prefix]["PCM"]:
                        sample = Sample(*(fields[name] for name in FIELDS))
                        if samples and sample.dma["ms"] <= samples[-1].dma["ms"]:
                            raise ValueError("PCM clock restarted in a capture")
                        samples.append(sample)
                    fields.clear()
                break
    if len(samples) >= 2:
        yield samples


def elapsed(first, last):
    return (last.dma["ms"] - first.dma["ms"]) / 1000


def intervals(samples):
    for first, last in zip(samples, samples[1:]):
        seconds = elapsed(first, last)
        total = DMA_PCM_FRAMES * (last.dma["packets"] - first.dma["packets"])
        audible = last.dma["PCM"] - first.dma["PCM"]
        decoded = last.decoder["frames"] - first.decoder["frames"]
        queue = last.dma["queued"] - first.dma["queued"]
        work = {key: (last.work[key] - first.work[key]) / (10 * seconds) for key in first.work}
        gaps = last.dma["gaps"] - first.dma["gaps"]
        silence = (total - audible) * seconds / total if total else 0
        accounting = queue + audible - decoded * MPEG_PCM_FRAMES
        yield (f"{seconds:7.3f}s  DMA {total / seconds:7.1f}/s  "
               f"MP3 {decoded / seconds:6.3f}/{total / (seconds * MPEG_PCM_FRAMES):6.3f}/s  "
               f"PCM queue {queue / seconds:+7.1f}/s  "
               f"prefetch {first.buffer['prefetch']}→{last.buffer['prefetch']} B  "
               f"gaps {gaps:+d}  silence {silence:.3f}s  "
               f"WLAN {work['wifi_ms']:.1f}%  net {work['net_ms']:.1f}%  "
               f"audio {work['audio_ms']:.1f}%  frame balance {accounting:+d}")


def verify(samples, seconds, expected_kbps):
    first, last = samples[0], samples[-1]
    duration = elapsed(first, last)
    if duration < seconds:
        raise ValueError(f"captured only {duration:.3f}s of the requested {seconds:g}s")
    for sample in samples:
        board = sample.board
        if (board["player"], board["test"], board["lan"], board["wifi"]) != (1, 0, 0, 4):
            raise ValueError("capture does not show uninterrupted WLAN playback")
        if board["uart_dropped"]:
            raise ValueError("capture contains UART drops")
        if not sample.buffer["primed"]:
            raise ValueError("capture contains unprimed input")
        for name in ERRORS:
            if sample.dma[name]:
                raise ValueError(f"AV {name}={sample.dma[name]}")
    for first_sample, last_sample in zip(samples, samples[1:]):
        pcm = last_sample.dma["PCM"] - first_sample.dma["PCM"]
        packets = last_sample.dma["packets"] - first_sample.dma["packets"]
        nominal = SOURCE_HZ * elapsed(first_sample, last_sample)
        if pcm <= 0 or abs(pcm - nominal) > 0.03 * nominal + 256:
            raise ValueError("PCM count diverged from 44.1 kHz")
        if packets * DMA_PCM_FRAMES != pcm:
            raise ValueError("DMA queued silence during playback")
    received = last.board["stream_bytes"] - first.board["stream_bytes"]
    decoded = last.decoder["frames"] - first.decoder["frames"]
    if received <= 0 or decoded <= 0:
        raise ValueError("no ongoing network input or decoding")
    buffered = sum(last.buffer[key] - first.buffer[key] for key in ("prefetch", "input"))
    kbps = (received - buffered) * 8 * SOURCE_HZ / (decoded * MPEG_PCM_FRAMES * 1000)
    if expected_kbps and abs(kbps - expected_kbps) > 0.1 * expected_kbps:
        raise ValueError(f"estimated {kbps:.1f} kbit/s instead of {expected_kbps:g} kbit/s")
    print(f"PASS: {duration:.3f}s  WLAN MP3 ≈{kbps:.1f} kbit/s  no gaps or DMA faults")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("capture", type=Path)
    parser.add_argument("--require-seconds", type=float, help="fail unless one MP3 run meets the acceptance criteria")
    parser.add_argument("--expect-kbps", type=int, help="expected CBR source bitrate for acceptance")
    args = parser.parse_args()
    if args.expect_kbps is not None and (args.expect_kbps <= 0 or not args.require_seconds):
        parser.error("positive --expect-kbps requires --require-seconds")
    if args.require_seconds is not None and not 0 < args.require_seconds <= 3600:
        parser.error("--require-seconds must be greater than zero and at most 3600")
    try:
        with args.capture.open(encoding="utf-8", errors="replace") as lines:
            runs = list(captures(lines))
        if not runs:
            raise ValueError("no complete MP3 runs with BOARD and v diagnostics")
        for number, samples in enumerate(runs, 1):
            print(f"Run {number}: {elapsed(samples[0], samples[-1]):.3f}s")
            for result in intervals(samples):
                print(result)
        if args.require_seconds:
            if len(runs) != 1:
                raise ValueError("acceptance requires a capture of one MP3 run")
            verify(runs[0], args.require_seconds, args.expect_kbps)
    except (OSError, ValueError) as error:
        parser.exit(1, f"WLAN MP3 analysis failed: {error}\n")


if __name__ == "__main__":
    main()
