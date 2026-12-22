"""Build only the BearSSL primitives used by the WPA2 station, from pinned sources."""
import argparse
from hashlib import sha256
from io import BytesIO
from pathlib import Path
from shutil import copytree, copyfile
import subprocess
import tarfile
from tempfile import TemporaryDirectory
from urllib.request import urlopen

URL = "https://www.bearssl.org/bearssl-0.6.tar.gz"
DIGEST = "6705bba1714961b41a728dfc5debbe348d2966c117649392f8c8139efc83ff14"
UNITS = (
    "codec/dec32be", "codec/enc32be", "hash/sha1", "hash/sha2small", "mac/hmac", "aead/ccm",
    "symcipher/aes_ct", "symcipher/aes_ct_dec", "symcipher/aes_ct_enc",
    "symcipher/aes_ct_ctrcbc", "symcipher/aes_ct_cbcdec",
)


def build(args):
    with (args.archive.open("rb") if args.archive else urlopen(URL, timeout=20)) as source:
        data = source.read(800_000)
    if sha256(data).hexdigest() != DIGEST:
        raise ValueError("Unexpected BearSSL archive digest.")
    destination = args.destination.resolve()
    if destination.exists():
        raise ValueError(f"{destination} already exists. Reuse it or choose a new directory.")
    destination.parent.mkdir(exist_ok=True, parents=True)
    with TemporaryDirectory(dir=destination.parent) as tmp:
        with tarfile.open(fileobj=BytesIO(data), mode="r:gz") as archive:
            archive.extractall(tmp, filter="data")
        root = Path(tmp) / "bearssl-0.6"
        output = Path(tmp) / "lib"
        output.mkdir()
        copytree(root / "inc", output / "inc")
        copyfile(root / "LICENSE.txt", output / "LICENSE.txt")
        compiler = args.cc or ("clang-21" if args.arm else "cc")
        ar = args.ar or ("llvm-ar-21" if args.arm else "ar")
        flags = ["-std=c99", "-O2", "-ffunction-sections", "-fdata-sections", "-Iinc", "-Isrc"]
        if args.arm:
            flags += ["--target=arm-none-eabi", "-mcpu=arm926ej-s", "-marm", "-mfloat-abi=soft",
                      "-ffreestanding", "-fno-builtin", "-fno-unwind-tables", "-fno-stack-protector"]
            if args.headers:
                flags += ["-isystem", str(args.headers.resolve())]
        objects = []
        for unit in UNITS:
            obj = Path(unit).name + ".o"
            subprocess.run([compiler, *flags, "-c", f"src/{unit}.c", "-o", obj], cwd=root, check=True)
            objects.append(obj)
        subprocess.run([ar, "rcs", output / "libbearssl.a", *objects], cwd=root, check=True)
        output.rename(destination)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", type=Path, help="Local copy of bearssl-0.6.tar.gz")
    parser.add_argument("--destination", type=Path, required=True)
    parser.add_argument("--arm", action="store_true", help="Target ARM926EJ-S with clang")
    parser.add_argument("--headers", type=Path, help="ARM C headers (e.g. newlib)")
    parser.add_argument("--cc")
    parser.add_argument("--ar")
    try:
        build(parser.parse_args())
    except (OSError, ValueError, tarfile.TarError, subprocess.CalledProcessError) as error:
        raise SystemExit(str(error)) from None


if __name__ == "__main__":
    main()
