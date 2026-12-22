"""Compile and run the actual response parser on Unicorn's ARM926."""

import argparse
from pathlib import Path
from struct import unpack
from subprocess import check_call, check_output
from tempfile import TemporaryDirectory

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_PROT_EXEC, UC_PROT_READ, UC_PROT_WRITE
from unicorn.arm_const import (
    UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1,
    UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP, UC_CPU_ARM_926,
)


SOURCE = Path(__file__).with_name("radio_http.c")
CODE = 0x10000
RETURN = 0x40000
STACK = 0x50000
CALLER = 0x60000
RESPONSE = CALLER
INPUT = CALLER + 0x1000
USED = CALLER + 0x2000


def build(args, folder):
    elfile = folder / "http.elf"
    obj = folder / "http.o"
    binary = folder / "http.bin"
    check_call([
        args.clang, "--target=arm-none-eabi", "-mcpu=arm926ej-s", "-marm", "-std=c11",
        "-Os", "-ffreestanding", "-fno-builtin", "-Wall", "-Wextra", "-Werror",
        "-c", str(SOURCE), "-o", str(obj),
    ])
    assert not check_output([args.nm, "--undefined-only", str(obj)]).strip()
    check_call([
        args.ld, "--no-undefined", f"-Ttext={CODE:#x}", "--entry=radio_http_init",
        str(obj), "-o", str(elfile),
    ])
    check_call([args.objcopy, "-O", "binary", str(elfile), str(binary)])
    symbols = {}
    for line in check_output([args.nm, str(elfile)]).decode("ascii").splitlines():
        address, symbol_type, name = line.split()
        if symbol_type == "T":
            symbols[name] = int(address, 16)
    return binary.read_bytes(), symbols


def simulate(binary, symbols):
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_926)
    code_size = (len(binary) + 0xfff) & ~0xfff
    assert CODE + code_size <= RETURN
    cpu.mem_map(CODE, code_size, UC_PROT_READ | UC_PROT_EXEC)
    cpu.mem_write(CODE, binary)
    cpu.mem_map(STACK, 0x1000, UC_PROT_READ | UC_PROT_WRITE)
    cpu.mem_map(CALLER, 0x3000, UC_PROT_READ | UC_PROT_WRITE)

    def call(symbol, *params):
        cpu.reg_write(UC_ARM_REG_CPSR, 0xD3)
        cpu.reg_write(UC_ARM_REG_SP, STACK + 0xff8)
        cpu.reg_write(UC_ARM_REG_LR, RETURN)
        for reg, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), params):
            cpu.reg_write(reg, value)
        cpu.emu_start(symbols[symbol], RETURN, count=100000)
        assert cpu.reg_read(UC_ARM_REG_PC) == RETURN
        return cpu.reg_read(UC_ARM_REG_R0)

    def receive(fragment):
        cpu.mem_write(INPUT, fragment)
        returned = call("radio_http_feed", RESPONSE, INPUT, len(fragment), USED)
        used, = unpack("<I", cpu.mem_read(USED, 4))
        return returned, used

    first = b"HTTP/1.1 200 OK\r\nContent-Type: au"
    second = b"dio/mpeg\r\n\r\n"
    mp3 = b"\xff\xfb\x90\x00"
    call("radio_http_init", RESPONSE)
    assert receive(first) == (0, len(first))
    assert receive(second + mp3) == (1, len(second))
    assert cpu.mem_read(INPUT + len(second), len(mp3)) == mp3
    assert unpack("<III", cpu.mem_read(RESPONSE, 12)) == (1, 0, 200)

    call("radio_http_init", RESPONSE)
    location = b"/live/audio?br=192"
    redirected = b"HTTP/1.0 302 Found\r\nLocation: " + location + b"\r\n\r\n"
    assert receive(redirected) == (2, len(redirected))
    assert unpack("<III", cpu.mem_read(RESPONSE, 12)) == (2, 0, 302)
    assert cpu.mem_read(RESPONSE + 12, len(location) + 1) == location + b"\x00"

    call("radio_http_init", RESPONSE)
    bad = b"ICY 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
    assert receive(bad)[0] == 3
    assert unpack("<III", cpu.mem_read(RESPONSE, 12)) == (3, 8, 200)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--clang", default="clang-21")
    parser.add_argument("--ld", default="ld.lld-21")
    parser.add_argument("--nm", default="llvm-nm-21")
    parser.add_argument("--objcopy", default="llvm-objcopy-21")
    args = parser.parse_args()
    with TemporaryDirectory(prefix="opennoxon-http-arm-") as folder:
        simulate(*build(args, Path(folder)))
    print("ARM926: fragmentiertes MP3, Redirect und Ablehnung von Chunked geprüft.")


if __name__ == "__main__":
    main()
