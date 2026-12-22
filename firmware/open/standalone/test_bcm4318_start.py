#!/usr/bin/env python3
"""Verify the linked ARM926 OpenFWWF start test with a PC Card model."""

from argparse import ArgumentParser
from pathlib import Path
from struct import iter_unpack, unpack_from

from test_boot import ENTRY, UART, load_symbols
from test_wlan_probe import ADDR0, ADDR1, ADDR2, COR, GPIO, MEMSEG, WINDOW, Card
from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MEM_READ, UC_MODE_ARM
from unicorn.arm_const import UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP, UC_CPU_ARM_926


AHB_COUNTER = 0xFFFF0230
MACCTL, IRQ, SHM_CONTROL, SHM_DATA, DMA_RX = 0x120, 0x128, 0x160, 0x164, 0x210
PHY_VER, TMSLOW, TMSHIGH, IMSTATE, IDLOW = 0x3E0, 0xF98, 0xF9C, 0xF90, 0xFF8
UCODE_INCREMENT, SHM_SHARED, SHM_SCRATCH = 0x01000000, 0x10000, 0x20000
MAC_ENABLED, PSM_RUN, CORE_RESET = 1, 2, 1
VERSION = [410, 0x0870, 0xFFFF, 31754]


def halfword_writes(offset, value):
    return [(offset, value & 0xFFFF), (offset + 2, value >> 16)]


def table_writes(data):
    kind, version, reserved, count = unpack_from(">cBHI", data)
    assert (kind, version, reserved) == (b"i", 1, 0)
    writes = []
    pos = 8
    for _ in range(count):
        tag, = unpack_from(">H", data, pos)
        offset = tag & 0x7FFF
        if tag & 0x8000:
            value, = unpack_from(">I", data, pos + 2)
            writes.extend(halfword_writes(offset, value))
            pos += 6
        else:
            value, = unpack_from(">H", data, pos + 2)
            writes.append((offset, value))
            pos += 4
    assert pos == len(data)
    return writes


