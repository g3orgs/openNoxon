#!/usr/bin/env python3
"""Run station setup, filtered RX, TX status, and teardown as linked ARM code."""

from argparse import ArgumentParser
from pathlib import Path
from struct import iter_unpack, pack, unpack_from
from zlib import crc32

from test_bcm4318_start import AHB_COUNTER, CORE_RESET, DMA_RX, IRQ, MACCTL, PSM_RUN, TMSLOW, StartCard, image_asset
from test_boot import ENTRY, UART, load_symbols
from test_wlan_passive import (ANALOG, CHANNEL, PASSIVE_MAC, PHY_ADDRESS, PHY_DATA, RF_ADDRESS, RF_LOW, RXCTL,
                               SPROM_ADDR_HIGH, SPROM_ADDR_LOW, SPROM_CTL, SPROM_DATA_LOW, SPROM_DATA_HIGH,
                               ReceiveCard, beacon)
from test_wlan_probe import COR, GPIO, MEMSEG, WINDOW
from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MEM_READ, UC_MODE_ARM
from unicorn.arm_const import (UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1,
                               UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP, UC_CPU_ARM_926)


STA = bytes.fromhex("022122232425")
AP = bytes.fromhex("021112131415")
TXCTL, TXDATA, TXSTAT0, TXSTAT1 = 0x310, 0x314, 0x170, 0x174
MAC_MODE_ACTIVE = 0xc4020503


