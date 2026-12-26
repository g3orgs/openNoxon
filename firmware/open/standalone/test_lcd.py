#!/usr/bin/env python3
"""Verify the standalone SPI0 LCD transport with an ARM926 register model."""

from argparse import ArgumentParser
from pathlib import Path
from runpy import run_path
from struct import unpack

from test_boot import ENTRY, load_symbols
from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_ARM
from unicorn.arm_const import (
    UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
    UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_SP, UC_CPU_ARM_926,
)


SPI, RESET, MATRIX, GPIO = 0xE0003000, 0xE0007000, 0xE0013000, 0xFFFF0000
SPI_SELECT, ROUTE = 0x24, 0x100
LCD_SELECT, TX_FULL, RX_EMPTY, POLL_LIMIT = 3, 8, 16, 1024
ON, DIM = 1 << 9, 1 << 15
RETURN, FRAME = 0x60200000, 0x601FF000
INIT_COMMANDS = bytes.fromhex("2f f8 00 a3 26 81 2b c8 a0 7f af")


class LCD:
    def __init__(self, mode):
        self.mode = mode
        self.instructions = 0
        self.last_reset = None
        self.select = 0x80000005
        self.control = 0 if mode == "ready" else 0x20FE
        self.enabled = False
        self.route = 0
        self.pending = False
        self.a0 = False
        self.stale = 2 if mode == "ready" else 0
        self.before_tx = 0
        self.after_tx = 0
        self.received = 0
        self.sent = []
        self.gpio = []
        self.light = ON | DIM  # Verify that initialization clears both pins.
        self.gpio_reads = []
        self.setup = []

    def tick(self, _vm, _address, _size, _data):
        self.instructions += 1

    def write_reset(self, _vm, offset, width, value, _data):
        assert width == 4 and not self.route
        if self.last_reset is not None:
            assert self.instructions - self.last_reset >= 100
        self.last_reset = self.instructions
        self.setup.append((RESET + offset, value))

    def read_spi(self, _vm, offset, width, _data):
        if offset == 0:
            assert width == 4 and self.instructions - self.last_reset >= 100
            return self.control
        assert self.enabled
        if offset == 4:
            assert width == 4
            if self.pending:
                self.after_tx += 1
                return RX_EMPTY if self.mode == "no_rx" or self.after_tx < 3 else 0
            if self.stale:
                return TX_FULL
            self.before_tx += 1
            return RX_EMPTY | (TX_FULL if self.mode == "tx_full" or self.before_tx < 3 else 0)
        assert (offset, width) == (0x20, 1)
        if self.stale:
            assert not self.route and not self.pending
            self.stale -= 1
        else:
            assert self.route == LCD_SELECT and self.pending and self.after_tx >= 3
            self.pending = False
            self.received += 1
        return 0

    def write_spi(self, _vm, offset, width, value, _data):
        if offset != 0x1C:
            assert width == 4 and not self.route
            if offset == 0:
                self.control = value
            if offset == 0x14:
                self.enabled = bool(value)
            self.setup.append((SPI + offset, value))
            return
        assert self.enabled and width == 1 and self.route == LCD_SELECT and not self.pending
        assert not self.stale and self.before_tx >= 3
        self.pending = True
        self.after_tx = 0
        self.sent.append((self.a0, value))

    def read_matrix(self, _vm, offset, width, _data):
        assert (offset, width) == (SPI_SELECT, 4)
        return self.select

    def write_matrix(self, _vm, offset, width, value, _data):
        assert width == 4
        if offset == SPI_SELECT:
            self.select = value
            self.setup.append((MATRIX + offset, value))
            return
        assert offset == ROUTE
        if not self.enabled:
            assert value == 0 and not self.setup
            self.setup.append((MATRIX + offset, value))
        if value:
            assert not self.route and not self.pending and value == LCD_SELECT
        elif self.pending:
            assert self.mode == "no_rx" and self.after_tx == POLL_LIMIT
        self.route = value

    def write_gpio(self, _vm, offset, width, value, _data):
        assert self.enabled and not self.route and not self.pending and width == 4
        assert offset in (0x404, 0x408, 0x40C) and value in (0x100, ON, DIM)
        self.gpio.append((offset, value))
        if offset == 0x404:
            return
        if value == 0x100:
            self.a0 = offset == 0x408
        elif offset == 0x408:
            self.light |= value
        else:
            self.light &= ~value
        assert self.light != ON  # ON must never be driven with DIM cleared.

    def read_gpio(self, _vm, offset, width, _data):
        self.gpio_reads.append((offset, width))
        return 0


