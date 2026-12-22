"""Verify the standalone decoder with synthetic stereo MP3 and FFmpeg PCM."""

import argparse
from array import array
import ctypes
from pathlib import Path
import statistics
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory


ROOT = Path(__file__).resolve().parent
SOURCE = ROOT / "noxon_mp3.c"
PCM_CAPACITY = 2304
CONTEXT_CAPACITY = 8192
MORE, PCM, SKIP, END, INVALID = range(5)


class Frame(ctypes.Structure):
    _fields_ = [
        ("consumed", ctypes.c_size_t),
        ("samples_per_channel", ctypes.c_uint),
        ("channels", ctypes.c_uint),
        ("sample_rate", ctypes.c_uint),
        ("bitrate_kbps", ctypes.c_uint),
    ]


def generate(rate=44100, channels=2, kbps=192):
    command = [
        "ffmpeg", "-nostdin", "-v", "error", "-f", "lavfi", "-i",
        f"sine=frequency=375:sample_rate={rate}:duration=0.28",
    ]
    if channels == 2:
        command.extend([
            "-f", "lavfi", "-i", f"sine=frequency=715:sample_rate={rate}:duration=0.28",
            "-filter_complex", "[0:a][1:a]amerge=inputs=2",
        ])
    command.extend([
        "-c:a", "libmp3lame", "-b:a", f"{kbps}k", "-write_xing", "0",
        "-id3v2_version", "0", "-f", "mp3", "pipe:1",
    ])
    return subprocess.check_output(command)


def reference(stream):
    return subprocess.run([
        "ffmpeg", "-nostdin", "-v", "error", "-i", "pipe:0",
        "-f", "s16le", "-acodec", "pcm_s16le", "pipe:1",
    ], input=stream, stdout=subprocess.PIPE, check=True).stdout


