"""Feed independent MP3 and PCM modules with generated audio, with no network."""
from array import array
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


def main():
    cc = sys.argv[1] if len(sys.argv) > 1 else "cc"
    audio = Path(__file__).resolve().parent
    with TemporaryDirectory(prefix="opennoxon-pipeline-") as work:
        executable = Path(work) / "pipeline"
        flags = [cc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-Werror"]
        common = [str(audio/"pipeline.c"), str(audio/"pcm.c"), str(audio.parent/"codec/noxon_mp3.c")]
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
        standalone = Path(work) / "standalone"
        check_call([*flags, str(audio/"test_standalone_audio.c"), str(audio/"standalone_audio.c"),
                    *common, "-o", str(standalone)])
        run([standalone], input=stream, check=True)
    print("MP3 → PCM: stereo and mono, −20 dB, mute and stale/stop handling passed")


if __name__ == "__main__":
    main()
