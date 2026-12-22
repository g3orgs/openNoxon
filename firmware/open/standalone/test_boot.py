#!/usr/bin/env python3
"""Run the linked standalone application at the loader's NOR entry in Unicorn."""
from argparse import ArgumentParser
from collections import deque
from pathlib import Path
import sys

from unicorn import (Uc, UC_ARCH_ARM, UC_HOOK_MEM_READ, UC_MODE_ARM, UC_PROT_EXEC,
                     UC_PROT_READ, UC_PROT_WRITE)
from unicorn.arm_const import UC_ARM_REG_CPSR, UC_ARM_REG_SP, UC_CPU_ARM_926

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "platform"))
from test_probe import load_symbols

UART = 0xE0002000
ENTRY = 0x40140080
SDRAM = 0x60008000


def execute(image, symbols, mode, *, corrupt_copy=False):
    vm = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    vm.ctl_set_cpu_model(UC_CPU_ARM_926)
    vm.reg_write(UC_ARM_REG_CPSR, mode)
    vm.reg_write(UC_ARM_REG_SP, 0xDEADF000)
    end = (ENTRY + len(image) + 4095) & ~4095
    vm.mem_map(ENTRY & ~4095, end - (ENTRY & ~4095), UC_PROT_READ | UC_PROT_EXEC)
    vm.mem_write(ENTRY, image)
    vm.mem_map(SDRAM, symbols["__stack_top"] - SDRAM, UC_PROT_READ | UC_PROT_WRITE | UC_PROT_EXEC)
    vm.mem_write(SDRAM, b"\xa5" * (symbols["__bss_end"] - SDRAM))
    sent = bytearray()
    incoming = deque()
    training = "nx_sdram_train" in symbols
    board = "nx_board_lcd_init" in symbols or "nx_macb_start" in symbols
    if training:
        vm.mem_map(0x04003000, 0x4000)
        vm.mem_map(0x70007000, 0x1000)
        for page in (0xE0000000, 0xE0007000, 0xE0013000, 0xE001D000):
            vm.mem_map(page, 4096)
        vm.mem_write(0xE0000044, b"\x17")

        def controller(vm, _access, address, size, _value, _data):
            command = int.from_bytes(vm.mem_read(address, size), "little")
            vm.mem_write(address, (command & ~0x180000).to_bytes(size, "little"))

        def inject(vm, _access, address, size, _value, _data):
            if not any(vm.mem_read(0xE0007030, 4)):
                assert vm.mem_read(address, size) == bytes.fromhex("c3a55a3c")
                vm.mem_write(address, bytes.fromhex("5a3cc3a5"))

        vm.hook_add(UC_HOOK_MEM_READ, controller, begin=0xE001D004, end=0xE001D007)
        vm.hook_add(UC_HOOK_MEM_READ, inject, begin=SDRAM, end=SDRAM + 3)
    if corrupt_copy:
        def corrupt(vm, _access, address, size, _value, _data):
            previous = vm.mem_read(address, size)
            vm.mem_write(address, bytes([previous[0] ^ 1]))

        vm.hook_add(UC_HOOK_MEM_READ, corrupt, begin=SDRAM + 64, end=SDRAM + 67)

    def read(_vm, offset, size, _data):
        assert size == 4
        if offset == 0x2c:
            return 8 if incoming else 10
        assert offset == 0x30
        return incoming.popleft()

    def write(_vm, offset, size, value, _data):
        if training and offset == 0x18:
            assert size == 4 and value == 40
            return
        assert (offset, size) == (0x30, 4)
        sent.append(value)
        if board and sent.endswith(b"SDRAM runtime\r\n"):
            # Board-specific devices have dedicated peripheral models.
            _vm.emu_stop()
        if sent.endswith(b"GUI ready\r\n"):
            incoming.append(ord("?"))
        if sent.endswith(b"Einstellungen"):
            _vm.emu_stop()

    vm.mmio_map(UART, 4096, read, None, write, None)
    vm.emu_start(ENTRY, symbols["nx_halt"], count=4_000_000)
    if mode == 0x10:
        assert not sent and vm.mem_read(SDRAM, 32) == b"\xa5" * 32
        return
    assert vm.reg_read(UC_ARM_REG_CPSR) & 0xFF == 0xD3
    if training:
        assert b"before tgSDDel=0x00000000 read=0xa5c33c5a" in sent, sent
        assert b"window [first,end) 0x00000040" in sent, sent
        assert b"after tgSDDel=0x0000011e read=0x3c5aa5c3" in sent, sent
    if corrupt_copy:
        assert b"SDRAM verify failed" in sent and b"image copied" not in sent, sent
        return
    assert SDRAM <= vm.reg_read(UC_ARM_REG_SP) <= symbols["__stack_top"]
    expected = (b"NOR entry\r\n", b"SDRAM writable\r\n", b"image copied\r\n", b"SDRAM runtime\r\n")
    offsets = [sent.find(marker) for marker in expected]
    assert offsets[0] >= 0 and offsets == sorted(set(offsets)), sent
    if not board:
        assert b"Internetradio" in sent and b"Einstellungen" in sent, sent
    assert symbols["nx_standalone_main"] >= SDRAM


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--nm", default="llvm-nm-21")
    args = parser.parse_args()
    image = (args.build / "openNoxon.bin").read_bytes()
    symbols = load_symbols(args.nm, args.build / "openNoxon.elf")
    assert symbols["_start"] == ENTRY
    for mode in (0x13, 0x1F, 0x10):
        execute(image, symbols, mode)
    execute(image, symbols, 0x13, corrupt_copy=True)
    endpoint = "board runtime" if "nx_board_lcd_init" in symbols or "nx_macb_start" in symbols else "GUI via UART"
    print(f"ARM926 NOR handoff, SDRAM copy, corruption rejection, stack and {endpoint} passed")


if __name__ == "__main__":
    main()
