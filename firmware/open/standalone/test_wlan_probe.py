#!/usr/bin/env python3
"""Exercise the linked ARM926 BCM4318 probe with a PC Card and UART model."""

from argparse import ArgumentParser
from pathlib import Path

from test_boot import ENTRY, UART, load_symbols
from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MEM_READ, UC_MODE_ARM
from unicorn.arm_const import UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP, UC_CPU_ARM_926


WINDOW, GPIO = 0x54000000, 0xFFFF0400
GPIO_SEL, SMC = 0xE0013018, 0xE001D004
COR, ADDR0, ADDR1, ADDR2, MEMSEG = 0x700, 0x72E, 0x730, 0x732, 0x734
GPIO_SETUP = [(0, 1 << 19), (4, 5), (12, 1), (8, 4)]
CHIPCOMMON, D11, PCI, PCCARD = 0x4243800D, 0x42438129, 0x4243804C, 0x424380D7
STATUS = {
    "ready": "WLAN BCM4318 D11 detected",
    "missing": "WLAN card ID did not match",
    "readback": "WLAN SSB discovery failed",
    "cor_failed": "WLAN configuration readback failed",
    "bad_chip": "WLAN SSB discovery failed",
    "no_d11": "WLAN D11 core missing",
    "changed": "WLAN SSB discovery failed",
}


class Card:
    def __init__(self, mode):
        self.mode = mode
        self.initial = {COR: 0x40, ADDR0: 2, ADDR1: 0x55, ADDR2: 0xAA, MEMSEG: 0}
        self.config = self.initial.copy()
        self.gpio = []
        self.attribute = False
        self.accessed = False
        self.readback = None
        self.writes = []
        self.common_reads = []
        self.uart = bytearray()

    def write_gpio(self, offset, value):
        if len(self.gpio) < len(GPIO_SETUP):
            assert (offset, value) == GPIO_SETUP[len(self.gpio)]
        else:
            # Each individual attribute access must be bracketed by NREG.
            assert (offset, value) == (8 if self.attribute else 12, 4)
            assert self.accessed == self.attribute
            self.attribute = not self.attribute
            self.accessed = False
        self.gpio.append((offset, value))

    def window(self, offset, read, value):
        assert self.gpio[:4] == GPIO_SETUP and not (offset & 1)
        if self.attribute:
            assert not self.accessed
            self.accessed = True
            if self.readback is not None:
                assert read and offset == self.readback
                self.readback = None
            if offset in (0, 2):
                assert read and not self.writes
                return 0xFFFF if self.mode == "missing" else (0xA518 if not offset else 0xA543)
            assert offset in self.config and self.mode != "missing"
            if read:
                return 0xA500 | self.config[offset]  # Only the low byte is valid.
            assert value <= 0xFF
            if offset == COR and value != self.initial[COR]:
                assert value == 0x45 and self.config[ADDR0] == 1
                assert self.mode in ("ready", "changed", "cor_failed")
                assert self.common_reads == [(0, 0xFFC), (0, 0), (1, 0xFFC), (2, 0xFFC), (3, 0xFFC)]
            self.writes.append((offset, value))
            self.readback = offset
            if not ((self.mode == "readback" and offset == ADDR2 and value == 0x18) or
                    (self.mode == "cor_failed" and offset == COR and value == 0x45)):
                self.config[offset] = value
            return

        assert read and self.readback is None  # The diagnostic never writes an SSB core.
        assert self.config[ADDR1] == 0 and self.config[ADDR2] == 0x18
        assert offset < 0x800 and self.config[MEMSEG] in (0, 1)
        core = self.config[ADDR0]
        register = offset + 0x800 * self.config[MEMSEG]
        key = core, register & ~3
        if register & 2:
            assert self.common_reads[-1] == key
        else:
            self.common_reads.append(key)
        if self.config[COR] & 1:
            assert key == (1, 0xFFC)
            word = D11 if self.mode != "changed" else PCCARD
        elif key == (0, 0):
            word = 0x04024318 if self.mode != "bad_chip" else 0x04024306
        else:
            assert key[1] == 0xFFC
            word = (CHIPCOMMON, D11 if self.mode != "no_d11" else PCCARD, PCI, PCCARD)[core]
        return (word >> (16 if register & 2 else 0)) & 0xFFFF

    def access(self, vm, access, address, width, value, _data):
        read = access == UC_MEM_READ
        if WINDOW <= address < WINDOW + 4096:
            assert width == 2
            value = self.window(address - WINDOW, read, value)
        else:
            assert width == 4
            if read:
                value = {GPIO_SEL: 0x10203040, SMC: 0x1234ABCD, UART + 0x2C: 0}[address]
            elif address == UART + 0x30:
                self.uart.append(value)
            else:
                self.write_gpio(address - GPIO, value)
        if read:
            vm.mem_write(address, value.to_bytes(width, "little"))


