#!/usr/bin/env python3
"""Build the optional ARM926 fixed-point decoder from a local source archive."""

import argparse
import hashlib
import io
from pathlib import Path
import re
import subprocess
import tarfile
from tempfile import TemporaryDirectory


ROOT = Path(__file__).resolve().parent
VERSION = (0, 16, 4)
DIGEST = "cd4c3aa4bf894c957b9b8662eca109927b43b19adafc4ff67eb5349d29d45198"
SOURCES = ("bit.c", "fixed.c", "frame.c", "huffman.c", "layer12.c", "layer3.c",
           "stream.c", "synth.c", "timer.c", "imdct_l_arm.S")


def pack_synthesis_window(source):
    """Keep the original SSO coefficients, in contiguous cyclic phase order."""
    data = (source / "D.dat").read_text()
    coefficients = re.findall(r"-?PRESHIFT\(0x[\da-f]{8}\)", data)
    if len(coefficients) != 17 * 32:
        raise ValueError("D.dat: unexpected synthesis window")

    with (source / "nx_mad_window.h").open("w") as header:
        header.write("static const mad_fixed_t window[17][4][16] = {\n")
        for start in range(0, len(coefficients), 32):
            row = coefficients[start:start + 16]
            if row != coefficients[start + 16:start + 32]:
                raise ValueError("D.dat: unexpected phase repetition")
            header.write("  {\n")
            # Match BACK_EVEN, BACK_ODD, FORWARD_EVEN and FORWARD_ODD.
            for step in (-2, 2):
                for parity in (0, 1):
                    phase = [row[(parity + step * i) % 16] for i in range(8)]
                    # The repeated phases allow a contiguous load at any offset.
                    header.write("    { " + ", ".join(phase + phase) + " },\n")
            header.write("  },\n")
        header.write("};\n")

    synth = source / "synth.c"
    code = synth.read_text()
    start = code.index("static\nvoid synth_full(")
    end = code.index("\n# endif\n", start)
    arm = "libmad_synth_arm.inc"
    (source / arm).write_bytes((ROOT / arm).read_bytes())
    synth.write_text(code[:start] + f'# include "{arm}"' + code[end:])


def add_service_points(source):
    """Yield during the longer fixed-point loops on the polling ARM board."""
    for unit, hooks in {
        "layer3.c": (
            ("while (big_values-- && cachesz + bits_left - fakebits > 0) {",
             "if (!(big_values & 15)) nx_board_service();"),
            ("while (cachesz + bits_left - fakebits > 0 && xrptr <= &xr[572]) {",
             "if (!((xrptr - xr) & 28)) nx_board_service();"),
            ("for (ch = 0; ch < nch; ++ch) {", "nx_board_service();"),
            ("for (l = 18 * sb; l < 576; ++l) {",
             "if (!(l & 63)) nx_board_service();"),
            ("for (sfbi = l = 0; l < 576; ++sfbi, l += n) {",
             "if (!(sfbi & 3)) nx_board_service();"),
            ("for (xr += 18; xr < bound; xr += 18) {",
             "if ((bound - xr) % (8 * 18) == 0) nx_board_service();"),
            ("for (sb = 2; sb < sblimit; ++sb, l += 18) {",
             "if (!(sb & 3)) nx_board_service();"),
        ),
        "synth.c": (("for (s = 0; s < ns; ++s) {", "nx_board_service();"),),
    }.items():
        path = source / unit
        code = path.read_text()
        for loop, call in hooks:
            if loop not in code:
                raise ValueError(f"{unit}: missing expected service point")
            code = code.replace(loop, loop + "\n      " + call)
        if unit == "layer3.c":
            # III_reorder copies up to 2304 bytes using the freestanding
            # bytewise memcpy. Copy complete 18-sample subbands and keep
            # the original first subband (2 for mixed blocks, 0 otherwise).
            copy = "memcpy(&xr[18 * sb], &tmp[sb], (576 - 18 * sb) * sizeof(mad_fixed_t));"
            if code.count(copy) != 1:
                raise ValueError(f"{unit}: missing expected short block copy")
            code = code.replace(copy, """for (; sb < 32; ++sb) {
    if (!(sb & 3)) nx_board_service();
    memcpy(&xr[18 * sb], &tmp[sb], sizeof tmp[sb]);
  }""")
        path.write_text("extern void nx_board_service(void);\n" + code)


