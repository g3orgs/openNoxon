#!/usr/bin/env python3
"""Build the fixed-point AAC-LC/HE-AAC decoder from a pinned FAAD2 archive."""

import argparse
import hashlib
import io
from pathlib import Path
import re
import subprocess
import tarfile
from tempfile import TemporaryDirectory


ROOT = Path(__file__).resolve().parent
VERSION = "2.11.4"
ARCHIVE_URL = f"https://codeload.github.com/knik0/faad2/tar.gz/refs/tags/{VERSION}"
DIGEST = "ee479ccbae4a8387ab696e6f21a481bd83fe3881471cafa81b4ae59d7d3aed43"
SOURCES = (
    "bits", "cfft", "common", "decoder", "drc", "error", "filtbank", "huffman",
    "is", "mdct", "mp4", "ms", "output", "pns", "pulse", "specrec", "syntax", "tns",
    "sbr_dct", "sbr_dec", "sbr_e_nf", "sbr_fbt", "sbr_hfadj", "sbr_hfgen",
    "sbr_huff", "sbr_qmf", "sbr_syntax", "sbr_tf_grid",
)


def substitute(source, name, old, new, expected=1):
    path = source / f"{name}.c"
    code = path.read_text(encoding="utf-8")
    if code.count(old) != expected:
        raise ValueError(f"{path.name}: unexpected FAAD2 source near {old!r}")
    path.write_text(code.replace(old, new), encoding="utf-8")


