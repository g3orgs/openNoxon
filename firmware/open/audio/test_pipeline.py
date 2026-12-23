"""Feed the playback pipeline generated audio without a network."""
from array import array
from math import cos, sin, tau
from pathlib import Path
from subprocess import check_call, run
import sys
from tempfile import TemporaryDirectory

from codec.test_mp3 import generate, reference


def s16(data):
    result = array("h", data)
    if sys.byteorder == "big":
        result.byteswap()
    return result


def test_aac(executable, rate):
    stream = run([
        "ffmpeg", "-v", "error", "-f", "lavfi", "-i",
        f"aevalsrc=0.1*sin(2*PI*375*t)|0.1*sin(2*PI*715*t):s={rate}:d=0.5",
        "-c:a", "aac", "-profile:a", "aac_low", "-b:a", "64k", "-f", "adts", "-",
    ], check=True, capture_output=True).stdout
    stream = b"prefix" + stream
    actual = s16(run([executable, "aac"], input=stream, capture_output=True, check=True).stdout)
    assert 40000 < len(actual) < 50000, len(actual)

    def tone(samples, hz):
        speed = tau * hz / 44100
        real = sum(value * cos(i * speed) for i, value in enumerate(samples))
        imag = sum(value * sin(i * speed) for i, value in enumerate(samples))
        return abs(complex(real, imag)) / len(samples)

    left = actual[10000:18000:2]
    right = actual[10001:18000:2]
    assert tone(left, 375) > 60 and tone(left, 375) > 5 * tone(left, 715)
    assert tone(right, 715) > 60 and tone(right, 715) > 5 * tone(right, 375)
    muted = run([executable, "aac", "mute"], input=stream, capture_output=True, check=True).stdout
    assert len(muted) == len(actual)*2 and not any(muted)
    print(f"AAC-LC ADTS {rate} Hz → 44100 Hz PCM: fragmented input, stereo, −20 dB and mute passed")


def main():
    cc = sys.argv[1] if len(sys.argv) > 1 else "cc"
    faad = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 and sys.argv[2] else None
    audio = Path(__file__).resolve().parent
    with TemporaryDirectory(prefix="opennoxon-pipeline-") as work:
        executable = Path(work) / "pipeline"
        flags = [cc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-Werror"]
        common = [str(audio/"pipeline.c"), str(audio/"pcm.c"), str(audio.parent/"codec/noxon_mp3.c")]
        if faad:
            flags.extend(["-DNOXON_AAC", "-I", str(faad)])
            common.extend([str(audio.parent/"codec/noxon_aac.c"), str(faad/"libfaad.a"), "-lm"])
        check_call([*flags, str(audio/"test_pipeline.c"), *common, "-o", str(executable)])
        for channels in (1, 2):
            stream = generate(channels=channels)
            expected = s16(reference(stream))
            if channels == 1:
                expected = array("h", (each for sample in expected for each in (sample, sample)))
            actual = s16(run([executable], input=stream, capture_output=True, check=True).stdout)
            assert len(actual) == len(expected) and any(actual)
            assert max(abs(got - want / 10) for got, want in zip(actual, expected)) < 1
            muted = run([executable, "mute"], input=stream, capture_output=True, check=True).stdout
            assert len(muted) == len(actual)*2 and not any(muted)
        if faad:
            for rate in (22050, 44100):
                test_aac(executable, rate)
        standalone = Path(work) / "standalone"
        check_call([*flags, str(audio/"test_standalone_audio.c"), str(audio/"standalone_audio.c"),
                    *common, "-o", str(standalone)])
        run([standalone], input=stream, check=True)
    print("MP3 → PCM: stereo and mono, −20 dB, mute and stale/stop handling passed")


if __name__ == "__main__":
    main()
