#!/usr/bin/env python3
"""Exercise DAC GPIO timing, cleanup and board matrix setup on ARM926."""

from argparse import ArgumentParser
from pathlib import Path

from test_boot import ENTRY, load_symbols
from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_ARM
from unicorn.arm_const import (
    UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
    UC_ARM_REG_SP, UC_CPU_ARM_926,
)


GPIO, UART = 0xFFFF0000, 0xE0002000
SILICON, CLOCK, MATRIX = 0xE0000000, 0xE0007000, 0xE0013000
DIRECTION, OUTPUT, SET, CLEAR = 0x400, 0x404, 0x408, 0x40C
RESET, MUTE, POWERED_UP = 0x10, 0x20, 0x2000
DAC_PINS = RESET | MUTE
TIMES = (0, 1, 10, 20, 50)


class Board:
    def __init__(self, mode, direction):
        self.mode = mode
        self.original_direction = self.direction = direction
        self.original_levels = self.levels = 0xF5B7D
        self.now = 0xFFFFFFFE
        self.release_at = None
        self.sample_times = []
        self.writes = []
        self.log = bytearray()

    def read_gpio(self, _vm, offset, width, _unused):
        assert width == 4
        if offset == DIRECTION:
            return self.direction
        assert offset == SET
        levels = self.levels
        if self.release_at is not None and self.writes[-1] != (CLEAR, RESET):
            elapsed = (self.now - self.release_at) & 0xFFFFFFFF
            self.sample_times.append(elapsed)
            if self.mode == "slow_reset" and elapsed < 20:
                levels &= ~RESET
            if self.mode == "mute_fault" and elapsed >= 10:
                levels |= MUTE
        return levels

    def write_gpio(self, _vm, offset, width, value, _unused):
        assert width == 4 and value in (RESET, MUTE, POWERED_UP)
        self.writes.append((offset, value))
        if offset == OUTPUT:
            if self.mode != "direction_fault" or value != RESET:
                self.direction &= ~value
        elif offset == CLEAR:
            assert value in (RESET, MUTE)
            if self.mode == "restore_fault" and self.release_at is not None and value == RESET:
                return
            self.levels &= ~value
        else:
            assert offset == SET
            assert value in (RESET, POWERED_UP)
            if value == RESET:
                assert not (self.direction | self.levels) & DAC_PINS
                assert self.release_at is None and self.levels & POWERED_UP
                self.release_at = self.now
                if self.mode == "reset_stalled":
                    return
            self.levels |= value

    def read_uart(self, _vm, offset, width, _unused):
        assert (offset, width) == (0x2C, 4)
        return 0

    def write_uart(self, _vm, offset, width, value, _unused):
        assert (offset, width) == (0x30, 4)
        assert self.writes[-1] == (CLEAR, RESET)
        assert not self.levels & MUTE
        self.log.append(value)

    def millis(self):
        if self.mode != "timer_stopped" or self.release_at is None:
            self.now = (self.now + 1) & 0xFFFFFFFF
        return self.now


def runtime(image, symbols):
    vm = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    vm.ctl_set_cpu_model(UC_CPU_ARM_926)
    vm.reg_write(UC_ARM_REG_CPSR, 0xD3)
    start = symbols["__runtime_start"]
    end = symbols["__stack_top"]
    vm.mem_map(start, end - start)
    offset = symbols["__runtime_load"] - ENTRY
    size = symbols["__runtime_end"] - start
    assert 0 < offset < len(image) and offset + size <= len(image)
    vm.mem_write(start, image[offset:offset + size])
    vm.reg_write(UC_ARM_REG_SP, end - 16)
    vm.reg_write(UC_ARM_REG_LR, end)
    return vm, end


def verify(image, symbols, mode, direction=0xFFFFF):
    model = Board(mode, direction)
    vm, end = runtime(image, symbols)
    vm.mmio_map(GPIO, 4096, model.read_gpio, None, model.write_gpio, None)
    vm.mmio_map(UART, 4096, model.read_uart, None, model.write_uart, None)

    def stub(name, function):
        def hook(cpu, _address, _width, _unused):
            cpu.reg_write(UC_ARM_REG_R0, function())
            cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

        address = symbols[name]
        vm.hook_add(UC_HOOK_CODE, hook, begin=address, end=address)

    stub("nx_board_clock_init", lambda: int(mode != "timer_unavailable"))
    stub("nx_board_millis", model.millis)
    vm.emu_start(symbols["nx_av_gpio_test"], end, count=15_000_000)
    assert vm.reg_read(UC_ARM_REG_PC) == end
    assert vm.reg_read(UC_ARM_REG_R0) == int(mode in ("ready", "slow_reset"))

    unchanged = ~(DAC_PINS | POWERED_UP)
    assert model.direction & unchanged == model.original_direction & unchanged
    assert model.levels & unchanged == model.original_levels & unchanged
    assert model.levels & POWERED_UP and not model.levels & MUTE
    assert bool(model.levels & RESET) == (mode == "restore_fault")
    assert model.writes[:3] == [(CLEAR, MUTE), (OUTPUT, MUTE), (CLEAR, MUTE)]
    assert model.writes[-3:] == [(CLEAR, RESET), (OUTPUT, RESET), (CLEAR, RESET)]
    assert b"DAC GPIO before dir=" in model.log and b"DAC GPIO restored dir=" in model.log
    assert [time for time in TIMES if f"DAC GPIO {time}ms dir=".encode() in model.log] == model.sample_times

    if mode == "slow_reset":
        assert b"DAC GPIO 10ms dir=000fdfcf pins=000f7b4d\r\n" in model.log
        assert b"DAC GPIO 20ms dir=000fdfcf pins=000f7b5d\r\n" in model.log
    if mode in ("ready", "slow_reset", "reset_stalled", "restore_fault"):
        assert model.sample_times == list(TIMES)
    elif mode == "mute_fault":
        assert model.sample_times == [0, 1, 10]
        assert b"direction or mute changed" in model.log
    elif mode == "timer_stopped":
        assert model.sample_times == [0] and b"timer stopped during pulse" in model.log
    else:
        assert model.release_at is None
    if mode == "reset_stalled":
        assert b"reset release did not read high" in model.log
    if mode == "restore_fault":
        assert b"restore readback failed" in model.log