def verify(image, symbols, mode):
    lcd = LCD(mode)
    vm = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    vm.ctl_set_cpu_model(UC_CPU_ARM_926)
    vm.reg_write(UC_ARM_REG_CPSR, 0xD3)
    start = symbols["__runtime_start"]
    vm.mem_map(start, symbols["__stack_top"] - start)
    copy = symbols["__runtime_load"] - ENTRY
    amount = symbols["__runtime_end"] - start
    assert 0 < copy < len(image) and copy + amount <= len(image)
    vm.mem_write(start, image[copy:copy + amount])
    vm.mmio_map(SPI, 4096, lcd.read_spi, None, lcd.write_spi, None)
    vm.mmio_map(RESET, 4096, None, None, lcd.write_reset, None)
    vm.mmio_map(MATRIX, 4096, lcd.read_matrix, None, lcd.write_matrix, None)
    vm.mmio_map(GPIO, 4096, lcd.read_gpio, None, lcd.write_gpio, None)

    def call(name, *values):
        vm.reg_write(UC_ARM_REG_SP, RETURN - 16)
        vm.reg_write(UC_ARM_REG_LR, RETURN)
        for register, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2), values):
            vm.reg_write(register, value)
        vm.emu_start(symbols[name], RETURN, count=500_000)
        assert vm.reg_read(UC_ARM_REG_PC) == RETURN
        return vm.reg_read(UC_ARM_REG_R0)

    initial = lcd.control
    timer = vm.hook_add(UC_HOOK_CODE, lcd.tick)
    bus = call("nx_board_lcd_init")
    vm.hook_del(timer)
    expected_setup = [
        (MATRIX + ROUTE, 0), (MATRIX + SPI_SELECT, 0x80000015),
        (RESET + 0x20, 0x800), (RESET + 0x24, 0x800),
        (SPI, initial | 1), (SPI + 0x0C, 0x24), (SPI, (initial & ~0xFF) | 0x11),
        (SPI + 0x18, 0x00782850), (SPI + 0x14, 1),
    ]
    if mode != "ready":
        expected_setup.append((SPI + 0x14, 0))
    assert lcd.setup == expected_setup, lcd.setup
    assert lcd.enabled == (mode == "ready")
    assert lcd.gpio[:6] == [(0x404, 0x100), (0x40C, 0x100), (0x404, ON), (0x40C, ON),
                            (0x404, DIM), (0x40C, DIM)]
    assert not lcd.light and not lcd.gpio_reads
    assert not lcd.route

    if mode == "tx_full":
        assert not bus and not lcd.sent and not lcd.received and lcd.before_tx == POLL_LIMIT
        return
    if mode == "no_rx":
        assert not bus and lcd.sent == [(False, INIT_COMMANDS[0])] and not lcd.received
        return

    assert bus and lcd.sent == [(False, byte) for byte in INIT_COMMANDS]
    assert not lcd.stale and lcd.received == len(INIT_COMMANDS)
    pixels = bytes((i ^ (i >> 7)) & 255 for i in range(1024))
    vm.mem_write(FRAME, pixels)
    assert call("nx_lcd_present", bus, 0, FRAME) == 1
    expected = []
    for page in range(8):
        expected.extend((False, byte) for byte in (0x10, 0, 0xB0 | page))
        expected.extend((True, byte) for byte in pixels[128 * page:128 * (page + 1)])
    assert lcd.sent[len(INIT_COMMANDS):] == expected
    assert lcd.received == len(lcd.sent) and not lcd.route and not lcd.pending
    if "nx_lcd_draw_logo" in symbols:
        rows = FRAME + 1024
        line_callback = rows + 32

        def display_line(_vm, _address, _width, _data):
            row = vm.reg_read(UC_ARM_REG_R0)
            assert 0 <= row < 8
            address, = unpack("<I", vm.mem_read(rows + 4 * row, 4))
            vm.reg_write(UC_ARM_REG_R0, address)
            vm.reg_write(UC_ARM_REG_PC, vm.reg_read(UC_ARM_REG_LR))

        vm.hook_add(UC_HOOK_CODE, display_line, begin=line_callback, end=line_callback)
        asset = Path(__file__).resolve().parents[2] / "uart-smoke/splash_t02.py"
        call("nx_lcd_draw_logo", FRAME)
        logo = bytes(vm.mem_read(FRAME, 1024))
        assert logo == run_path(str(asset))["splash"]()
        call("nx_init")
        call("nx_lines", rows)
        call("nx_lcd_draw_ui", FRAME, line_callback)
        home = bytes(vm.mem_read(FRAME, 1024))
        call("nx_key", 2)  # Internetradio is the second main menu entry.
        call("nx_key", 5)
        assert call("nx_page") == 1  # NX_STATIONS
        call("nx_lines", rows)
        call("nx_lcd_draw_ui", FRAME, line_callback)
        stations = bytes(vm.mem_read(FRAME, 1024))
        assert any(home) and any(stations) and len({logo, home, stations}) == 3
    verify_backlight(lcd, call, bus)