def guard_allocations(source):
    """Upstream assumes a hosted heap. Return errors when the arena is full."""
    substitute(source, "common", '#include "common.h"',
               '#include "common.h"\n#include "faad_heap.h"')
    substitute(source, "common", "return malloc(size);", "return nx_faad_alloc(size);")
    substitute(source, "common", "    free(b);", "    nx_faad_free(b);")
    for name, allocation, guard in (
        ("drc", "faad_malloc(sizeof(drc_info));", "if (!drc) return NULL;"),
        ("filtbank", "faad_malloc(sizeof(fb_info));", "if (!fb) return NULL;"),
        ("mdct", "faad_malloc(sizeof(mdct_info));", "if (!mdct) return NULL;"),
        ("cfft", "faad_malloc(sizeof(cfft_info));", "if (!cfft) return NULL;"),
        ("cfft", "faad_malloc(n*sizeof(complex_t));\n\n#ifndef FIXED_POINT",
         "if (!cfft->work) { faad_free(cfft); return NULL; }"),
        ("bits", "faad_malloc((bytes+1)*sizeof(uint8_t));", "if (!buffer) return NULL;"),
    ):
        statement, *tail = allocation.split("\n", 1)
        replacement = statement + "\n    " + guard
        if tail:
            replacement += "\n" + tail[0]
        substitute(source, name, allocation, replacement)

    mdct_init = "mdct->cfft = cffti(N/4);"
    substitute(source, "mdct", mdct_init,
               mdct_init + "\n    if (!mdct->cfft) { faad_free(mdct); return NULL; }")
    fb_init = "fb->mdct2048 = faad_mdct_init(2*frame_len);"
    substitute(source, "filtbank", fb_init, fb_init + "\n"
               "    if (!fb->mdct256 || !fb->mdct2048) {\n"
               "        filter_bank_end(fb);\n        return NULL;\n    }")
    decoder_drc = "hDecoder->drc = drc_init(REAL_CONST(1.0), REAL_CONST(1.0));"
    substitute(source, "decoder", decoder_drc,
               decoder_drc + "\n    if (!hDecoder->drc) { faad_free(hDecoder); return NULL; }")
    decoder_fb = "hDecoder->fb = filter_bank_init(hDecoder->frameLength);"
    substitute(source, "decoder", decoder_fb,
               decoder_fb + "\n    if (!hDecoder->fb) return -1;", expected=2)
    substitute(source, "decoder", "hDecoder->config.defObjectType = MAIN;",
               "hDecoder->config.defObjectType = LC;")

    errors = source / "error.h"
    errors.write_text(errors.read_text(encoding="utf-8").replace(
        "#define NUM_ERROR_MESSAGES 35", "#define FAAD_ERROR_MEMORY 35\n#define NUM_ERROR_MESSAGES 36"),
        encoding="utf-8")
    substitute(source, "error", '    "Long term prediction not initialised"',
               '    "Long term prediction not initialised",\n    "Not enough decoder memory"')
    substitute(source, "specrec", '#include "common.h"',
               '#include "common.h"\n#include "error.h"')
    sample_buffer = "hDecoder->sample_buffer = faad_malloc(required_buffer_size);"
    substitute(source, "decoder", sample_buffer, sample_buffer + "\n"
               "            if (!hDecoder->sample_buffer) {\n"
               "                hDecoder->sample_buffer_size = 0;\n"
               "                hInfo->error = FAAD_ERROR_MEMORY;\n"
               "                return NULL;\n"
               "            }")

    specrec = source / "specrec.c"
    code, count = re.subn(
        r"^( +)(hDecoder->(?:time_out|fb_intermed)\[[^]]+\]) = [^\n]+faad_malloc[^\n]+;$",
        lambda match: match[0] + f"\n{match[1]}if (!{match[2]}) return FAAD_ERROR_MEMORY;",
        specrec.read_text(encoding="utf-8"), flags=re.MULTILINE)
    if count != 7:
        raise ValueError("specrec.c: unexpected number of channel allocations")
    specrec.write_text(code, encoding="utf-8")

    # Keep upstream's array sizes for metadata. Bound the raw data elements
    # that can allocate channel workspaces, even if they disagree with ADTS.
    syntax = source / "syntax.c"
    code = syntax.read_text(encoding="utf-8")
    bound = "if (channels+2 > MAX_CHANNELS)"
    if code.count(bound) != 2:
        raise ValueError("syntax.c: unexpected channel limits")
    first, single_channel, channel_pair = code.split(bound)
    syntax.write_text(first + "if (channels >= 2)" + single_channel
                      + "if (channels != 0)" + channel_pair, encoding="utf-8")

    sbr = "sbr_info *sbr = faad_malloc(sizeof(sbr_info));"
    substitute(source, "sbr_dec", sbr, sbr + "\n    if (!sbr) return NULL;")
    for kind, buffer, samples in (("qmfa", "x", 10), ("qmfs", "v", 20)):
        qmf = f"{kind}_info *{kind} = ({kind}_info*)faad_malloc(sizeof({kind}_info));"
        substitute(source, "sbr_qmf", qmf, qmf + f"\n    if (!{kind}) return NULL;")
        alloc = f"{kind}->{buffer} = (real_t*)faad_malloc(2 * channels * {samples} * sizeof(real_t));"
        substitute(source, "sbr_qmf", alloc, alloc
                   + f"\n    if (!{kind}->{buffer}) {{ faad_free({kind}); return NULL; }}")

    # SBR teardown also handles partially allocated state.
    substitute(source, "sbr_dec",
               "        if (sbr->qmfs[1] != NULL)\n        {\n"
               "            qmfa_end(sbr->qmfa[1]);\n            qmfs_end(sbr->qmfs[1]);\n        }",
               "        qmfa_end(sbr->qmfa[1]);\n        qmfs_end(sbr->qmfs[1]);")
    for channels in (1, 2):
        branch = f"        sbr->qmfs[{channels - 1}] = qmfs_init((downSampledSBR)?32:64);"
        if channels == 1:
            branch += "\n        sbr->qmfs[1] = NULL;"
        banks = " || ".join(f"!sbr->qmf{kind}[{ch}]" for ch in range(channels) for kind in ("a", "s"))
        following = "\n\n        for (j = 0; j < 5; j++)"
        substitute(source, "sbr_dec", branch + following, branch
                   + f"\n        if ({banks}) {{ sbrDecodeEnd(sbr); return NULL; }}" + following)
    for kind in ("G", "Q"):
        for ch in range(2):
            scratch = f"sbr->{kind}_temp_prev[{ch}][j]"
            alloc = scratch + " = faad_malloc(64*sizeof(real_t));"
            substitute(source, "sbr_dec", alloc, alloc
                       + f"\n            if (!{scratch}) {{ sbrDecodeEnd(sbr); return NULL; }}",
                       expected=2 - ch)


