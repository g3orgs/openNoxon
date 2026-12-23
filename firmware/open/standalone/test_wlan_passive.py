#!/usr/bin/env python3
"""Exercise the passive scanner in the linked ARM926 image with a D11 model."""

from argparse import ArgumentParser
from pathlib import Path
from struct import iter_unpack, pack
from zlib import crc32

from test_bcm4318_start import (
    AHB_COUNTER, CORE_RESET, DMA_RX, IRQ, MACCTL, MAC_ENABLED, PSM_RUN,
    SHM_CONTROL, SHM_DATA, SHM_SHARED, TMSLOW, StartCard, image_asset,
)
from test_boot import ENTRY, UART, load_symbols
from test_wlan_probe import COR, GPIO, MEMSEG, WINDOW
from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MEM_READ, UC_MODE_ARM
from unicorn.arm_const import (UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
                               UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP, UC_CPU_ARM_926)


ANALOG, CHANNEL, RF_ADDRESS, RF_HIGH, RF_LOW = 0x3E6, 0x3F0, 0x3F6, 0x3F8, 0x3FA
PHY_ADDRESS, PHY_DATA = 0x3FC, 0x3FE
RXCTL, RXDATA = 0x308, 0x30C
SPROM_CTL, SPROM_DATA_LOW, SPROM_DATA_HIGH, SPROM_ADDR_LOW, SPROM_ADDR_HIGH = range(0x736, 0x740, 2)
PASSIVE_MAC = 0xC4120502
PASSIVE_EDITS = {
    0x0298: bytes.fromhex("c0bc0055000077fb"),  # inhibit_sleep_call
    0x05E8: bytes.fromhex("c0bc0029000077fb"),  # state_machine_start
    0x0FB0: bytes.fromhex("c0bc028b000077fb"),  # rx_complete
}


def beacon(ssid, channel, secured=False, corrupt=False):
    payload = (bytes.fromhex("80000000ffffffffffff0211121314150211121314150000") + bytes(8) +
               pack("<HH", 100, 0x11 if secured else 1) + bytes((0,len(ssid))) + ssid +
               bytes((3,1,channel)))
    wire = bytes.fromhex("0a0000000000") + payload + pack("<I", crc32(payload) ^ int(corrupt))
    header = pack("<10H", len(wire), 0, 0, 60, 0, 0, 0, 0, 0, (12 + 5 * (channel - 1)) << 3 | 2)
    return list(iter_unpack("<I", header + wire + bytes(-len(wire) % 4)))


