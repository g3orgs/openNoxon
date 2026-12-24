#!/usr/bin/env python3
"""Build the fixed-point OpenNoxon decoder from the pinned libopus archive."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import io
import os
from pathlib import Path
import re
import subprocess
import tarfile
from tempfile import TemporaryDirectory


ROOT = Path(__file__).resolve().parent
VERSION = "1.5.2"
ARCHIVE_URL = f"https://downloads.xiph.org/releases/opus/opus-{VERSION}.tar.gz"
DIGEST = "65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1"
HEADERS = ("opus.h", "opus_defines.h", "opus_types.h")


def units(source, makefile, name):
    code = (source / makefile).read_text(encoding="utf-8").replace("\\\n", " ")
    match = re.search(rf"^{name} = ([^\n]+)$", code, re.MULTILINE)
    if not match:
        raise ValueError(f"{makefile}: missing {name}")
    return match[1].split()


def add_service_points(source, silk_service):
    """Poll often enough to keep audio DMA and input sampling responsive."""
    loops = {
        "src/opus_decoder.c": ((r"for \(i=0;i<count;i\+\+\)", "i", 0),),
        "celt/bands.c": ((r"for \(i=start;i<end;i\+\+\)", "i", 0),),
        "celt/celt.c": (
            (r"for \(i=0;i<N-4;i\+=5\)", "i", 15),
            (r"for \(i=0;i<N;i\+\+\)", "i", 63),
            (r"for \(i=0;i<overlap;i\+\+\)", "i", 31),
        ),
        "celt/celt_decoder.c": ((r"for \(j=0;j<N;j\+\+\)", "j", 63),),
        "celt/mdct.c": (
            (r"for ?\(i=0;i<N4;i\+\+\)", "i", 31),
            (r"for ?\(i=0;i<\(N4\+1\)>>1;i\+\+\)", "i", 31),
        ),
        "celt/kiss_fft.c": (
            (r"for \(i=0;i<N;i\+\+\)", "i", 15),
            (r"for \(j=0;j<m;j\+\+\)", "j", 63),
            (r"for \( u=0; u<m; \+\+u \)", "u", 63),
        ),
        "celt/rate.c": ((r"for \(i=0;i<ALLOC_STEPS;i\+\+\)", "i", 0),),
        "celt/vq.c": (
            (r"for \(i=0;i<len-stride;i\+\+\)", "i", 63),
            (r"for \(i=len-2\*stride-1;i>=0;i--\)", "i", 63),
        ),
    }
    if silk_service:
        # Hybrid packets run the complete SILK decoder before reaching CELT.
        loops.update({
            "silk/dec_API.c": (
                (r"for\( n = 0; n < decControl->nChannelsInternal; n\+\+ \)", "n", 0),
                (r"for\( n = 0; n < silk_min\( decControl->nChannelsAPI, decControl->nChannelsInternal \); n\+\+ \)", "n", 0),
            ),
            "silk/decode_pulses.c": ((r"for\( i = 0; i < iter; i\+\+ \)", "i", 3),),
            "silk/decode_core.c": (
                (r"for\( i = 0; i < psDec->frame_length; i\+\+ \)", "i", 63),
                (r"for\( k = 0; k < psDec->nb_subfr; k\+\+ \)", "k", 0),
                (r"for\( i = 0; i < psDec->subfr_length; i\+\+ \)", "i", 31),
            ),
            "silk/LPC_analysis_filter.c": ((r"for\( ix = d; ix < len; ix\+\+ \)", "ix", 31),),
            "silk/PLC.c": (
                (r"for\( i = 0; i < psDec->frame_length; i\+\+ \)", "i", 31),
                (r"for\( i = 0; i < psDec->subfr_length; i\+\+ \)", "i", 31),
            ),
            "silk/CNG.c": ((r"for\( i = 0; i < length; i\+\+ \)", "i", 31),),
            "silk/resampler_private_up2_HQ.c": ((r"for\( k = 0; k < len; k\+\+ \)", "k", 31),),
            "silk/resampler_private_IIR_FIR.c": (),
        })
    for unit, hooks in loops.items():
        path = source / unit
        code = path.read_text(encoding="utf-8")
        service = "nx_opus_silk_service" if unit.startswith("silk/") else "nx_board_service"
        for loop, counter, mask in hooks:
            call = f"if (!({counter} & {mask})) " if mask else ""
            code, count = re.subn(loop + r"\s*\{", lambda match: match[0]
                                  + "\n      " + call + f"{service}();", code)
            if not count:
                raise ValueError(f"{unit}: missing Opus board service point")
        if unit == "celt/celt_decoder.c":
            loop = "      for (i=0;i<N;i++)\n         out_syn[c][i] = SATURATE(out_syn[c][i], SIG_SAT);"
            if code.count(loop) != 1:
                raise ValueError(f"{unit}: missing IMDCT output saturation loop")
            code = code.replace(loop, """      for (i=0;i<N;i++)
      {
         if (!(i & 63)) nx_board_service();
         out_syn[c][i] = SATURATE(out_syn[c][i], SIG_SAT);
      }""")
        if unit == "silk/resampler_private_IIR_FIR.c":
            loop = "    for( index_Q16 = 0; index_Q16 < max_index_Q16; index_Q16 += index_increment_Q16 ) {"
            if code.count(loop) != 1:
                raise ValueError(f"{unit}: missing SILK interpolation loop")
            code = code.replace(loop, "    unsigned int samples = 0;\n" + loop
                                + "\n        if (!(samples++ & 63)) nx_opus_silk_service();")
        path.write_text(f"extern void {service}(void);\n" + code, encoding="utf-8")


def build(archive, output, cc, ar, host, board_service, headers, jobs, silk_service=False):
    source_bytes = archive.read_bytes()
    if hashlib.sha256(source_bytes).hexdigest() != DIGEST:
        raise ValueError(f"{archive} does not match the pinned libopus {VERSION} source")
    output.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="opennoxon-opus-", dir=output) as temp:
        stage = Path(temp)
        with tarfile.open(fileobj=io.BytesIO(source_bytes), mode="r:gz") as source_archive:
            source_archive.extractall(stage, filter="data")
        source = stage / f"opus-{VERSION}"
        files = [source / name for name in ("src/opus.c", "src/opus_decoder.c", "src/extensions.c")]
        files += [source / name for name in units(source, "celt_sources.mk", "CELT_SOURCES")
                  if name != "celt/celt_encoder.c"]
        for group in ("SILK_SOURCES", "SILK_SOURCES_FIXED"):
            files += [source / name for name in units(source, "silk_sources.mk", group)]
        if board_service:
            add_service_points(source, silk_service)
            files.append(ROOT / "opus_board.c")

        flags = [
            "-std=gnu99", "-O3", "-ffunction-sections", "-fdata-sections",
            "-DNDEBUG", "-DOPUS_BUILD", "-DVAR_ARRAYS", "-DFIXED_POINT", "-DDISABLE_FLOAT_API",
            "-DHAVE_LRINTF", f'-DPACKAGE_VERSION="{VERSION}"', "-I", str(source),
            *("-I" + str(source / directory) for directory in ("include", "celt", "silk", "silk/fixed")),
        ]
        if not host:
            flags += ["--target=arm-none-eabi", "-mcpu=arm926ej-s", "-marm", "-mfloat-abi=soft",
                      "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
                      "-DOPUS_ARM_ASM", "-DOPUS_ARM_INLINE_ASM", "-DOPUS_ARM_INLINE_EDSP",
                      "-Dabs=__builtin_abs"]
            if headers:
                flags += ["-isystem", str(headers)]

        def compile_unit(file):
            obj = stage / (file.parent.name + "_" + file.stem + ".o")
            unit_flags = []
            if board_service and file.parent != ROOT:
                unit_flags += ["-Dmemset=nx_opus_memset", "-Dmemcpy=nx_opus_memcpy",
                               "-Dmemmove=nx_opus_memmove"]
            if silk_service and file.name == "opus_board.c":
                unit_flags.append("-DNX_OPUS_SILK_SERVICE")
            subprocess.check_call([cc, *flags, *unit_flags, "-c", str(file), "-o", str(obj)])
            return str(obj)

        with ThreadPoolExecutor(max_workers=jobs) as pool:
            objects = list(pool.map(compile_unit, files))
        subprocess.check_call([ar, "rcsD", str(stage / "libopus.a"), *objects])
        (stage / "libopus.a").replace(output / "libopus.a")
        for name in HEADERS:
            (output / name).write_bytes((source / "include" / name).read_bytes())
        (output / "COPYING").write_bytes((source / "COPYING").read_bytes())


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     epilog=f"Pinned archive: {ARCHIVE_URL}")
    parser.add_argument("--archive", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--cc")
    parser.add_argument("--ar")
    target = parser.add_mutually_exclusive_group()
    target.add_argument("--host", action="store_true", help="build for native tests")
    target.add_argument("--board-service", action="store_true", help="poll DMA and inputs while decoding")
    parser.add_argument("--silk-service", action="store_true", help="also poll inside SILK and Hybrid packets")
    parser.add_argument("--headers", type=Path, help="ARM C library header directory, e.g. newlib")
    parser.add_argument("--jobs", type=int, default=min(8, os.cpu_count() or 1))
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    if args.silk_service and not args.board_service:
        parser.error("--silk-service requires --board-service")
    cc = args.cc or ("cc" if args.host else "clang-21")
    ar = args.ar or ("ar" if args.host else "llvm-ar-21")
    build(args.archive, args.output, cc, ar, args.host, args.board_service, args.headers, args.jobs,
          args.silk_service)


if __name__ == "__main__":
    main()