def configure_sbr(source):
    # Keep the fixed-point complex QMF. Disable the optional HE-AAC v2 PS layer.
    common = source / "common.h"
    code = common.read_text(encoding="utf-8")
    if code.count("# ifndef SBR_LOW_POWER") != 1:
        raise ValueError("common.h: unexpected SBR configuration")
    common.write_text(code.replace("# ifndef SBR_LOW_POWER", "# if 0 /* Parametric Stereo */"),
                      encoding="utf-8")

    # The SBR tables are short. Sort them locally without pulling libc qsort
    # into the ARM image, and keep the sorting path identical in native tests.
    path = source / "sbr_fbt.c"
    code = path.read_text(encoding="utf-8")
    for kind, count in (("int32", 4), ("uint8", 3)):
        old = r"static int " + kind + r"cmp\(const void \*a, const void \*b\)\n\{[^}]+\}"
        sort = f"""static void {kind}_sort({kind}_t *values, unsigned count)
{{
    for (unsigned i = 1; i < count; ++i)
    {{
        {kind}_t value = values[i];
        unsigned j = i;
        while (j > 0 && values[j - 1] > value)
        {{
            values[j] = values[j - 1];
            --j;
        }}
        values[j] = value;
    }}
}}"""
        code, declarations = re.subn(old, sort, code)
        call = r"qsort\((\w+), ([^,]+), sizeof\(\w+\[0\]\), " + kind + r"cmp\)"
        code, uses = re.subn(call, rf"{kind}_sort(\1, \2)", code)
        if declarations != 1 or uses != count:
            raise ValueError("sbr_fbt.c: unexpected SBR sort calls")
    path.write_text(code, encoding="utf-8")


def configure_sbr_bypass(source):
    structs = source / "structs.h"
    code = structs.read_text(encoding="utf-8")
    member = "    uint8_t sbr_alloced[MAX_SYNTAX_ELEMENTS];"
    if code.count(member) != 1:
        raise ValueError("structs.h: unexpected SBR decoder layout")
    structs.write_text(code.replace(member, member + "\n    int8_t nx_sbr_disabled;"), encoding="utf-8")

    enabled = "(hDecoder->sbr_present_flag == 1) || (hDecoder->forceUpSampling == 1)"
    for name in ("decoder", "specrec"):
        substitute(source, name, enabled, "!hDecoder->nx_sbr_disabled && (" + enabled + ")",
                   expected=1 if name == "decoder" else 6)
    expands = "((hDecoder->sbr_present_flag == 1)&&(!hDecoder->downSampledSBR)) || (hDecoder->forceUpSampling == 1)"
    substitute(source, "decoder", expands, "!hDecoder->nx_sbr_disabled && (" + expands + ")")
    init_expands = "((hDecoder->sbr_present_flag == 1)&&(!hDecoder->downSampledSBR)) || hDecoder->forceUpSampling == 1"
    substitute(source, "decoder", init_expands, "!hDecoder->nx_sbr_disabled && (" + init_expands + ")")
    substitute(source, "decoder", "if (*samplerate <= 24000 &&", "if (!hDecoder->nx_sbr_disabled && *samplerate <= 24000 &&")

    init = "NeAACDecHandle NeAACDecOpen(void)"
    substitute(source, "decoder", init, """void nx_faad_set_sbr(void *decoder, int enabled)
{
    NeAACDecStruct *hDecoder = decoder;
    if (hDecoder) hDecoder->nx_sbr_disabled = !enabled;
}

""" + init)
    fill = "            if (sbr_ele == INVALID_SBR_ELEMENT)\n                return 24;"
    substitute(source, "syntax", fill, """            if (hDecoder->nx_sbr_disabled)
            {
                while (count--) faad_flushbits(ld, 8);
                return 0;
            }
""" + fill)