class StationCard(ReceiveCard):
    def __init__(self, rf_init=False, fail_b6=False, candidate_scan=False, cold_sprom=False):
        super().__init__("ready" if candidate_scan else "station")
        self.rf_init = rf_init
        self.fail_b6 = fail_b6
        self.candidate_scan = candidate_scan
        self.cold_sprom = cold_sprom
        self.rf_writes = []
        self.b6_start = None
        self.b6_ticks = 0
        self.rf[0x7a] = 0x9000
        self.phys[0x02] = 0xaaff
        self.phys[0x400] = 5
        self.sprom[0x48:0x4e] = b"".join(bytes(reversed(STA[i:i+2])) for i in range(0, 6, 2))
        self.sprom[0x5d] = 0x20
        self.sprom[-2] = 2
        crc = 0xff
        for byte in self.sprom[:-1]:
            crc ^= byte
            for _ in range(8):
                crc = (crc >> 1) ^ (0xab if crc & 1 else 0)
        self.sprom[-1] = crc ^ 0xff
        self.status = 0
        self.record_status = True
        self.filters = {}
        self.template = {}
        self.sent = bytearray()
        self.commits = 0

    def access(self, vm, access, address, width, value, data):
        if address == AHB_COUNTER and self.b6_start is not None:
            assert access == UC_MEM_READ and width == 4
            vm.mem_write(address, self.ticks.to_bytes(4, "little"))
            self.ticks = (self.ticks + 128) & 0xFFFFFFFF
            return
        super().access(vm, access, address, width, value, data)

    def window(self, offset, read, value):
        if self.attribute and SPROM_CTL <= offset <= SPROM_ADDR_HIGH:
            assert not self.accessed and not self.writes and not self.leases
            self.accessed = True
            if offset == SPROM_ADDR_HIGH:
                assert not read and not value
            elif offset == SPROM_ADDR_LOW:
                assert not read and value < 128 and value % 2 == 0
                self.sprom_at = value
            elif offset == SPROM_CTL:
                if read:
                    if self.cold_sprom:
                        self.cold_sprom = False
                        return 0xff
                    return 8
                assert value == 2
            else:
                assert read and offset in (SPROM_DATA_LOW, SPROM_DATA_HIGH)
                return self.sprom[self.sprom_at + (offset == SPROM_DATA_HIGH)]
            return
        ready = self.leases == 2 and not self.attribute and bool(self.config[COR] & 1)
        reg = offset + 0x800 * self.config[MEMSEG]
        if ready and read:
            if reg == RF_LOW and self.fail_b6 and self.regs[RF_ADDRESS] == 0xfc:
                return 0xffff
            if reg in (TXSTAT0, TXSTAT0 + 2):
                return (self.status >> (16 if reg & 2 else 0)) & 0xffff
            if reg == TXSTAT1:
                assert self.status
                return 0x123
            if reg == TXSTAT1 + 2:
                assert self.status
                self.status = 0
                return 0
        return super().window(offset, read, value)

    def write_d11(self, reg, value):
        if self.version_end is None:
            StartCard.write_d11(self, reg, value)
            return
        if reg in (MACCTL, MACCTL + 2) and not self.candidate_scan:
            old = self.word(MACCTL)
            self.regs[reg] = value
            now = self.word(MACCTL)
            self.psm_running = bool(now & PSM_RUN)
            if reg == MACCTL and old & 1 and not now & 1:
                self.suspended += 1
                self.irq_reason |= 1
            if reg == MACCTL and now & 1:
                assert not old & 1 and self.irq_reason & 1
                assert self.word(DMA_RX) == 0x100
                channel = self.tuned[-1]
                assert self.shm[0xa0 // 2] == channel
                if now == PASSIVE_MAC | 1:
                    assert self.filters == {0x20: [0]*3, 0x23: [0]*3}
                    if channel == 1:
                        self.frames.append(beacon(b"Other AP", 1, secured=True))
                    if channel == 13:
                        self.frames.append(beacon(b"Last AP", 13))
                else:
                    assert now == MAC_MODE_ACTIVE and channel == 11
                    if not self.resumed:
                        assert self.tuned == ([6, 13, 6, 11] if self.rf_init else [6, 11])
                    assert self.filters == {0x20: list(unpack_from("<3H", STA)),
                                            0x23: list(unpack_from("<3H", AP))}
                self.resumed.append(channel)
            return
        if reg == RF_LOW and self.regs[RF_ADDRESS] == 0x50:
            if value == 0x23:
                assert self.tuned[-1] == 13
                self.b6_start = self.ticks
            elif self.b6_start is not None:
                self.b6_ticks = (self.ticks - self.b6_start) & 0xFFFFFFFF
                self.b6_start = None
        if reg in (RF_LOW, PHY_DATA, ANALOG, CHANNEL):
            address = self.regs[RF_ADDRESS if reg == RF_LOW else PHY_ADDRESS] if reg in (RF_LOW, PHY_DATA) else None
            self.rf_writes.append((reg, address, value))
        if reg in (CHANNEL, RF_LOW, PHY_DATA, ANALOG, IRQ, IRQ + 2, RXCTL, RXCTL + 2, MACCTL, MACCTL + 2):
            super().write_d11(reg, value)
            return
        StartCard.write_d11(self, reg, value)
        if reg == 0x420:
            assert value in (0x20, 0x23)
            self.filters[value] = []
        if reg == 0x422:
            self.filters[self.regs[0x420]].append(value)
        if reg == 0x136:
            self.template[self.word(0x130)] = self.word(0x134).to_bytes(4, "little")
        if reg == TXDATA + 2:
            assert self.word(MACCTL) == MAC_MODE_ACTIVE
            ctl = self.word(TXCTL)
            assert ctl & 0x80 and not ctl & 0x10
            byte_lanes = ctl & 0xf
            assert byte_lanes in (1, 3, 7, 15)
            self.sent.extend(self.word(TXDATA).to_bytes(4, "little")[:byte_lanes.bit_count()])
        if reg == TXCTL + 2 and self.word(TXCTL) & 0x10:
            self.commits += 1
            cookie, = unpack_from("<H", self.sent, 0x4c)
            assert (cookie >> 12) == 2
            if self.record_status:
                self.status = (cookie << 16) | 0x1003


class Radio:
    def __init__(self, build, symbols, card):
        self.symbols = symbols
        self.image = (build / "openNoxon.bin").read_bytes()
        self.vm = vm = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        vm.ctl_set_cpu_model(UC_CPU_ARM_926)
        vm.reg_write(UC_ARM_REG_CPSR, 0xD3)
        start, self.end = symbols["__runtime_start"], symbols["__stack_top"]
        vm.mem_map(start, self.end - start)
        copy = symbols["__runtime_load"] - ENTRY
        size = symbols["__runtime_end"] - start
        vm.mem_write(start, self.image[copy:copy + size])
        for address in (GPIO, WINDOW, UART):
            page = address & ~4095
            vm.mem_map(page, 4096)
            vm.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, card.access, begin=page, end=page + 4095)
        self.work = self.end - 8192

    def call(self, name, *args):
        return self.call_symbol("nx_board_wlan_" + name, *args)

    def call_symbol(self, name, *args):
        self.vm.reg_write(UC_ARM_REG_SP, self.end - 16)
        self.vm.reg_write(UC_ARM_REG_LR, self.end)
        for reg, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2), args):
            self.vm.reg_write(reg, value)
        self.vm.emu_start(self.symbols[name], self.end, count=3_000_000)
        assert self.vm.reg_read(UC_ARM_REG_PC) == self.end
        return self.vm.reg_read(UC_ARM_REG_R0)


