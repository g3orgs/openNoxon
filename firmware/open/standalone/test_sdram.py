#!/usr/bin/env python3
"""Run the standalone SDRAM initializer with ARM926 and register callbacks."""
from argparse import ArgumentParser
from pathlib import Path
import sys

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_MEM_READ, UC_MODE_ARM, UC_PROT_EXEC, UC_PROT_READ
from unicorn.arm_const import (
    UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_SP,
    UC_CPU_ARM_926,
)

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "platform"))
from test_probe import load_symbols


ENTRY = 0x40140080
SRAM = 0x04006000
RETURN = 0x04006FFC
SOC = 0xE0000000
RESET = 0xE0007000
MATRIX = 0xE0013000
MEMORY = 0xE001D000
BUSY_MASK = 0x00180000
MEM_SELECTION = 0x80053117

POWER_RESET = [(RESET + 0x20, 0x20000), (RESET + 0x24, 0x20000)]
ROUTING = [(MATRIX + 0x18, 0x03244404), (MATRIX + 0x28, 0x80040007),
           (MATRIX + 0x100, 0), (MATRIX + 0x104, 0)]
CLOCK_SWITCH = [(RESET + 0x18, 0x53D00), (RESET + 0x14, 0x32100),
                (RESET + 0x14, 0x32101)]
CONTROLLER_RESET = [(RESET + 0x20, 0x10000), (RESET + 0x24, 0x10000)]
MEMORY_START = [(0x0C, 0x40), (0x04, 0x91087C62), (0x04, 0x91107C62),
                (0x04, 0x91107C62), (0x04, 0x91187C62), (0x08, 0x00464000),
                (0x0C, 0x01000080), (0x00, 1)]
BUS_TIMINGS = [(0x20, 0x0A), (0x34, 0x05), (0x48, 0x06), (0x5C, 0x01),
               (0x70, 0x0B), (0x84, 0x00), (0x24, 0x1B), (0x38, 0x11),
               (0x4C, 0x11), (0x60, 0x03), (0x74, 0x1A), (0x88, 0x0A)]
MEMORY_CONFIG = [(MEMORY + offset, value) for offset, value in MEMORY_START + BUS_TIMINGS]


def run(image, initializer, clock, pll, *, silicon=0x17, stalled_command=0, corrupt_stage=False):
    vm = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    vm.ctl_set_cpu_model(UC_CPU_ARM_926)
    vm.reg_write(UC_ARM_REG_CPSR, 0xD3)
    vm.reg_write(UC_ARM_REG_LR, RETURN)
    vm.reg_write(UC_ARM_REG_SP, 0xDEADF000)
    vm.mem_map(ENTRY & ~4095, (len(image) + (ENTRY & 4095) + 4095) & ~4095,
               UC_PROT_READ | UC_PROT_EXEC)
    vm.mem_write(ENTRY, image)
    vm.mem_map(SRAM, 4096)
    registers = {SOC + 0x44: silicon, RESET + 0x14: clock, RESET + 0x18: pll,
                 MATRIX + 0x28: MEM_SELECTION, MATRIX + 0x100: 0x24, MATRIX + 0x104: 0x80}
    writes = []
    reads = 0
    commands = 0

    def read(_vm, offset, size, base):
        nonlocal reads
        assert size == 4
        address = base + offset
        value = registers[address]
        if address == MEMORY + 4:
            reads += 1
            if commands != stalled_command:
                registers[address] = value & ~BUSY_MASK
        return value

    def write(_vm, offset, size, value, base):
        nonlocal commands
        assert size == 4
        assert SRAM <= _vm.reg_read(UC_ARM_REG_PC) < SRAM + 4096
        address = base + offset
        writes.append((address, value))
        registers[address] = value
        if address == MEMORY + 4:
            commands += 1

    for base in (SOC, RESET, MATRIX, MEMORY):
        vm.mmio_map(base, 4096, read, base, write, base)
    if corrupt_stage:
        def corrupt(_vm, _access, address, _size, _value, _data):
            first = _vm.mem_read(address, 1)[0]
            _vm.mem_write(address, bytes([first ^ 1]))

        vm.hook_add(UC_HOOK_MEM_READ, corrupt, begin=SRAM + 4, end=SRAM + 7)
    vm.emu_start(initializer, RETURN, count=2_000_000)
    assert vm.reg_read(UC_ARM_REG_PC) == RETURN
    assert vm.reg_read(UC_ARM_REG_SP) == 0xDEADF000
    return vm.reg_read(UC_ARM_REG_R0), writes, reads


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--nm", default="llvm-nm-21")
    args = parser.parse_args()
    image = (args.build / "openNoxon.bin").read_bytes()
    symbols = load_symbols(args.nm, args.build / "openNoxon.elf")
    initializer = symbols["nx_early_sdram_init"]

    result, writes, reads = run(image, initializer, 0, 0)
    assert result == 1 and reads == 8
    assert writes == POWER_RESET + ROUTING + CLOCK_SWITCH + CONTROLLER_RESET + MEMORY_CONFIG

    result, writes, reads = run(image, initializer, 0x32101, 0x53D00)
    assert result == 1 and reads == 8
    assert writes == POWER_RESET + ROUTING + CONTROLLER_RESET + MEMORY_CONFIG

    for command in range(1, 5):
        result, writes, reads = run(image, initializer, 0x32101, 0x53D00, stalled_command=command)
        assert result == 0x10 + command and reads == 65536 + 2 * (command - 1)
        assert writes == POWER_RESET + ROUTING + CONTROLLER_RESET + MEMORY_CONFIG[:command + 1]

    assert run(image, initializer, 0x32101, 0) == (3, [], 0)
    assert run(image, initializer, 0x32101, 0x53D00, corrupt_stage=True) == (2, [], 0)
    assert run(image, initializer, 0, 0, silicon=0x18) == (0, [], 0)
    assert run(image, initializer, 0, 0, silicon=0x1E) == (0, [], 0)
    print("ARM926 SRAM-only DDR setup, clock handling, command handshake and timeout passed")


if __name__ == "__main__":
    main()