def verify_backlight(lcd, call, bus):
    # Stock 6921 maps selectors 0/1 to GPIO9/15 (0x60325290).
    # At 0x6009394c its three levels are OFF, DIM, and ON + DIM.
    levels = {0: 0, 50: DIM, 100: ON | DIM}
    high_dim, high_on = (0x408, DIM), (0x408, ON)
    low_dim, low_on = (0x40C, DIM), (0x40C, ON)
    for level, edges in (
        (100, [high_dim, high_on]), (0, [low_on, low_dim]),
        (50, [high_dim]), (100, [high_on]), (50, [low_on]), (0, [low_dim]),
    ):
        start = len(lcd.gpio)
        assert call("nx_lcd_backlight", bus, level) == 1
        assert lcd.light == levels[level] and lcd.gpio[start:] == edges
        start = len(lcd.gpio)
        assert call("nx_lcd_backlight", bus, level) == 1
        for invalid in (1, 49, 51, 60, 99, 101):
            assert not call("nx_lcd_backlight", bus, invalid)
        assert len(lcd.gpio) == start and lcd.light == levels[level]
    # Present another complete screen with DIM held. Only A0 may change.
    assert call("nx_lcd_backlight", bus, 50) == 1
    start = len(lcd.gpio)
    assert call("nx_lcd_present", bus, 0, FRAME) == 1
    assert lcd.light == DIM and not lcd.gpio_reads
    assert all(value == 0x100 for _, value in lcd.gpio[start:])


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="directory built with BOARD_LCD_SELECT=3")
    parser.add_argument("--nm", default="llvm-nm-21")
    args = parser.parse_args()
    image = (args.build / "openNoxon.bin").read_bytes()
    symbols = load_symbols(args.nm, args.build / "openNoxon.elf")
    if "nx_board_lcd_init" not in symbols:
        parser.error("build the standalone target with BOARD_LCD_SELECT=3")
    assert "nx_board_backlight_poll" not in symbols
    for mode in ("ready", "tx_full", "no_rx"):
        verify(image, symbols, mode)
    print("ARM926 LCD SPI0 routing, reset, enable, RX/CS/A0 ordering, pixels, static GPIO9/15 levels and timeouts passed")


if __name__ == "__main__":
    main()