class ReceiveCard(StartCard):
    def __init__(self, mode):
        super().__init__("ready")
        self.scan_mode = mode
        self.tuned = []
        self.resumed = []
        self.scan_order = tuple(range(1, 14))
        self.suspended = 0
        self.wake = []
        self.analog = []
        self.frames = []
        self.ack_frame = False
        self.word_index = 0
        self.rf = {0x5C: 0x38}
        self.phys = {}
        self.sprom_at = 0
        self.sprom = bytearray(128)
        self.sprom[0x73] = 0x80
        self.sprom[-2] = 1
        crc = 0xff
        for byte in self.sprom[:-1]:
            crc ^= byte
            for _ in range(8):
                crc = (crc >> 1) ^ (0xab if crc & 1 else 0)
        self.sprom[-1] = crc ^ 0xff

    def access(self, vm, access, address, width, value, data):
        if address == AHB_COUNTER:
            assert access == UC_MEM_READ and width == 4
            vm.mem_write(address, self.ticks.to_bytes(4, "little"))
            self.ticks = (self.ticks + 149912) & 0xFFFFFFFF
        else:
            super().access(vm, access, address, width, value, data)

    def window(self, offset, read, value):
        if self.attribute and len(self.resumed) >= 13 and (offset in (0, 2) or 0x736 <= offset < 0x740):
            assert not self.word(MACCTL) & MAC_ENABLED and self.irq_reason & 1
            assert not self.accessed and self.readback is None
            self.accessed = True
            if offset in (0, 2):
                assert read
                return 0x18 if offset == 0 else 0x43
            if offset == SPROM_ADDR_HIGH:
                assert not read and value == 0
                return
            if offset == SPROM_ADDR_LOW:
                assert not read and 0 <= value < 128 and value % 2 == 0
                self.sprom_at = value
                return
            if offset == SPROM_CTL:
                if read:
                    return 8 if self.scan_mode == "oem" else 0xff
                assert value == 2
                return
            if offset in (SPROM_DATA_LOW, SPROM_DATA_HIGH):
                assert read and self.scan_mode == "oem"
                return self.sprom[self.sprom_at + (offset == SPROM_DATA_HIGH)]
        ready = self.leases == 2 and not self.attribute and bool(self.config[COR] & 1)
        reg = offset + 0x800 * self.config[MEMSEG]
        if ready and read:
            if reg in (SHM_DATA, SHM_DATA + 2) and self.version_end is not None:
                selector = self.word(SHM_CONTROL)
                assert selector >> 16 == SHM_SHARED >> 16
                return self.shm.get(2 * (selector & 0xFFFF) + (reg == SHM_DATA + 2), 0)
            if reg == RF_HIGH:
                assert self.regs[RF_ADDRESS] == 1
                return 0x8205
            if reg == RF_LOW:
                if self.regs[RF_ADDRESS] == 1:
                    return 0xffff if self.scan_mode == "bad_rf" else 0x017f
                pointer = self.regs[RF_ADDRESS]
                assert pointer & 0x80
                return self.rf.get(pointer & 0x7f, 0)
            if reg == PHY_DATA:
                return self.phys.get(self.regs[PHY_ADDRESS], 0)
            if reg == RXCTL:
                assert self.word(MACCTL) & MAC_ENABLED
                if self.scan_mode == "bad_receive":
                    return 0xffff
                return (2 if self.ack_frame else 1) if self.frames else 0
            if reg == RXCTL + 2 and self.scan_mode == "bad_receive":
                return 0xffff
            if reg in (RXDATA, RXDATA + 2):
                assert self.word(MACCTL) & MAC_ENABLED and self.ack_frame and self.frames
                value, = self.frames[0][self.word_index]
                if reg == RXDATA:
                    return value & 0xffff
                self.word_index += 1
                if self.word_index == len(self.frames[0]):
                    self.frames.pop(0)
                    self.word_index = 0
                    self.ack_frame = False
                return value >> 16
        return super().window(offset, read, value)

    def write_d11(self, reg, value):
        if self.version_end is not None:
            if reg in (MACCTL, MACCTL + 2):
                old = self.word(MACCTL)
                self.regs[reg] = value
                self.core_writes.append((reg, value))
                now = self.word(MACCTL)
                if reg == MACCTL and now & MAC_ENABLED:
                    assert not old & MAC_ENABLED and self.irq_reason & 1
                    assert now == PASSIVE_MAC | MAC_ENABLED
                    assert self.word(DMA_RX) == 0x100
                    assert self.wake[:3] == [0x8000, 0xCC00, 0x00C0] and self.analog[-1] == 0
                    channel = self.tuned[-1]
                    assert channel == self.scan_order[len(self.resumed) % len(self.scan_order)]
                    assert self.shm[0xA0 // 2] == channel
                    self.resumed.append(channel)
                    if self.scan_mode == "ready" and channel == 6:
                        self.frames += [beacon(b"Open radio", 6), beacon(b"Open radio", 6),
                                        beacon(b"Broken FCS", 6, corrupt=True)]
                    if self.scan_mode == "ready" and channel == 11:
                        self.frames.append(beacon(b"Secured radio", 11, secured=True))
                    if self.scan_mode == "oem" and len(self.resumed) == 19:
                        assert self.rf[0x5D] == 0xFA and self.rf[0x5E] == 0xD8
                        assert self.rf[0x51] == 4 and self.rf[0x7A] == 0x78
                        assert self.phys[0x3E] == 0x817A and self.phys[0xC7] == 0x1F1E
                        assert self.phys[0x801] == 0x80 and self.phys[0x43E] == 4
                        self.frames.append(beacon(b"OEM profile", channel))
                if reg == MACCTL and old & MAC_ENABLED and not now & MAC_ENABLED:
                    self.suspended += 1
                    if self.scan_mode != "bad_suspend":
                        self.irq_reason |= 1
                self.psm_running = bool(now & PSM_RUN)
                return
            if reg in (IRQ, IRQ + 2):
                assert (value in (0, 1) if reg == IRQ else value == 0)
                self.core_writes.append((reg, value))
                if reg == IRQ:
                    self.irq_reason &= ~value
                return
            if reg == CHANNEL:
                assert not self.word(MACCTL) & MAC_ENABLED and self.irq_reason & 1
                assert value >= 12 and (value - 12) % 5 == 0
                self.tuned.append((value - 12) // 5 + 1)
            if reg == RF_LOW:
                pointer = self.regs[RF_ADDRESS]
                assert not pointer & 0x80 and not self.word(MACCTL) & MAC_ENABLED
                self.rf[pointer] = value
            if reg == ANALOG:
                self.analog.append(value)
            if reg == PHY_DATA:
                assert not self.word(MACCTL) & MAC_ENABLED
                pointer = self.regs[PHY_ADDRESS]
                self.phys[pointer] = value
                if pointer == 0x15:
                    self.wake.append(value)
            if reg == RXCTL:
                assert value == 1 and not self.ack_frame and self.frames
                self.ack_frame = True
            if reg == RXCTL + 2:
                assert value == 0
        super().write_d11(reg, value)


def verify(image, symbols, mode, request=0):
    card = ReceiveCard(mode)
    vm = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    vm.ctl_set_cpu_model(UC_CPU_ARM_926)
    vm.reg_write(UC_ARM_REG_CPSR, 0xD3)
    start, end = symbols["__runtime_start"], symbols["__stack_top"]
    vm.mem_map(start, end - start)
    copy = symbols["__runtime_load"] - ENTRY
    size = symbols["__runtime_end"] - start
    vm.mem_write(start, image[copy:copy + size])
    for address in (GPIO, WINDOW, UART):
        page = address & ~4095
        vm.mem_map(page, 4096)
        vm.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, card.access, begin=page, end=page + 4095)
    delivered = []

    def result(vm, _address, _width, _data):
        assert card.config == card.initial and card.word(TMSLOW) & CORE_RESET
        token, success, networks, count = [vm.reg_read(reg) for reg in (
            UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
        )]
        entries = []
        for i in range(count):
            entry = bytes(vm.mem_read(networks + 40 * i, 40))
            entries.append((entry[:33].split(b"\0", 1)[0], int.from_bytes(entry[36:40], "little")))
        delivered.append((token, success, entries))
        vm.reg_write(UC_ARM_REG_PC, vm.reg_read(UC_ARM_REG_LR))

    callback = symbols["nx_wlan_scan_result"]
    vm.hook_add(UC_HOOK_CODE, result, begin=callback, end=callback)
    vm.reg_write(UC_ARM_REG_SP, end - 16)
    vm.reg_write(UC_ARM_REG_LR, end)
    vm.reg_write(UC_ARM_REG_R0, request)
    vm.emu_start(symbols["nx_board_wlan_scan"], end, count=3_000_000)
    assert vm.reg_read(UC_ARM_REG_PC) == end
    assert card.config == card.initial and not card.attribute and card.readback is None
    assert card.word(TMSLOW) & CORE_RESET and card.word(MACCTL) == 0
    assert not card.psm_running and card.psm_starts == 1 and card.analog[-1] == 0xf4
    ucode = bytearray(image_asset(image, symbols, "ucode"))
    for offset, branch in PASSIVE_EDITS.items():
        ucode[offset:offset+8] = branch
    assert card.uploaded == [word for word, in iter_unpack(">I", ucode[8:])]
    lines = card.uart.decode("ascii").splitlines()
    if request and mode == "ready":
        assert delivered == [(request, 1, [(b"Open radio", 0), (b"Secured radio", 1)])]
        assert not any("Open radio" in line or "Secured radio" in line for line in lines)
    elif request:
        assert delivered == [(request, 0, [])]
    else:
        assert not delivered
    if mode == "bad_rf":
        assert not card.tuned and not card.resumed
        assert "WLAN RF ID 0x8205ffff" in lines and lines[-1] == "WLAN passive scan failed"
    elif mode in ("bad_suspend", "bad_receive"):
        assert card.tuned == [6, 1] and card.resumed == [1]
        assert "WLAN RX channel failed 0x00000001" in lines and lines[-1] == "WLAN passive scan failed"
    elif mode == "oem":
        assert card.tuned == [6] + list(range(1, 14)) * 2 and card.suspended == 26
        assert "WLAN OEM RX fallback" in lines and "WLAN channels 0x0000001a" in lines
        assert "WLAN SPROM board flags 0x00008000" in lines and "WLAN open: OEM profile" in lines
    else:
        assert card.tuned == [6] + list(range(1, 14)) and card.resumed == list(range(1, 14))
        assert card.suspended == 13
        assert "WLAN channels 0x0000000d" in lines and "WLAN passive scan complete" in lines
        if mode == "ready":
            for metric in ("RX frames 0x00000003", "RX dropped 0x00000001", "RX accepted 0x00000003",
                           "networks 0x00000002"):
                assert "WLAN " + metric in lines, lines
            if not request:
                assert "WLAN open: Open radio" in lines and "WLAN secured: Secured radio" in lines
        else:
            assert "WLAN networks 0x00000000" in lines and "WLAN OEM RX skipped: SPROM unavailable" in lines


def verify_entropy(image, symbols, mode):
    class EntropyCard(ReceiveCard):
        def __init__(self):
            super().__init__("ready")
            self.samples = []

        def window(self, offset, read, value):
            if not self.attribute and read and offset + 0x800 * self.config[MEMSEG] == 0x65A:
                assert self.analog[-1] == 0 and not self.word(MACCTL) & MAC_ENABLED
                assert self.tuned == [6] and self.psm_starts == 1
                # Synthetic register values exercise transport and health
                # checks without making claims about the chip's entropy.
                word = (len(self.samples) + 1) * 0x9E37 & 0xFFFF
                if mode == "stuck":
                    word = 0xFFFF
                if mode == "fixed_bit":
                    word &= 0x7FFF
                self.samples.append(word)
                return word
            return super().window(offset, read, value)

    card = EntropyCard()
    vm = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    vm.ctl_set_cpu_model(UC_CPU_ARM_926)
    vm.reg_write(UC_ARM_REG_CPSR, 0xD3)
    start, end = symbols["__runtime_start"], symbols["__stack_top"]
    vm.mem_map(start, end - start)
    copy = symbols["__runtime_load"] - ENTRY
    size = symbols["__runtime_end"] - start
    vm.mem_write(start, image[copy:copy + size])
    for base in (GPIO, WINDOW, UART):
        page = base & ~4095
        vm.mem_map(page, 4096)
        vm.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, card.access, begin=page, end=page + 4095)
    output = end - 1024
    unchanged = bytes([0xA5]) * 128
    vm.mem_write(output, unchanged)

    def call(name):
        vm.reg_write(UC_ARM_REG_SP, end - 2048)
        vm.reg_write(UC_ARM_REG_LR, end)
        vm.reg_write(UC_ARM_REG_R0, output)
        vm.emu_start(symbols[name], end, count=3_000_000)
        assert vm.reg_read(UC_ARM_REG_PC) == end
        return vm.reg_read(UC_ARM_REG_R0)

    def poll():
        return call("nx_board_wlan_entropy_poll")

    cancel = "nx_board_wlan_entropy_cancel"
    if mode == "restart":
        assert poll() == 0 and len(card.samples) == 1
        call(cancel)
        assert card.config == card.initial and card.word(TMSLOW) & CORE_RESET
        assert card.analog[-1] == 0xF4 and vm.mem_read(output, 128) == unchanged
        # Reset the modeled card counters after the completed lease, while
        # retaining the running firmware and its acquisition state.
        card.__init__()

    for _ in range(64):
        result = poll()
        if result:
            break
        assert vm.mem_read(output, 128) == unchanged
    success = mode in ("ready", "restart")
    assert result == (1 if success else 2)
    expected = pack("<64H", *card.samples) if success else unchanged
    assert vm.mem_read(output, 128) == expected
    assert len(card.samples) == (5 if mode == "stuck" else 64)
    assert card.config == card.initial and card.word(TMSLOW) & CORE_RESET
    assert card.analog[-1] == 0xF4 and not card.resumed
    if cancel in symbols:
        call(cancel)
    assert poll() == 2 and vm.mem_read(output, 128) == expected


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="directory built with WLAN firmware assets")
    parser.add_argument("--nm", default="llvm-nm-21")
    args = parser.parse_args()
    image = (args.build / "openNoxon.bin").read_bytes()
    symbols = load_symbols(args.nm, args.build / "openNoxon.elf")
    for mode in ("ready", "empty", "oem", "bad_rf", "bad_suspend", "bad_receive"):
        verify(image, symbols, mode)
    verify(image, symbols, "ready", request=42)
    verify(image, symbols, "bad_receive", request=43)
    print("ARM926 passive WLAN: TX branches, analog wake, channels 1–13, suspend, FCS and COR teardown passed")
    if "nx_board_wlan_entropy_poll" in symbols:
        for mode in ("ready", "stuck", "fixed_bit"):
            verify_entropy(image, symbols, mode)
        print("ARM926 D11 RNG: serialized LAN lease, raw output, stuck/fixed bits, and no TX passed")
        if "nx_board_wlan_entropy_cancel" in symbols:
            verify_entropy(image, symbols, "restart")
            print("ARM926 D11 RNG: cancel restores the lease and permits a fresh collection")


if __name__ == "__main__":
    main()