def build(archive, output, cc, ar, board_service=False):
    source_bytes = archive.read_bytes()
    if hashlib.sha256(source_bytes).hexdigest() != DIGEST:
        raise ValueError(f"{archive} does not match the pinned libmad 0.16.4 source")
    output.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="opennoxon-libmad-", dir=output) as temp:
        stage = Path(temp)
        with tarfile.open(fileobj=io.BytesIO(source_bytes), mode="r:xz") as source:
            source.extractall(stage, filter="data")
        source = stage / "libmad-0.16.4"
        if board_service:
            add_service_points(source)
        pack_synthesis_window(source)

        header = (source / "mad.h.in").read_text()
        header = re.sub(r"^#cmakedefine (FPM_\w+)$",
                        lambda match: "#define FPM_ARM 1" if match[1] == "FPM_ARM" else "",
                        header, flags=re.MULTILINE)
        header = header.replace("@SIZEOF_INT@", "4")
        for field, part in zip(("MAJOR", "MINOR", "PATCH"), VERSION):
            header = header.replace(f"@CMAKE_PROJECT_VERSION_{field}@", str(part))
        (stage / "mad.h").write_text(header)
        (stage / "stdio.h").write_text("int sprintf(char *, const char *, ...);\n")
        (stage / "stdlib.h").write_text(
            "#include <stddef.h>\nvoid *malloc(size_t);\n"
            "void *calloc(size_t, size_t);\nvoid free(void *);\n"
        )
        # The wrapper supplies both persistent workspaces directly. Libmad's
        # fallback allocator must fail without claiming foreign memory.
        allocator = stage / "mad_alloc.c"
        allocator.write_text(
            "#include <stddef.h>\n"
            "void *nx_mad_malloc(size_t size) { (void)size; return NULL; }\n"
            "void *nx_mad_calloc(size_t count, size_t size)\n"
            "{ (void)count; (void)size; return NULL; }\n"
            "void nx_mad_free(void *memory) { (void)memory; }\n"
        )

        flags = [
            "--target=arm-none-eabi", "-mcpu=arm926ej-s", "-marm", "-mfloat-abi=soft",
            "-O3", "-ffreestanding", "-fno-builtin", "-ffunction-sections", "-fdata-sections",
            "-DNDEBUG", "-DOPT_SPEED", "-DASO_IMDCT", "-DASO_INTERLEAVE1",
            "-Dmalloc=nx_mad_malloc", "-Dcalloc=nx_mad_calloc", "-Dfree=nx_mad_free",
            "-I", str(stage), "-I", str(ROOT / "arm_test"),
        ]
        if board_service:
            flags.append("-DNX_MAD_BOARD_SERVICE")
        objects = []
        for file in [allocator, *(source / name for name in SOURCES)]:
            obj = stage / (file.stem + ".o")
            subprocess.check_call([cc, *flags, "-c", str(file), "-o", str(obj)])
            objects.append(str(obj))
        subprocess.check_call([ar, "rcsD", str(stage / "libmad.a"), *objects])
        for name in ("mad.h", "libmad.a"):
            (stage / name).replace(output / name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--cc", default="clang-21")
    parser.add_argument("--ar", default="llvm-ar-21")
    parser.add_argument("--board-service", action="store_true",
                        help="call nx_board_service to feed audio and sample IR while decoding")
    args = parser.parse_args()
    build(args.archive, args.output, args.cc, args.ar, args.board_service)


if __name__ == "__main__":
    main()