def verify_scan_slices(radio, card):
    results = []

    def result(vm, _address, _width, _data):
        token, success, networks, count = [vm.reg_read(reg) for reg in (
            UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
        )]
        assert count <= 16
        entries = []
        for i in range(count):
            entry = bytes(vm.mem_read(networks + 40 * i, 40))
            entries.append((entry[:33].split(b"\0", 1)[0], int.from_bytes(entry[36:40], "little")))
        results.append((token, success, entries))
        vm.reg_write(UC_ARM_REG_PC, vm.reg_read(UC_ARM_REG_LR))

    callback = radio.symbols["nx_wlan_scan_result"]
    radio.vm.hook_add(UC_HOOK_CODE, result, begin=callback, end=callback)
    for channel in range(1, 14):
        assert not results
        assert radio.call("scan_slice", 42, channel) == 1, (channel, bytes(card.uart))
        assert card.suspended == 2 * channel
        assert card.resumed[-2:] == [channel, 11] and card.tuned[-2:] == [channel, 11]
        assert card.word(MACCTL) == MAC_MODE_ACTIVE and card.psm_running
        assert card.psm_starts == 1 and card.leases == 2 and card.config[COR] & 1
        assert card.commits == 1 and not card.frames
    assert results == [(42, 1, [(b"Other AP", 1), (b"Last AP", 0)])]


