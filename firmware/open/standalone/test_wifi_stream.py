"""Repeat the AAC and Opus test with a simulated WLAN delivery schedule.

From firmware/open run python3 -m standalone.test_wifi_stream CC FAAD_DIR OPUS_DIR.
FAAD_DIR and OPUS_DIR refer to the same host builds as the codec tests.
FFmpeg generates the two test streams locally.
"""

from pathlib import Path
from subprocess import run
from sys import argv
from tempfile import TemporaryDirectory


def encode(codec):
    formats = {
        "aac": ["-c:a", "aac", "-profile:a", "aac_low", "-b:a", "192k", "-f", "adts"],
        "opus": [
            "-c:a", "libopus", "-b:a", "64k", "-vbr", "off",
            "-frame_duration", "60", "-page_duration", "540000", "-f", "opus",
        ],
    }
    source = "aevalsrc=0.1*sin(2*PI*375*t)|0.1*sin(2*PI*715*t):s=48000:d=44"
    return run(
        ["ffmpeg", "-nostdin", "-v", "error", "-f", "lavfi", "-i", source, *formats[codec], "-"],
        capture_output=True, check=True,
    ).stdout


def main(cc, faad, opus):
    standalone = Path(__file__).resolve().parent
    audio = standalone.parent / "audio"
    codec = standalone.parent / "codec"
    faad, opus = Path(faad).resolve(), Path(opus).resolve()
    with TemporaryDirectory(prefix="opennoxon-wifi-stream-") as work:
        executable = Path(work) / "wifi-stream"
        run(
            [
                cc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-Werror",
                "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                "-DNX_BOARD_AUDIO", "-DNX_BOARD_KEYS", "-DNOXON_AAC", "-DNOXON_OPUS", "-I", faad, "-I", opus,
                standalone / "test_wifi_stream.c", standalone / "board_audio.c",
                audio / "standalone_audio.c", audio / "pipeline.c", audio / "pcm.c",
                audio / "resample.c", codec / "noxon_mp3.c", codec / "noxon_aac.c",
                codec / "noxon_ogg.c", codec / "noxon_opus.c",
                standalone.parent / "ui" / "noxon_ui.c", faad / "libfaad.a",
                opus / "libopus.a", "-lm", "-o", executable,
            ],
            check=True,
        )
        for name in ("aac", "opus"):
            run([executable, name], input=encode(name), check=True)


if __name__ == "__main__":
    if len(argv) != 4:
        raise SystemExit("usage: python3 -m standalone.test_wifi_stream CC FAAD_DIR OPUS_DIR")
    main(*argv[1:])