def verify_matrix(image, symbols, mode):
    av_selectors = (0, 4, 8, 12)
    snapshot = av_selectors + (0x10, 0x14, 0x18, 0x1C, 0x2C, 0x30)
    original = {offset: 0xABCDFFFF for offset in snapshot}
    original[0x18] = 0x03244404
    registers = original.copy()
    events = []
    log = bytearray()
    vm, end = runtime(image, symbols)

    def read(_vm, offset, width, base):
        assert width == 4
        events.append(("read", base, offset))
        if base == MATRIX:
            return registers[offset]
        if base == GPIO:
            assert offset in (DIRECTION, SET)
            if mode == "gpio_input" and offset == DIRECTION:
                return RESET
            if mode == "gpio_high" and offset == SET:
                return MUTE
            return 0
        if base == SILICON:
            assert offset == 0x44
            return 0x16 if mode == "silicon" else 0x17
        if base == CLOCK:
            assert offset in (0x14, 0x18)
            if offset == 0x14:
                return 0x32101
            return 0 if mode == "clock" else 0x53D00
        assert base == UART and offset == 0x2C
        return 0

    def write(_vm, offset, width, value, base):
        assert width == 4
        if base == MATRIX:
            assert offset in snapshot and offset != 0x18
            events.append(("write", base, offset, value))
            if mode != "stuck_selector" or offset != 8:
                registers[offset] = value
        else:
            assert base == UART and offset == 0x30
            log.append(value)

    for base in (SILICON, CLOCK, MATRIX, GPIO, UART):
        vm.mmio_map(base, 4096, read, base, write, base)
    vm.emu_start(symbols["nx_av_matrix_prepare"], end, count=200000)
    assert vm.reg_read(UC_ARM_REG_PC) == end
    assert vm.reg_read(UC_ARM_REG_R0) == int(mode == "ready")
    matrix = [event for event in events if event[1] == MATRIX]
    if mode not in ("ready", "stuck_selector"):
        assert not matrix and registers == original
        assert b"DAC MATRIX requires" in log or b"DAC MATRIX unsupported" in log
        return

    first_matrix = events.index(matrix[0])
    assert [(kind, base, offset) for kind, base, offset in events[:first_matrix]] == [
        ("read", SILICON, 0x44), ("read", CLOCK, 0x14), ("read", CLOCK, 0x18),
        ("read", GPIO, DIRECTION), ("read", GPIO, SET),
    ]
    expected = [("read", MATRIX, offset) for offset in snapshot]
    final_av = (0, 0x13, 0x20, 0x30)
    for offset, final in zip(av_selectors, final_av):
        low_write = (original[offset] & ~0x0F) | (final & 0x0F)
        old_upper = original[offset] if mode == "stuck_selector" and offset == 8 else low_write
        high_write = (old_upper & ~0xF0) | (final & 0xF0)
        expected.extend((('write', MATRIX, offset, low_write), ('read', MATRIX, offset),
                         ('write', MATRIX, offset, high_write)))
    expected.extend(("write", MATRIX, offset, value) for offset, value in (
        (0x10, 0xABCDFFFE), (0x14, 0xABCDF000), (0x1C, 0xABCDFFFE), (0x2C, 0), (0x30, 0),
    ))
    expected.extend(("read", MATRIX, offset) for offset in snapshot)
    assert matrix[:len(expected)] == expected
    assert b"DAC MATRIX GpioSel before=03244404 after=03244404\r\n" in log
    if mode == "ready":
        assert matrix == expected and b"DAC MATRIX prepared\r\n" in log
        assert (registers[4], registers[8], registers[12]) == (0xABCDFF13, 0xABCDFF20, 0xABCDFF30)
    else:
        assert registers == original and b"DAC MATRIX failed" in log
    assert registers[0x18] == original[0x18]


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--nm", default="llvm-nm-21")
    args = parser.parse_args()
    symbols = load_symbols(args.nm, args.build / "openNoxon.elf")
    image = (args.build / "openNoxon.bin").read_bytes()
    for mode in ("ready", "slow_reset", "reset_stalled", "restore_fault", "mute_fault",
                 "direction_fault", "timer_unavailable", "timer_stopped"):
        verify(image, symbols, mode)
    verify(image, symbols, "ready", direction=0xF44C2)
    for mode in ("ready", "stuck_selector", "silicon", "clock", "gpio_input", "gpio_high"):
        verify_matrix(image, symbols, mode)
    print("Standalone ARM926 DAC GPIO timing, cleanup and matrix setup passed.")


if __name__ == "__main__":
    main()