class StartCard(Card):
    def __init__(self, mode):
        super().__init__("ready")
        self.phy = 0x3307 if mode == "bad_phy" else 0x3207
        self.version = [411, *VERSION[1:]] if mode == "bad_version" else VERSION
        self.ticks = 0xFFFFFF00
        self.clock_stopped = mode == "stopped_clock"
        self.clock_reads = 0
        self.leases = 0
        self.regs = {TMSLOW: CORE_RESET, TMSHIGH + 2: 1, IDLOW: 0x80, IDLOW + 2: 0x1000}
        self.core_writes = []
        self.shm = {}
        self.scratch = {}
        self.uploaded = []
        self.state_changes = []
        self.upload_low = None
        self.version_end = None
        self.psm_starts = 0
        self.psm_running = False
        self.irq_reason = 0

    def access(self, vm, access, address, width, value, data):
        if address == AHB_COUNTER:
            assert access == UC_MEM_READ and width == 4
            vm.mem_write(address, self.ticks.to_bytes(4, "little"))
            self.clock_reads += 1
            if not self.clock_stopped:
                self.ticks = (self.ticks + 1024) & 0xFFFFFFFF
        else:
            super().access(vm, access, address, width, value, data)

    def window(self, offset, read, value):
        if self.attribute and not read and offset == COR and value == 0x45:
            self.leases += 1
            if self.leases == 2:
                # The probe model checks the first COR enable. For the second,
                # require the independent reselect and D11 ID read before enable.
                assert self.config == {**self.initial, ADDR0: 1, ADDR1: 0, ADDR2: 0x18, MEMSEG: 1}
                assert self.common_reads[-2:] == [(1, 0xFFC)] * 2
                assert not self.accessed and self.readback is None
                self.accessed = True
                self.readback = COR
                self.config[COR] = value
                self.writes.append((offset, value))
                return

        if self.attribute or self.leases < 2 or not (self.config[COR] & 1):
            return super().window(offset, read, value)
        assert self.readback is None and not offset & 1 and offset < 0x800
        assert self.config[ADDR0] == 1 and self.config[ADDR1] == 0 and self.config[ADDR2] == 0x18
        register = offset + 0x800 * self.config[MEMSEG]
        if read:
            if register == PHY_VER:
                assert not self.regs[TMSLOW] & CORE_RESET
                assert self.regs[TMSLOW + 2] == 0x2005
                return self.phy
            if register in (IRQ, IRQ + 2):
                return (self.irq_reason >> (8 * (register - IRQ))) & 0xFFFF
            if register in (SHM_DATA, SHM_DATA + 2):
                selector = self.word(SHM_CONTROL)
                assert selector in (SHM_SHARED, SHM_SHARED | 1) and self.psm_starts == 1
                if selector == SHM_SHARED | 1 and register == SHM_DATA + 2:
                    self.version_end = len(self.core_writes)
                return self.shm[2 * (selector & 0xFFFF) + (register == SHM_DATA + 2)]
            return self.regs.get(register, 0)
        self.write_d11(register, value)

    def word(self, register):
        return self.regs.get(register, 0) | (self.regs.get(register + 2, 0) << 16)

    def write_d11(self, register, value):
        self.core_writes.append((register, value))
        if register == MACCTL:
            assert not value & MAC_ENABLED, "The diagnostic must never enable the MAC"
        self.regs[register] = value
        if register == TMSLOW + 2:
            self.state_changes.append(self.word(TMSLOW))
        if register in (SHM_DATA, SHM_DATA + 2):
            self.write_shm(register, value)
        if register == IRQ + 2:
            assert self.word(IRQ) in (0, 0xFFFFFFFF)
            self.irq_reason &= ~self.word(IRQ)  # Write-one-to-clear.
        if register == MACCTL + 2:
            running = bool(self.word(MACCTL) & PSM_RUN)
            if running and not self.psm_running:
                assert self.uploaded and len(self.shm) == 2048 and len(self.scratch) == 64
                assert set(self.shm.values()) == set(self.scratch.values()) == {0}
                assert self.irq_reason == 0
                self.psm_starts += 1
                self.shm.update(enumerate(self.version))
                self.irq_reason = 1  # MAC-suspended response from the PSM.
            self.psm_running = running

    def write_shm(self, register, value):
        selector = self.word(SHM_CONTROL)
        address = selector & 0xFFFF
        if selector == UCODE_INCREMENT:
            if register == SHM_DATA:
                assert self.upload_low is None
                self.upload_low = value
            else:
                assert self.upload_low is not None
                self.uploaded.append(self.upload_low | (value << 16))
                self.upload_low = None
        elif selector >> 16 == SHM_SCRATCH >> 16:
            assert register == SHM_DATA
            self.scratch[address] = value
        elif selector >> 16 == SHM_SHARED >> 16:
            self.shm[2 * address + (register == SHM_DATA + 2)] = value


def image_asset(image, symbols, name):
    offset = symbols[f"nx_wlan_{name}_start"] - symbols["__runtime_start"]
    start = symbols["__runtime_load"] - ENTRY + offset
    size = symbols[f"nx_wlan_{name}_end"] - symbols[f"nx_wlan_{name}_start"]
    assert 0 < start < start + size <= len(image)
    return image[start:start + size]