def verify(image, symbols, mode):
    card = Card(mode)
    vm = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    vm.ctl_set_cpu_model(UC_CPU_ARM_926)
    vm.reg_write(UC_ARM_REG_CPSR, 0xD3)
    start, end = symbols["__runtime_start"], symbols["__stack_top"]
    vm.mem_map(start, end - start)
    copy = symbols["__runtime_load"] - ENTRY
    amount = symbols["__runtime_end"] - start
    assert 0 < copy < len(image) and copy + amount <= len(image)
    vm.mem_write(start, image[copy:copy + amount])
    for base in (GPIO, GPIO_SEL, SMC, WINDOW, UART):
        page = base & ~4095
        vm.mem_map(page, 4096)
        vm.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, card.access, begin=page, end=page + 4095)
    vm.reg_write(UC_ARM_REG_SP, end - 16)
    vm.reg_write(UC_ARM_REG_LR, end)
    vm.emu_start(symbols["nx_board_wlan_probe"], end, count=200_000)
    assert vm.reg_read(UC_ARM_REG_PC) == end
    assert not card.attribute and card.readback is None and card.config == card.initial
    lines = card.uart.decode("ascii").splitlines()
    assert lines[:3] == ["WLAN PCMCIA probe", "WLAN GpioSel 0x10203040", "WLAN SMC 0x1234abcd"]
    assert lines[-1] == STATUS[mode], (mode, lines)
    if mode == "missing":
        assert not card.writes and not card.common_reads and lines[3] == "WLAN Card ID 0x0000ffff"
        return
    assert lines[3:5] == ["WLAN Card ID 0x00004318", "WLAN COR before 0x00000040"]
    assert card.writes[-5:] == [(i, card.initial[i]) for i in (ADDR0, ADDR1, ADDR2, MEMSEG, COR)]
    if mode in ("ready", "changed"):
        assert card.writes.count((COR, 0x45)) == 1 and card.common_reads[-1] == (1, 0xFFC)
        assert lines[5:-1] == [
            "WLAN SSB Chip ID 0x04024318",
            "WLAN SSB core 0x00000000", "WLAN SSB IDHIGH 0x4243800d",
            "WLAN SSB core 0x00000001", "WLAN SSB IDHIGH 0x42438129",
            "WLAN SSB core 0x00000002", "WLAN SSB IDHIGH 0x4243804c",
            "WLAN SSB core 0x00000003", "WLAN SSB IDHIGH 0x424380d7",
        ]
    if mode == "readback":
        assert not card.common_reads


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="directory built with BOARD_WLAN_DIAG=1")
    parser.add_argument("--nm", default="llvm-nm-21")
    args = parser.parse_args()
    image = (args.build / "openNoxon.bin").read_bytes()
    symbols = load_symbols(args.nm, args.build / "openNoxon.elf")
    if "nx_board_wlan_probe" not in symbols:
        parser.error("build the standalone target with BOARD_WLAN_DIAG=1")
    for mode in STATUS:
        verify(image, symbols, mode)
    print("ARM926 WLAN GPIO, NREG, 16-bit PC Card access, D11 discovery, COR restore and faults passed")


if __name__ == "__main__":
    main()