def add_service_points(source):
    """Poll audio and inputs during the longer AAC decoding loops."""
    # Explicit initialization uses the polled memset. The compiler lowers
    # aggregate initializers directly to unpolled libc memory routines.
    for local in ("element sce", "ALIGN int16_t spec_data[1024]",
                  "ALIGN int16_t spec_data1[1024]", "ALIGN int16_t spec_data2[1024]",
                  "element cpe"):
        variable = local.split()[-1].split("[")[0]
        substitute(source, "syntax", local + " = {0};",
                   local + f";\n    memset(&{variable}, 0, sizeof {variable});",
                   expected=2 if variable in ("spec_data1", "spec_data2", "cpe") else 1)
    substitute(source, "filtbank", "ALIGN real_t transf_buf[2*1024] = {0};",
               "ALIGN real_t transf_buf[2*1024];\n    memset(transf_buf, 0, sizeof transf_buf);")
    stop_sample = "            overlap[i] = MUL_F(transf_buf[nlong+i],window_long[nlong-1-i]);"
    stop_loop = "        for (i = 0; i < nlong; i++)\n"
    substitute(source, "filtbank", stop_loop + stop_sample,
               stop_loop + "        {\n            if (!(i & 63)) nx_board_service();\n"
               + stop_sample + "\n        }")
    for name, hooks in {
        "cfft": (
            (r"for \(i = 0; i < ido; i\+\+\)", "i", 31),
            (r"for \(k = 0; k < l1; k\+\+\)", "k", 31),
        ),
        "mdct": ((r"for \(k = 0; k < N[48]; k(?:\+\+|\+=2)\)", "k", 31),),
        "filtbank": (
            (r"for \(i = 0; i < nlong; i\+=4\)", "i", 63),
            (r"for\(i = 0; i < nshort; i\+\+\)", "i", 15),
        ),
        "specrec": (
            (r"for \(sfb = 0; sfb < ics->num_swb; sfb\+\+\)", "sfb", 7),
            (r"for \(bin = 0; bin < width; bin \+= 4\)", "k", 63),
        ),
        "ms": ((r"for \(sfb = 0; sfb < ics->max_sfb; sfb\+\+\)", "sfb", 7),),
        "is": ((r"for \(sfb = 0; sfb < icsr->max_sfb; sfb\+\+\)", "sfb", 7),),
        "pns": ((r"for \(sfb = 0; sfb < ics_left->max_sfb; sfb\+\+\)", "sfb", 7),),
        "tns": ((r"for \(i = 0; i < size; i\+\+\)", "i", 15),),
        "syntax": ((r"for \(k = ics->sect_sfb_offset\[g\]\[ics->sect_start\[g\]\[i\]\];\s*"
                    r"k < ics->sect_sfb_offset\[g\]\[ics->sect_end\[g\]\[i\]\]; k \+= inc\)",
                    "p", 30),),
        "output": ((r"for\(i = 0; i < frame_len; i\+\+\)", "i", 63),),
        "sbr_qmf": ((r"for \(l = 0; l < sbr->numTimeSlotsRate; l\+\+\)", "l", 0),),
        "sbr_dec": (
            (r"for \(l = 0; l < sbr->numTimeSlotsRate; l\+\+\)", "l", 3),
            (r"for \(i = sbr->tHFGen; i < MAX_NTSRHFG; i\+\+\)", "i", 3),
        ),
        "sbr_hfgen": ((r"for \(x = 0; x < sbr->patchNoSubbands\[i\]; x\+\+\)", "x", 3),),
        "sbr_hfadj": (
            (r"for \(m = 0; m < sbr->M; m\+\+\)", "m", 3),
            (r"for \(p = 0; p < sbr->n\[sbr->f\[ch\]\[l\]\]; p\+\+\)", "p", 1),
            (r"for \(m = ml1; m < ml2; m\+\+\)", "m", 7),
        ),
    }.items():
        path = source / f"{name}.c"
        code = path.read_text(encoding="utf-8")
        for loop, counter, mask in hooks:
            call = f"if (!({counter} & {mask})) " if mask else ""
            code, count = re.subn(loop + r"\s*\{", lambda match: match[0]
                                  + "\n            " + call + "nx_board_service();", code)
            if not count:
                raise ValueError(f"{path.name}: missing FAAD2 board service point")
        path.write_text("extern void nx_board_service(void);\n" + code, encoding="utf-8")


def optimize_aac_pcm_output(source):
    """Reuse channel pointers for the common fixed-point mono/stereo output."""
    signature = """void* output_to_PCM(NeAACDecStruct *hDecoder,
                    real_t **input, void *sample_buffer, uint8_t channels,
                    uint16_t frame_len, uint8_t format)
{"""
    substitute(source, "output", signature, """static INLINE int16_t nx_faad_sample16(real_t value)
{
    const int32_t half = 1 << (REAL_BITS - 1);
    /* Match FAAD's signed half-step rounding. The clipping checks also
     * guarantee the subsequent addition cannot overflow an int32_t. */
    if (value >= REAL_CONST(32767) - half) return INT16_MAX;
    if (value <= REAL_CONST(-32768) + half) return INT16_MIN;
    return (int16_t)((value + (value < 0 ? -half : half)) >> REAL_BITS);
}

""" + signature + """
    /* LC and SBR frames use full 64-sample groups. For these lengths
     * the stereo loop keeps two samples per step and the same poll count. */
    if (format == FAAD_FMT_16BIT && frame_len && !(frame_len & 63) &&
        !hDecoder->downMatrix && (channels == 1 || channels == 2))
    {
        const real_t *left = input[hDecoder->internal_channel[0]];
        int16_t *out = sample_buffer;
        if (channels == 1)
        {
            for (unsigned i = 0; i < frame_len; ++i)
            {
                if (!(i & 63)) nx_board_service();
                out[i] = nx_faad_sample16(left[i]);
            }
        } else {
            const real_t *right = input[hDecoder->internal_channel[hDecoder->upMatrix == 1 ? 0 : 1]];
            for (unsigned i = 0; i < frame_len; ++i)
            {
                if (!(i & 31)) nx_board_service();
                out[2 * i] = nx_faad_sample16(left[i]);
                out[2 * i + 1] = nx_faad_sample16(right[i]);
            }
        }
        return sample_buffer;
    }
""")