def verify(image, symbols, mode):
    card = StartCard(mode)
    vm = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    vm.ctl_set_cpu_model(UC_CPU_ARM_926)
    vm.reg_write(UC_ARM_REG_CPSR, 0xD3)
    start, end = symbols["__runtime_start"], symbols["__stack_top"]
    vm.mem_map(start, end - start)
    copy = symbols["__runtime_load"] - ENTRY
    size = symbols["__runtime_end"] - start
    assert 0 < copy < copy + size <= len(image)
    vm.mem_write(start, image[copy:copy + size])
    for base in (GPIO, WINDOW, UART):
        page = base & ~4095
        vm.mem_map(page, 4096)
        vm.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, card.access, begin=page, end=page + 4095)
    vm.reg_write(UC_ARM_REG_SP, end - 16)
    vm.reg_write(UC_ARM_REG_LR, end)
    vm.emu_start(symbols["nx_board_wlan_start_test"], end, count=3_000_000)
    assert vm.reg_read(UC_ARM_REG_PC) == end
    assert not card.attribute and card.readback is None and card.config == card.initial
    lines = card.uart.decode("ascii").splitlines()
    if mode == "stopped_clock":
        assert not card.gpio and not card.writes and card.clock_reads == 2
        assert lines == ["WLAN start needs AHB clock"]
        return

    assert card.leases == 2
    assert card.writes[-5:] == [(i, card.initial[i]) for i in (ADDR0, ADDR1, ADDR2, MEMSEG, COR)]
    assert card.state_changes == [
        0x200F0001, 0x200F0000, 0x200D0000, 0x20030000, 0x20050000,
        0x00010004, 0x00030005, 0x00000005,
    ]
    assert card.word(TMSLOW) & CORE_RESET and card.word(IMSTATE) == card.word(MACCTL) == 0
    assert not card.psm_running
    assert lines[0] == f"WLAN PHY version 0x{card.phy:08x}"
    if mode == "bad_phy":
        assert not card.uploaded and card.psm_starts == 0 and card.version_end is None
        assert lines[1:] == ["WLAN PSM/PIO bring-up incomplete"]
        return

    ucode = image_asset(image, symbols, "ucode")
    assert unpack_from(">cBHI", ucode) == (b"u", 1, 0, len(ucode) - 8)
    expected_ucode = [word for word, in iter_unpack(">I", ucode[8:])]
    assert len(card.uploaded) == len(expected_ucode), (
        mode, len(card.uploaded), len(expected_ucode), lines, card.core_writes[:24],
    )
    for index, (seen, expected) in enumerate(zip(card.uploaded, expected_ucode, strict=True)):
        assert seen == expected, (mode, index, hex(seen), hex(expected))
    assert card.upload_low is None and card.psm_starts == 1 and card.version_end
    for line, word in zip(lines[1:5], card.version, strict=True):
        assert line.endswith(f"0x{word:08x}")
    next_writes = card.core_writes[card.version_end:]
    if mode == "bad_version":
        assert next_writes[:2] == halfword_writes(MACCTL, 0) and card.word(DMA_RX) == 0
        assert lines[-1] == "WLAN PSM/PIO bring-up incomplete"
        return

    initvals = table_writes(image_asset(image, symbols, "base"))
    initvals += table_writes(image_asset(image, symbols, "band"))
    assert next_writes[:len(initvals)] == initvals
    pio = halfword_writes(MACCTL, 0x80020502) + halfword_writes(SHM_CONTROL, 0x1000D)
    pio += [(SHM_DATA, 0)] + halfword_writes(DMA_RX, 0x100)
    assert next_writes[len(initvals):len(initvals) + len(pio)] == pio
    assert lines[-1] == "WLAN PSM and PIO verified with MAC suspended"


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="directory built with BOARD_WLAN_FW_DIAG=1")
    parser.add_argument("--nm", default="llvm-nm-21")
    args = parser.parse_args()
    image = (args.build / "openNoxon.bin").read_bytes()
    symbols = load_symbols(args.nm, args.build / "openNoxon.elf")
    if "nx_board_wlan_start_test" not in symbols:
        parser.error("build the standalone target with BOARD_WLAN_FW_DIAG=1")
    for mode in ("ready", "bad_phy", "bad_version", "stopped_clock"):
        verify(image, symbols, mode)
    print("ARM926 WLAN SSB clocks, ucode word order, PSM version, initvals, PIO and suspended MAC passed")
    print("ARM926 WLAN bad PHY, bad PSM version, stopped AHB clock and COR restore passed")


if __name__ == "__main__":
    main()