def verify_station(build, symbols, live_scan):
    card = StationCard()
    radio = Radio(build, symbols, card)
    vm, work = radio.vm, radio.work
    vm.mem_write(work, AP)
    assert radio.call("set_rf_init", 0) == 1
    assert radio.call("set_rx_antenna", 2) == 1
    assert radio.call("link_start", 11, work, work + 8) == 1, bytes(card.uart)
    assert radio.call("set_ofdm", 0) == 0
    assert radio.call("set_rf_init", 1) == 0
    assert radio.call("set_station_channel", 6) == 0
    assert radio.call("set_rx_antenna", 2) == 0
    assert radio.call("set_cck_tx", 1) == 0
    assert bytes(vm.mem_read(work + 8, 6)) == STA
    assert card.filters == {0x20: list(unpack_from("<3H", STA)), 0x23: list(unpack_from("<3H", AP))}
    assert b"".join(card.template[i] for i in (0x20, 0x24, 0x28)) == STA + AP
    assert card.rf[0x43] == 0x1e and card.phys[0x60] & 0x3c == 0x20
    assert card.rf[0x5D] == 0xFA and card.shm[0x64 // 2] == 14
    assert 0x50 not in card.rf and 0x805 not in card.phys
    assert card.phys[0x401] & 0x180 == 0x80 and card.phys[0x49B] == 0x00DC
    ucode = image_asset(radio.image, symbols, "ucode")
    assert card.uploaded == [word for word, in iter_unpack(">I", ucode[8:])]

    # Auth request to the selected AP, with one trailing byte for the lane test.
    auth = bytes.fromhex("b0003700") + AP + STA + AP + bytes.fromhex("3012000001000000") + b"\x39"
    vm.mem_write(work + 128, bytes(4) + auth[4:])
    assert radio.call("link_send", work + 128, len(auth)) == 1  # Association request.
    assert card.sent[110:] == bytes(4) + auth[4:] and card.commits == 1
    # Even a completed hardware TX still belongs to the scheduler until polled.
    if live_scan:
        assert radio.call("scan_slice", 42, 1) == 0xffffffff
    assert not card.suspended and card.tuned == [6, 11] and card.status
    assert radio.call("link_tx_poll", work + 256) == 3
    assert bytes(vm.mem_read(work + 256, 8)) == bytes.fromhex("0120230101000001")
    if live_scan:
        verify_scan_slices(radio, card)
    # The same station must still filter RX and complete another TX.
    vm.mem_write(work + 128, auth[:4] + STA + auth[10:])
    assert radio.call("link_send", work + 128, len(auth)) == 4  # Foreign BSSID.
    assert card.commits == 1

    card.frames += [beacon(b"Adjacent", 10), beacon(b"Selected AP", 11)]
    assert radio.call("link_receive", work + 256) == 2
    assert radio.call("link_receive", work + 256) == 1
    pointer, length = unpack_from("<II", vm.mem_read(work + 256, 8))
    assert b"Selected AP" in vm.mem_read(pointer, length)

    card.record_status = False
    card.sent.clear()
    vm.mem_write(work + 128, auth)
    assert radio.call("link_send", work + 128, len(auth)) == 1
    # The board keeps a pending TX alive. The scheduler owns the deadline.
    for _ in range(60):
        assert radio.call("link_tx_poll", work + 256) == 2
    cookie, = unpack_from("<H", card.sent, 0x4c)
    card.status = (cookie << 16) | 0x1003
    assert radio.call("link_tx_poll", work + 256) == 3
    radio.call("link_stop")
    assert card.config == card.initial and card.word(TMSLOW) & CORE_RESET
    assert card.word(MACCTL) == 0 and card.analog[-1] == 0xf4


def verify_rf_init(build, symbols, fail=False):
    card = StationCard(rf_init=True, fail_b6=fail, cold_sprom=not fail)
    radio = Radio(build, symbols, card)
    radio.vm.mem_write(radio.work, AP)
    assert radio.call("set_cck_tx", 1) == 1
    assert radio.call("link_start", 11, radio.work, radio.work + 8) == int(not fail), bytes(card.uart)
    assert (b"WLAN SPROM retry" in card.uart) == (not fail)
    assert radio.call("set_rf_init", 0) == int(fail)
    assert 2999 <= card.b6_ticks < 3300  # 74.9568 MHz, 128 ticks per modeled timer read.
    writes = card.rf_writes
    base = [(PHY_DATA, 0x802, 0x100), (PHY_DATA, 0x42b, 0x2000),
            (PHY_DATA, 0x5b, 0), (PHY_DATA, 0x5c, 0), (CHANNEL, None, 72),
            (RF_LOW, 0x50, 0x20), (RF_LOW, 0x50, 0x23)]
    if not fail:
        base.append((RF_LOW, 0x7c, 3))
    base.append((RF_LOW, 0x50, 0x20))
    if not fail:
        base.append((RF_LOW, 0x7a, 0x907f))
    base.append((CHANNEL, None, 37))
    if fail:
        assert card.tuned == [6, 13, 6] and not card.resumed
        assert 0x805 not in card.phys and 0x43 not in card.rf
        assert b"WLAN OEM B6 analog setup failed" in card.uart
    else:
        base.extend([(PHY_DATA, 0x14, 0x200), (PHY_DATA, 0x2a, 0x88c2), (PHY_DATA, 0x38, 0x668),
                     (PHY_DATA, 0x02, 0xaac4), (ANALOG, None, 0), (PHY_DATA, 0x42b, 0x2800),
                     (PHY_DATA, 0x805, 0x3230), (CHANNEL, None, 62), (RF_LOW, 0x43, 0x1e)])
        assert card.phys[0x60] & 0x3c == 0x20 and card.shm[0x64 // 2] == 14
        auth = bytes.fromhex("b0000000") + AP + STA + AP + bytes.fromhex("0000000001000000")
        radio.vm.mem_write(radio.work + 128, auth)
        assert radio.call("link_send", radio.work + 128, len(auth)) == 1
        assert card.sent[104:110] == bytes.fromhex("0a0410010000")
        assert card.sent[112:114] == bytes.fromhex("3a01")
        assert radio.call("link_tx_poll", radio.work + 256) == 3
        radio.call("link_stop")
    position = 0
    for write in base:
        position = writes.index(write, position) + 1
    assert card.config == card.initial and card.word(TMSLOW) & CORE_RESET
    assert card.word(MACCTL) == 0 and card.analog[-1] == 0xf4


class ColdCandidateCard(ReceiveCard):
    def __init__(self):
        super().__init__("ready")
        self.card_missing = True

    def window(self, offset, read, value):
        result = super().window(offset, read, value)
        if self.card_missing and self.attribute and offset == 0 and read:
            self.card_missing = False
            return 0xff
        return result


def verify_candidate(build, symbols, pinned=0, rf_init=False):
    card = (StationCard(rf_init=True, candidate_scan=True) if rf_init else
            ColdCandidateCard() if pinned else ReceiveCard("ready"))
    if pinned:
        card.scan_order = (pinned,)
    radio = Radio(build, symbols, card)
    accepted = []

    def check(vm, _address, _width, _data):
        length = vm.reg_read(UC_ARM_REG_R2)
        mpdu = bytes(vm.mem_read(vm.reg_read(UC_ARM_REG_R1), length))
        accepted.append(mpdu)
        vm.reg_write(UC_ARM_REG_R0, int(b"Open radio" in mpdu))
        vm.reg_write(UC_ARM_REG_PC, vm.reg_read(UC_ARM_REG_LR))

    radio.vm.hook_add(UC_HOOK_CODE, check, begin=radio.work, end=radio.work)
    assert radio.call("set_station_channel", 14) == 0
    assert radio.call("set_station_channel", pinned) == 1
    assert radio.call("set_rf_init", int(rf_init)) == 1
    assert radio.call("find", radio.work, 0) == 1
    assert len(accepted) == 1 and b"Open radio" in accepted[0]
    expected_channels = [pinned] if pinned else list(range(1, 7))
    assert card.resumed == expected_channels and card.suspended == len(expected_channels)
    if rf_init:
        assert card.tuned == [6, 13, 6, pinned] and card.phys[0x805] == 0x3230
    elif pinned:
        assert b"WLAN D11 probe retry, status 0x00000000" in card.uart
    assert card.config == card.initial and card.word(TMSLOW) & CORE_RESET


def access_point_beacon(ssid, bssid, corrupt=False):
    # WPA2-PSK/CCMP beacon in the same BCM4318 RX record used by a passive scan.
    rsn = bytes.fromhex("30140100000fac040100000fac040100000fac020000")
    payload = (bytes.fromhex("80000000ffffffffffff") + bssid + bssid + bytes(10) +
               pack("<HH", 100, 0x11) + bytes((0, len(ssid))) + ssid +
               bytes.fromhex("010482848b96030106") + rsn)
    wire = bytes.fromhex("0a0000000000") + payload + pack("<I", crc32(payload) ^ int(corrupt))
    header = pack("<10H", len(wire), 0, 0, 60, 0, 0, 0, 0, 0, (12 + 5 * (6 - 1)) << 3 | 2)
    return list(iter_unpack("<I", header + wire + bytes(-len(wire) % 4)))


def verify_same_channel_access_points(build, symbols):
    ssid = b"Shared test network"
    first = AP
    second = bytes.fromhex("021112131416")
    corrupted = bytes.fromhex("021112131417")

    class SameChannelCard(StationCard):
        def write_d11(self, reg, value):
            previous = len(self.resumed)
            super().write_d11(reg, value)
            if len(self.resumed) != previous and self.resumed[-1] == 6:
                self.frames[:] = [access_point_beacon(ssid, first),
                                  access_point_beacon(ssid, first),
                                  access_point_beacon(ssid, corrupted, corrupt=True),
                                  access_point_beacon(ssid, second)]

    card = SameChannelCard(rf_init=True, candidate_scan=True)
    radio = Radio(build, symbols, card)
    assert radio.call("set_station_channel", 1) == 1
    radio.vm.mem_write(radio.work, ssid + b"\0")
    entries = radio.work + 64
    assert radio.call_symbol("nx_wlan_link_scan_aps", radio.work, entries, 3) == 2, bytes(card.uart)
    result = bytes(radio.vm.mem_read(entries, 16))
    # nx_wlan_access_point is six BSSID bytes followed by channel and current.
    assert {result[:8], result[8:]} == {first + bytes((6, 0)), second + bytes((6, 0))}
    assert card.resumed == list(range(1, 14)) and not card.frames
    assert card.config == card.initial and card.word(TMSLOW) & CORE_RESET


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--nm", default="llvm-nm-21")
    parser.add_argument("--live-scan", action="store_true")
    args = parser.parse_args()
    symbols = load_symbols(args.nm, args.build / "openNoxon.elf")
    assert ("nx_board_wlan_scan_slice" in symbols) == args.live_scan
    verify_station(args.build, symbols, args.live_scan)
    verify_rf_init(args.build, symbols)
    verify_rf_init(args.build, symbols, fail=True)
    verify_candidate(args.build, symbols)
    verify_candidate(args.build, symbols, pinned=6)
    verify_candidate(args.build, symbols, pinned=6, rf_init=True)
    verify_same_channel_access_points(args.build, symbols)
    mode = "linked scan slices" if args.live_scan else "LAN-only scanning"
    print(f"ARM926 WLAN station: B6, SPROM, PIO, delayed ACK, cold retry, {mode}, same-channel APs passed")


if __name__ == "__main__":
    main()