def build_native(compiler, folder):
    layout = folder / "test_layout.c"
    layout.write_text(
        '#include "noxon_mp3.h"\n'
        f'_Static_assert(sizeof(struct noxon_mp3) <= {CONTEXT_CAPACITY}, "test buffer too small");\n'
    )
    target = folder / "mp3.so"
    subprocess.check_call([
        compiler, "-std=c11", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-Werror",
        "-shared", "-fPIC", "-I", str(ROOT), str(SOURCE), str(layout), "-o", str(target),
    ])
    dll = ctypes.CDLL(target)
    ptr = ctypes.c_void_p
    size = ctypes.c_size_t
    dll.noxon_mp3_init.argtypes = (ptr,)
    dll.noxon_mp3_init.restype = None
    dll.noxon_mp3_decode.argtypes = (
        ptr, ctypes.c_char_p, size, ctypes.c_int, ptr, size, ctypes.POINTER(Frame),
    )
    dll.noxon_mp3_decode.restype = ctypes.c_int

    def reset():
        state = (ctypes.c_uint64 * (CONTEXT_CAPACITY // 8))()
        dll.noxon_mp3_init(state)
        samples = (ctypes.c_int16 * PCM_CAPACITY)()

        def decode(data, eof, capacity=PCM_CAPACITY):
            frame = Frame()
            status = dll.noxon_mp3_decode(state, data, len(data), eof, samples, capacity, frame)
            info = tuple(getattr(frame, name) for name, _ in Frame._fields_)
            return status, info, ctypes.string_at(samples, 2 * info[1] * info[2])

        return decode

    return reset


def build_arm(args, folder):
    from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_ARM
    from unicorn import UC_PROT_EXEC, UC_PROT_READ, UC_PROT_WRITE
    from unicorn.arm_const import (
        UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1,
        UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP, UC_CPU_ARM_926,
    )

    flags = [
        "--target=arm-none-eabi", "-mcpu=arm926ej-s", "-marm", "-mfloat-abi=soft",
        "-ffreestanding", "-fno-builtin", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
        "-I", str(ROOT / "arm_test"),
    ]
    libraries = []
    if args.arm_libmad:
        flags.extend(["-DNOXON_MP3_LIBMAD", "-I", str(args.arm_libmad)])
        libraries.append(str(args.arm_libmad / "libmad.a"))
    code = 0x10000
    return_to = 0x60000
    stack_base = 0x70000
    stack_end = 0x78000
    context = 0x80000
    input_addr = 0x88000
    pcm_addr = 0x8c000
    frame_addr = 0x8e000
    objects = []
    for source in (SOURCE, ROOT / "arm_test/memory.c"):
        obj = folder / (source.stem + ".o")
        subprocess.check_call([args.clang, *flags, "-fstack-usage", "-c", str(source), "-o", str(obj)])
        objects.append(obj)
    elfile = folder / "decoder.elf"
    raw = folder / "decoder.bin"
    subprocess.check_call([
        args.ld, "--no-undefined", "--gc-sections", "--undefined=noxon_mp3_decode",
        "--entry=noxon_mp3_init", f"-Ttext={code:#x}",
        *(str(path) for path in objects), *libraries, str(args.arm_libgcc), "-o", str(elfile),
    ])
    subprocess.check_call([args.objcopy, "-O", "binary", str(elfile), str(raw)])
    symbols = {}
    for line in subprocess.check_output([args.nm, str(elfile)]).decode("ascii").splitlines():
        address, symbol_type, name = line.split()
        if symbol_type == "T":
            symbols[name] = int(address, 16)

    image = raw.read_bytes()
    size = (len(image) + 0xfff) & ~0xfff
    assert code + size < return_to
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_926)
    cpu.mem_map(code, size, UC_PROT_READ | UC_PROT_EXEC)
    cpu.mem_write(code, image)
    cpu.mem_map(stack_base, stack_end - stack_base, UC_PROT_READ | UC_PROT_WRITE)
    cpu.mem_map(context, 0xf000, UC_PROT_READ | UC_PROT_WRITE)
    instructions = 0
    counts = []

    def instruction(_, address, size, data):
        nonlocal instructions
        instructions += 1

    cpu.hook_add(UC_HOOK_CODE, instruction)

    def call(symbol, *parameters):
        nonlocal instructions
        instructions = 0
        sp = stack_end - 16
        cpu.reg_write(UC_ARM_REG_CPSR, 0xd3)
        cpu.reg_write(UC_ARM_REG_SP, sp)
        cpu.reg_write(UC_ARM_REG_LR, return_to)
        regs = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
        for reg, value in zip(regs, parameters):
            cpu.reg_write(reg, value)
        extra = parameters[len(regs):]
        if extra:
            cpu.mem_write(sp, struct.pack(f"<{len(extra)}I", *extra))
        cpu.emu_start(symbols[symbol], return_to, count=10_000_000)
        assert cpu.reg_read(UC_ARM_REG_PC) == return_to
        return cpu.reg_read(UC_ARM_REG_R0)

    def reset():
        call("noxon_mp3_init", context)

        def decode(data, eof):
            cpu.mem_write(input_addr, data)
            result = call("noxon_mp3_decode", context, input_addr, len(data), eof,
                          pcm_addr, PCM_CAPACITY, frame_addr)
            info = struct.unpack("<5I", cpu.mem_read(frame_addr, 20))
            samples = bytes(cpu.mem_read(pcm_addr, info[1] * info[2] * 2))
            if result == PCM:
                counts.append(instructions)
            return result, info, samples

        return decode

    return reset, counts


def decode_all(decode, stream, chunk_size, rate=44100, channel_count=2, bitrate=192):
    pending = b""
    audio = bytearray()
    playback = 0
    skipped = 0

    def drain(eof):
        nonlocal pending, skipped, playback
        while pending or eof:
            state, frame, samples = decode(pending, eof)
            count, samples_per_channel, channels, hz, kbps = frame
            if state == MORE:
                assert not eof and count == 0
                break
            if state == END:
                assert eof and not pending and count == 0
                break
            assert 0 < count <= len(pending)
            pending = pending[count:]
            if state == PCM:
                assert (samples_per_channel, channels, hz, kbps) == (
                    1152, channel_count, rate, bitrate,
                )
                assert len(samples) == 2 * samples_per_channel * channels
                audio.extend(samples)
                playback += 1
            else:
                assert state == SKIP and not samples
                skipped += count

    for index in range(0, len(stream), chunk_size):
        pending += stream[index:index + chunk_size]
        drain(False)
    drain(True)
    assert playback >= 8 and any(audio)
    return bytes(audio), playback, skipped


def max_sample_error(first, second):
    assert len(first) == len(second)
    a = array("h", first)
    b = array("h", second)
    if sys.byteorder == "big":
        a.byteswap()
        b.byteswap()
    return max(abs(x - y) for x, y in zip(a, b))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--cc", default="cc")
    p.add_argument("--clang", default="clang-21")
    p.add_argument("--ld", default="ld.lld-21")
    p.add_argument("--nm", default="llvm-nm-21")
    p.add_argument("--objcopy", default="llvm-objcopy-21")
    p.add_argument("--arm-libgcc", type=Path)
    p.add_argument("--arm-libmad", type=Path, help="directory produced by build_libmad.py")
    args = p.parse_args()
    if args.arm_libmad and not args.arm_libgcc:
        p.error("--arm-libmad requires --arm-libgcc")
    encoded = generate()
    ffmpeg_pcm = reference(encoded)
    with TemporaryDirectory(prefix="opennoxon-mp3-") as path:
        folder = Path(path)
        native = build_native(args.cc, folder)
        assert native()(encoded, 0, capacity=PCM_CAPACITY - 1)[:2] == (INVALID, (0,) * 5)
        assert native()(encoded[:3], 0)[:2] == (MORE, (0,) * 5)
        sound, frames, skipped = decode_all(native(), encoded, len(encoded))
        assert not skipped
        fragments = decode_all(native(), b"prefix" + encoded + b"END", 97)
        assert fragments == (sound, frames, 9)
        delta = max_sample_error(sound, ffmpeg_pcm)
        assert delta <= 4, delta
        print(f"Native: {frames} frames, 44.1 kHz stereo / 192 kbit/s, delta to FFmpeg <= {delta} PCM units")

        for rate, channels, kbps in ((32000, 1, 64), (48000, 2, 128)):
            variant = generate(rate, channels, kbps)
            samples, count, skipped = decode_all(native(), variant, 97, rate, channels, kbps)
            delta = max_sample_error(samples, reference(variant))
            assert not skipped and delta <= 4
            print(f"Native: {count} frames, {rate} Hz / {channels} channel(s), delta to FFmpeg <= {delta}")

        if args.arm_libgcc is not None:
            arm, counts = build_arm(args, folder)
            arm_audio, arm_frames, skipped = decode_all(arm(), encoded, 97 if args.arm_libmad else 613)
            assert arm_frames == frames and not skipped
            delta = max_sample_error(sound, arm_audio)
            assert delta <= 4, delta
            print(f"ARM926: {frames} frames, delta to native <= {delta} PCM units")
            print(f"ARM926 instructions per frame: min {min(counts)}, median "
                  f"{int(statistics.median(counts))}, max {max(counts)}")
            if args.arm_libmad:
                # The comparison counts decode and S16 conversion. Leave
                # ample CPU time for packet processing and the UI.
                assert max(counts) < 1_000_000, max(counts)
                for rate, channels, kbps in ((32000, 1, 64), (48000, 2, 128)):
                    variant = generate(rate, channels, kbps)
                    samples, _, skipped = decode_all(arm(), variant, 97, rate, channels, kbps)
                    delta = max_sample_error(samples, reference(variant))
                    assert not skipped and delta <= 4, delta
                    print(f"ARM926 libmad: {rate} Hz / {channels} channel(s), delta to FFmpeg <= {delta}")


if __name__ == "__main__":
    main()
