#!/usr/bin/env python3
"""Verify the linked standalone Ethernet path with an ARM926 register model."""

from argparse import ArgumentParser
from pathlib import Path
from struct import pack

from test_boot import ENTRY, load_symbols
from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_ARM, UC_PROT_READ
from unicorn.arm_const import (
    UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
    UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_SP, UC_CPU_ARM_926,
)


SILICON, UART, CLOCK = 0xE0000000, 0xE0002000, 0xE0007000
MACB, COUNTER, TIMER_GPIO = 0xE0017000, 0xE001B000, 0xFFFF0000
DMA_START, DMA_END = 0x00510000, 0x00517C00
PARAM_ADDRESS, PARAM_BYTES = 0x40010000, 0x10000
FACTORY_MAC = bytes.fromhex("02 34 56 78 9a bc")
GPIO3, TX_USED, TX_COMPLETE = 1 << 3, 1 << 31, 1 << 5
PHY_ADDRESS = 3


def read_word(vm, address):
    return int.from_bytes(vm.mem_read(address, 4), "little")


def write_word(vm, address, value):
    vm.mem_write(address, value.to_bytes(4, "little"))


def parameter(key, value, *, active=True):
    payload = (key + value).ljust((len(key) + len(value) + 3) & ~3, b"\xff")
    return pack("<5I", 0x08080808 if active else 0, 20 + len(payload), len(value), 0, len(key)) + payload


def persistent_parameters(mode):
    header = pack("<4I12s", 0x80808080, PARAM_BYTES, PARAM_BYTES, 0, b"PersParam")
    if mode == "bad_header":
        header = bytes(len(header))
    prefix = parameter(b"TEST", b"extra parameters shift the MAC record")
    if mode == "malformed_size":
        prefix = pack("<2I", 0x08080808, 0xFFFFFFF0) + prefix[8:]
    stale = parameter(b"0CAM", bytes.fromhex("02 00 00 00 00 17"), active=False)
    value = {
        "zero_mac": bytes(6),
        "broadcast_mac": b"\xff" * 6,
        "multicast_mac": bytes.fromhex("01 34 56 78 9a bc"),
        "short_mac": FACTORY_MAC[:5],
    }.get(mode, FACTORY_MAC)
    live = b"" if mode == "missing_mac" else parameter(b"0CAM", value)
    if mode == "duplicate_mac":
        live += parameter(b"0CAM", FACTORY_MAC[:-1] + b"\x3e")
    return (header + prefix + stale + live).ljust(PARAM_BYTES, b"\xff")


class EthernetBoard:
    def __init__(self, mode):
        self.mode = mode
        self.oscillator = {0x14: 0x00032101, 0x18: 0x00053D00, 0x1C: 0x10000,
                           0x290: 0x20, 0x2C4: 0x1000, 0x2C8: 0x4000, 0x844: 0x1E000000}
        self.phy = {0: 0x1000, 1: 0x7824, 2: 0x0181, 3: 0xB8B0, 17: 0x8008}
        self.registers = {0x00: 0, 0x08: 4, 0x14: 0, 0x20: 0, 0xC0: 0, 0xFC: 0x0001010C}
        self.mac_reset = []
        self.clock_writes = []
        self.ahb_writes = []
        self.gpio_writes = []
        self.direction = 0xfffff
        self.gpio_level = 0
        self.ticks = 0
        self.mdio_busy_reads = 0
        self.messages = bytearray()

    def read_silicon(self, _vm, offset, width, _data):
        assert (offset, width) == (0x44, 4)
        return 0x17

    def read_uart(self, _vm, offset, width, _data):
        assert (offset, width) == (0x2C, 4)
        return 0

    def write_uart(self, _vm, offset, width, value, _data):
        assert (offset, width) == (0x30, 4)
        self.messages.append(value)

    def read_clock(self, _vm, offset, width, _data):
        assert width == 4
        return self.oscillator.get(offset, 0)

    def write_clock(self, _vm, offset, width, value, _data):
        assert width == 4
        if offset in (0x20, 0x24):
            self.mac_reset.append((offset, value))
            assert self.oscillator[0x1C] & 0x700000 == 0x300000
            assert self.gpio_writes[-1][:2] == (0x408, GPIO3)
        else:
            assert offset in (0x1C, 0x290, 0x2C0, 0x2C4, 0x2C8)
            self.clock_writes.append((offset, value))
            if offset in (0x290, 0x2C0):
                assert value & (1 << 31)
                value &= ~(1 << 31)
            self.oscillator[offset] = value

    def read_counter(self, _vm, offset, width, _data):
        assert (offset, width) == (0x20, 4)
        if self.mode != "ahb_clock":
            self.ticks += 100000
        return self.ticks

    def read_timer_gpio(self, _vm, offset, width, _data):
        assert width == 4
        if offset == 0x400:
            return self.direction if self.mode != "gpio_readback" else 0xfffff
        if offset == 0x408:
            return self.gpio_level if self.mode != "gpio_readback" else 0
        assert offset == 0x230 and self.ahb_writes[-1] == (0x200, 0x1000)
        self.ticks += 100000
        return self.ticks

    def write_timer_gpio(self, _vm, offset, width, value, _data):
        assert width == 4
        if offset in (0x200, 0x204, 0x230):
            self.ahb_writes.append((offset, value))
            return
        assert self.clock_writes and value == GPIO3
        self.gpio_writes.append((offset, value, self.ticks))
        if offset == 0x404:
            self.direction &= ~value
        elif offset == 0x40C:
            self.gpio_level &= ~value
        else:
            assert offset == 0x408
            self.gpio_level |= value

    def read_macb(self, _vm, offset, width, _data):
        assert width == 4
        if offset == 0x08 and self.mode == "mdio_timeout":
            return 0
        if offset == 0x08 and self.mdio_busy_reads:
            self.mdio_busy_reads -= 1
            return 0
        return self.registers.get(offset, 0)

    def write_macb(self, vm, offset, width, value, _data):
        assert width == 4 and self.mac_reset == [(0x20, 0x100), (0x24, 0x100)]
        if offset == 0x34:
            assert self.registers[0x00] & 0x10 and value & 0xF0030000 == 0x60020000
            if self.mode == "mdio_busy":
                self.mdio_busy_reads = 35
            phy = (value >> 23) & 31
            reg = (value >> 18) & 31
            if self.mode != "missing_phy" and phy == PHY_ADDRESS:
                self.registers[offset] = self.phy.get(reg, 0xFFFF)
            else:
                self.registers[offset] = 0xFFFF
        elif offset in (0x14, 0x20):
            self.registers[offset] &= ~value
        else:
            self.registers[offset] = value
        if offset == 0 and value & 0x200:
            descriptor = self.registers[0x1C] + 4
            assert not read_word(vm, descriptor) & TX_USED
            write_word(vm, descriptor, read_word(vm, descriptor) | TX_USED)
            self.registers[0x14] |= TX_COMPLETE


