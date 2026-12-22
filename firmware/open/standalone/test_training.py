#!/usr/bin/env python3
"""Check the NOR SDRAM timing sweep against an ARM926 bus model."""
from argparse import ArgumentParser
from pathlib import Path
import sys

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_PROT_EXEC, UC_PROT_READ
from unicorn.arm_const import (
    UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1,
    UC_ARM_REG_SP, UC_CPU_ARM_926,
)

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "platform"))
from test_probe import load_symbols


ENTRY = 0x40140080
SRAM = 0x04003000
STACK = 0x04004000
RETURN = SRAM
TAP_PAGE = 0xE0007000
TAP_OFFSET = 0x30
SCRATCH = 0x70007000
SCRATCH_BYTES = 0x4F0
SCAN = [0x100] + list(range(0x100, 0x140))


class Bus:
    def __init__(self, windows, fault_width, retest_fault_width):
        self.windows = windows
        self.fault_width = fault_width
        self.retest_fault_width = retest_fault_width
        self.scratch = bytearray(SCRATCH_BYTES)
        self.taps = []
        self.retest_reads = set()

    def read_tap(self, _vm, offset, size, _data):
        assert (offset, size) == (TAP_OFFSET, 4)
        return self.taps[-1] if self.taps else 0

    def write_tap(self, _vm, offset, size, value, _data):
        assert (offset, size) == (TAP_OFFSET, 4)
        assert 0x100 <= value < 0x140
        self.taps.append(value)

    def read_scratch(self, _vm, offset, size, _data):
        assert self.taps and size in (1, 2, 4)
        assert offset % size == 0 and 0 <= offset <= SCRATCH_BYTES - size
        value = int.from_bytes(self.scratch[offset:offset + size], "little")
        tap = self.taps[-1] - 0x100
        outside = all(not (begin <= tap < end) for begin, end in self.windows)
        retest = len(self.taps) > len(SCAN)
        if retest:
            self.retest_reads.add(size)
        fails = ((outside and self.fault_width == size) or
                 (retest and self.retest_fault_width == size))
        if not fails:
            return value
        if size == 4:
            # The physical 09:15 first-word read showed this halfword order.
            return ((value & 0xFFFF) << 16) | (value >> 16)
        return value ^ (1 << (size * 8 - 1))

    def write_scratch(self, _vm, offset, size, value, _data):
        assert self.taps and size in (1, 2, 4)
        assert offset % size == 0 and 0 <= offset <= SCRATCH_BYTES - size
        self.scratch[offset:offset + size] = value.to_bytes(size, "little")


def run(image, train, windows, fault_width=4, retest_fault_width=0):
    vm = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    vm.ctl_set_cpu_model(UC_CPU_ARM_926)
    vm.reg_write(UC_ARM_REG_CPSR, 0xD3)
    vm.reg_write(UC_ARM_REG_LR, RETURN)
    vm.reg_write(UC_ARM_REG_SP, STACK)
    vm.mem_map(ENTRY & ~4095, (len(image) + (ENTRY & 4095) + 4095) & ~4095,
               UC_PROT_READ | UC_PROT_EXEC)
    vm.mem_write(ENTRY, image)
    vm.mem_map(SRAM, 4096)
    bus = Bus(windows, fault_width, retest_fault_width)
    vm.mmio_map(TAP_PAGE, 4096, bus.read_tap, None, bus.write_tap, None)
    vm.mmio_map(SCRATCH, 4096, bus.read_scratch, None, bus.write_scratch, None)
    vm.emu_start(train, RETURN, count=3_000_000)
    assert vm.reg_read(UC_ARM_REG_PC) == RETURN, "training did not return"
    assert vm.reg_read(UC_ARM_REG_SP) == STACK, "training did not restore the internal stack"
    return vm.reg_read(UC_ARM_REG_R0), vm.reg_read(UC_ARM_REG_R1), bus


def check(image, train, title, windows, choice, *, fault_width=4, retest_fault_width=0,
          winning_window=None):
    result, window, bus = run(image, train, windows, fault_width, retest_fault_width)
    expected = 0 if choice is None else 0x100 | choice
    expected_writes = SCAN if choice is None else SCAN + [expected]
    if choice is not None:
        winning_window = next((begin, end) for begin, end in windows if begin <= choice < end)
    expected_window = 0
    if winning_window:
        begin, end = winning_window
        expected_window = (begin << 16) | end
    assert bus.taps == expected_writes, (title, bus.taps)
    assert result == (0 if retest_fault_width else expected), (title, hex(result))
    assert window == expected_window, (title, hex(window), hex(expected_window))
    if expected and not retest_fault_width:
        assert bus.retest_reads == {1, 2, 4}, (title, bus.retest_reads)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--nm", default="llvm-nm-21")
    args = parser.parse_args()
    image = (args.build / "openNoxon.bin").read_bytes()
    symbols = load_symbols(args.nm, args.build / "openNoxon.elf")
    train = symbols["nx_sdram_train"]
    assert ENTRY <= train < ENTRY + len(image) and train % 4 == 0

    check(image, train, "swapped halfwords", [(9, 30)], 18)
    check(image, train, "NOXON V1.4 09:42 cold boot", [(15, 47)], 29)
    check(image, train, "16-bit-only errors", [(12, 35)], 22, fault_width=2)
    check(image, train, "8-bit-only errors", [(37, 59)], 45, fault_width=1)
    check(image, train, "trailing window", [(41, 64)], 49)
    check(image, train, "all taps good", [(0, 64)], 30)
    check(image, train, "first window wins score tie", [(4, 16), (30, 45)], 9)
    check(image, train, "minimum accepted score", [(0, 5)], 2)
    check(image, train, "too narrow", [(0, 4)], None, winning_window=(0, 4))
    check(image, train, "all taps bad", [], None)
    check(image, train, "retest fails", [(9, 30)], 18, retest_fault_width=4)
    print("ARM926 SDRAM training: 64 taps, mixed access widths, score and retest passed")


if __name__ == "__main__":
    main()
