"""Build BearSSL for the WPA2 station and optional HTTPS streaming."""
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
TLS_BULK_UNITS = (
    "symcipher/aes_ct_ctr.c",
    "hash/ghash_ctmul.c",
    "hash/ghash_ctmul32.c",
    "symcipher/chacha20_ct.c",
    "symcipher/poly1305_ctmul.c",
    "symcipher/poly1305_ctmul32.c",
)


def add_board_service_points(root):
    """Keep audio and IR serviced during synchronous ARM TLS record processing."""
    loop = "\twhile (len > 0) {"
    serviced = (
        "\tfor (unsigned blocks = 0; len > 0; ++blocks) {\n"
        "\t\tif ((blocks & 7u) == 7u) nx_board_service();"
    )
    for unit in TLS_BULK_UNITS:
        path = root / "src" / unit
        code = path.read_text(encoding="utf-8")
        if code.count(loop) != 1:
            raise ValueError(f"{unit}: missing unique TLS service point")
        # The call depends only on the number of public-length blocks seen.
        # Preserve the library's cipher, authentication and validation code.
        code = code.replace(loop, serviced, 1)
        path.write_text("extern void nx_board_service(void);\n" + code, encoding="utf-8")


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
                      "-ffreestanding", "-fno-builtin", "-fno-unwind-tables", "-fno-stack-protector",
                      "-DBR_USE_URANDOM=0", "-DBR_USE_UNIX_TIME=0"]
            if args.headers:
                flags += ["-isystem", str(args.headers.resolve())]
        units = [Path("src", unit + ".c") for unit in UNITS]
        if not args.wpa_only:
            if args.arm:
                add_board_service_points(root)
            units = sorted(path.relative_to(root) for path in (root / "src").rglob("*.c"))
        objects = []
        for unit in units:
            obj = "_".join(unit.with_suffix(".o").parts)
            subprocess.run([compiler, *flags, "-c", unit, "-o", obj], cwd=root, check=True)
            objects.append(obj)
        subprocess.run([ar, "rcs", output / "libbearssl.a", *objects], cwd=root, check=True)
        output.rename(destination)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", type=Path, help="Local copy of bearssl-0.6.tar.gz")
    parser.add_argument("--destination", type=Path, required=True)
    parser.add_argument("--arm", action="store_true", help="Target ARM926EJ-S with clang")
    parser.add_argument("--wpa-only", action="store_true", help="Build just the WPA2 primitives")
    parser.add_argument("--headers", type=Path, help="ARM C headers (e.g. newlib)")
    parser.add_argument("--cc")
    parser.add_argument("--ar")
    try:
        build(parser.parse_args())
    except (OSError, ValueError, tarfile.TarError, subprocess.CalledProcessError) as error:
        raise SystemExit(str(error)) from None


if __name__ == "__main__":
    main()