def verify(image, symbols, mode, *, reject_factory=False):
    board = EthernetBoard(mode)
    vm = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    vm.ctl_set_cpu_model(UC_CPU_ARM_926)
    vm.reg_write(UC_ARM_REG_CPSR, 0xD3)
    start, stack = symbols["__runtime_start"], symbols["__stack_top"]
    vm.mem_map(start, stack - start)
    copy = symbols["__runtime_load"] - ENTRY
    amount = symbols["__runtime_end"] - start
    assert 0 < copy < len(image) and copy + amount <= len(image)
    vm.mem_write(start, image[copy:copy + amount])
    vm.mem_map(DMA_START, 0x8000)
    vm.mem_map(PARAM_ADDRESS, PARAM_BYTES, UC_PROT_READ)
    vm.mem_write(PARAM_ADDRESS, persistent_parameters(mode))
    vm.mmio_map(SILICON, 4096, board.read_silicon, None, None, None)
    vm.mmio_map(UART, 4096, board.read_uart, None, board.write_uart, None)
    vm.mmio_map(CLOCK, 4096, board.read_clock, None, board.write_clock, None)
    vm.mmio_map(MACB, 4096, board.read_macb, None, board.write_macb, None)
    vm.mmio_map(COUNTER, 4096, board.read_counter, None, None, None)
    vm.mmio_map(TIMER_GPIO, 4096, board.read_timer_gpio, None, board.write_timer_gpio, None)

    serviced = []

    def service_hook(_vm, _address, _width, _data):
        serviced.append(board.mdio_busy_reads)

    service_address = symbols["nx_board_service"]
    vm.hook_add(UC_HOOK_CODE, service_hook, begin=service_address, end=service_address)

    def call(name, *values):
        vm.reg_write(UC_ARM_REG_SP, stack - 4096)
        vm.reg_write(UC_ARM_REG_LR, stack)
        for register, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2), values):
            vm.reg_write(register, value)
        vm.emu_start(symbols[name], stack, count=500_000)
        assert vm.reg_read(UC_ARM_REG_PC) == stack
        return vm.reg_read(UC_ARM_REG_R0)

    mac_address, tx_frame, rx_frame = stack - 64, stack - 256, stack - 2048
    initialized = call("nx_board_eth_init", mac_address)
    assert not serviced
    if reject_factory:
        assert not initialized and b"invalid factory MAC0" in board.messages
        assert not board.clock_writes and not board.mac_reset
        return
    assert board.oscillator[0x1C] == 0x00312000
    assert board.oscillator[0x290] == 0x20
    assert board.oscillator[0x2C0] == 0x000F3356
    count = len(board.clock_writes)
    assert call("nx_eth_clock_start") == 1 and len(board.clock_writes) == count
    assert board.oscillator[0x2C4] == 0x001E1F08
    assert board.oscillator[0x2C8] == 0x00124002
    assert [entry[:2] for entry in board.gpio_writes] == [
        (0x404, GPIO3), (0x40C, GPIO3), (0x408, GPIO3),
    ]
    pulse_ticks = board.gpio_writes[2][2] - board.gpio_writes[1][2]
    tick_rate = 74_956_800 if mode == "ahb_clock" else 1 << 25
    assert pulse_ticks * 100 >= tick_rate
    expected_timer = [(0x204, 0x1000), (0x230, 0), (0x200, 0x1000)] if mode == "ahb_clock" else []
    assert board.ahb_writes == expected_timer
    assert b"MACB module ID 0x0001010c" in board.messages

    if mode == "missing_phy":
        assert not initialized and b"DM9161B PHY not found" in board.messages
        assert b"MDIO zero/ffff counts 0x00000020" in board.messages
        return
    if mode == "mdio_timeout":
        assert not initialized and b"MDIO timed out" in board.messages
        return
    assert initialized and b"PHY ID 0x0181b8b0" in board.messages
    if mode == "gpio_readback":
        assert b"GPIO3 release unconfirmed, checking MDIO" in board.messages
    else:
        assert b"PHY GPIO3 reset released" in board.messages
    mac = bytes(vm.mem_read(mac_address, 6))
    assert any(mac) and not mac[0] & 1
    uses_factory = b"LAN MAC source: factory MAC0" in board.messages
    if uses_factory:
        assert mac == FACTORY_MAC
    else:
        assert b"LAN MAC source: override" in board.messages
    assert board.registers[0x98].to_bytes(4, "little") + board.registers[0x9C].to_bytes(2, "little") == mac
    rx_queue, tx_queue = board.registers[0x18], board.registers[0x1C]
    assert DMA_START <= rx_queue < tx_queue < DMA_END
    assert tx_queue - rx_queue == 64 * 8
    assert call("nx_board_link") == 1 and b"PHY link up" in board.messages
    # A negotiated link requires two status reads, control and mode.
    busy_counts = [19, 3, 0] if mode == "mdio_busy" else [0]
    assert serviced == busy_counts * 4

    frame = bytes(range(60))
    vm.mem_write(tx_frame, frame)
    assert call("nx_board_transmit", 0, tx_frame, len(frame)) == 1
    tx_address = read_word(vm, tx_queue)
    assert DMA_START <= tx_address and tx_address + len(frame) <= DMA_END
    assert bytes(vm.mem_read(tx_address, len(frame))) == frame
    assert b"first TX queued" in board.messages

    rx_address = read_word(vm, rx_queue)
    assert DMA_START <= rx_address and rx_address + 64 <= DMA_END
    vm.mem_write(rx_address, frame + bytes(4))
    write_word(vm, rx_queue + 4, 0xC000 | (len(frame) + 4))
    write_word(vm, rx_queue, rx_address | 1)
    assert call("nx_board_receive", rx_frame, 1500) == len(frame)
    assert bytes(vm.mem_read(rx_frame, len(frame))) == frame
    assert read_word(vm, rx_queue) == rx_address
    assert b"first RX frame received" in board.messages

    board.ticks += tick_rate
    assert call("nx_board_link") == 1
    assert board.messages.count(b"MACB completed first TX") == 1
    board.phy[1] &= ~4
    board.ticks += tick_rate
    assert call("nx_board_link") == 0
    assert b"PHY link down" in board.messages
    return uses_factory


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="directory built with BOARD_ETHERNET=1 or BOARD_MAC")
    parser.add_argument("--nm", default="llvm-nm-21")
    args = parser.parse_args()
    image = (args.build / "openNoxon.bin").read_bytes()
    symbols = load_symbols(args.nm, args.build / "openNoxon.elf")
    if "nx_eth_clock_start" not in symbols:
        parser.error("build standalone Ethernet with BOARD_ETHERNET=1 or BOARD_MAC")
    factory = verify(image, symbols, "ready")
    for mode in ("ahb_clock", "gpio_readback", "missing_phy", "mdio_timeout", "mdio_busy"):
        verify(image, symbols, mode)
    if factory:
        for mode in ("missing_mac", "bad_header", "malformed_size", "zero_mac", "broadcast_mac",
                     "multicast_mac", "short_mac", "duplicate_mac"):
            verify(image, symbols, mode, reject_factory=True)
        print("ARM926 factory MAC0: moved record, stale records and invalid identities passed")
    else:
        assert not verify(image, symbols, "missing_mac")
        print("ARM926 MAC override works without a factory record")
    print("ARM926 Ethernet DCO2, GPIO3, both timers, MDIO, link and DMA passed")


if __name__ == "__main__":
    main()