def build(archive, output, cc, ar, host=False, board_service=False, headers=None):
    source_bytes = archive.read_bytes()
    if hashlib.sha256(source_bytes).hexdigest() != DIGEST:
        raise ValueError(f"{archive} does not match the pinned FAAD2 {VERSION} source")
    output.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="opennoxon-faad-", dir=output) as temp:
        stage = Path(temp)
        with tarfile.open(fileobj=io.BytesIO(source_bytes), mode="r:gz") as archive_file:
            archive_file.extractall(stage, filter="data")
        upstream = stage / f"faad2-{VERSION}"
        source = upstream / "libfaad"
        guard_allocations(source)
        configure_sbr(source)
        configure_sbr_bypass(source)
        if board_service:
            add_service_points(source)
            optimize_aac_pcm_output(source)

        header = (upstream / "include/faad.h.in").read_text(encoding="utf-8")
        (stage / "faad.h").write_text(header.replace("@VERSION@", VERSION), encoding="utf-8")
        (stage / "neaacdec.h").write_bytes((upstream / "include/neaacdec.h").read_bytes())
        flags = [
            "-O3", "-fno-strict-aliasing", "-ffunction-sections", "-fdata-sections",
            "-DNDEBUG", "-DFIXED_POINT", "-DLC_ONLY_DECODER",
            "-DHAVE_MEMCPY=1", "-DHAVE_STRING_H=1", "-DHAVE_STDINT_H=1",
            f'-DPACKAGE_VERSION="{VERSION}"', "-I", str(stage), "-I", str(source), "-I", str(ROOT),
        ]
        if not host:
            flags += ["--target=arm-none-eabi", "-mcpu=arm926ej-s", "-marm",
                      "-mfloat-abi=soft", "-ffreestanding", "-fno-builtin"]
            substitute(source, "huffman", "abs(sp[", "__builtin_abs(sp[", expected=2)
            if headers:
                flags += ["-isystem", str(headers)]
            else:
                flags += ["-I", str(ROOT / "arm_test")]
                (stage / "stdio.h").write_text(
                    "typedef struct nx_faad_file FILE;\nextern FILE *stderr;\n"
                    "int fprintf(FILE *, const char *, ...);\n", encoding="utf-8")
                (stage / "assert.h").write_text("#define assert(condition) ((void)0)\n",
                                                encoding="utf-8")
        objects = []
        for file in [ROOT / "faad_heap.c", *(source / f"{name}.c" for name in SOURCES)]:
            obj = stage / (file.stem + ".o")
            service_flags = []
            if board_service:
                if file.parent == ROOT:
                    service_flags.append("-DNX_FAAD_BOARD_SERVICE")
                else:
                    service_flags += ["-Dmemset=nx_faad_memset", "-Dmemcpy=nx_faad_memcpy"]
            subprocess.check_call([cc, *flags, *service_flags, "-c", str(file), "-o", str(obj)])
            objects.append(str(obj))
        subprocess.check_call([ar, "rcsD", str(stage / "libfaad.a"), *objects])
        for name in ("faad.h", "neaacdec.h", "libfaad.a"):
            (stage / name).replace(output / name)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     epilog=f"Pinned archive: {ARCHIVE_URL}")
    parser.add_argument("--archive", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--cc")
    parser.add_argument("--ar")
    parser.add_argument("--host", action="store_true", help="build for native tests")
    parser.add_argument("--headers", type=Path, help="optional ARM C library header directory")
    parser.add_argument("--board-service", action="store_true",
                        help="poll the board audio and IR while decoding")
    args = parser.parse_args()
    cc = args.cc or ("cc" if args.host else "clang-21")
    ar = args.ar or ("ar" if args.host else "llvm-ar-21")
    build(args.archive, args.output, cc, ar, args.host, args.board_service, args.headers)


if __name__ == "__main__":
    main()
