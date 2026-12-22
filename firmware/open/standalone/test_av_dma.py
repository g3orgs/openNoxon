#!/usr/bin/env python3
"""Exercise the linked ARM926 audio transport with a packet-consuming DMA model."""
from argparse import ArgumentParser
from pathlib import Path
import struct

from test_boot import ENTRY, load_symbols
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM
from unicorn.arm_const import (
    UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
    UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP, UC_CPU_ARM_926,
)

DMA, PTU, CTR, TG, TIMER = 0xB5000000, 0xE0012000, 0xE001B000, 0xE0007000, 0xFFFF0000
FLAG = 1 << 30
SOURCE, TICKS = 0x601FF000, 24576000
AHB0, AHB1, AHB1_SOURCE = 0x00500000, 0x00510000, 0x00512000
PACED_CYCLES = {9: 8, 10: 4, 11: 16, 12: 32, 13: 2, 14: 1}


class Device:
    def __init__(self, mode):
        self.mode = mode
        self.registers = {0x804: FLAG, 0x824: FLAG}
        self.packets = []
        self.pending = 0
        self.clock = TICKS - 50002
        self.ptu_fill = 0
        self.abort = 0
        self.gate = 0x32
        self.reset = 0
        self.reset_released = False
        self.write_pending = 0
        self.profile = 0
        self.fifo = {}
        self.ahb1_samples = [0] * 18
        self.fifo_reads = []
        self.flip = {}
        self.wrong_ptr = False
        self.manual_clock = False
        self.clock_reads = 0
        self.dma_pause = 0

    @property
    def fast(self):
        return 0x8004 if self.profile == 2 else 0x8000

    def fifo_read(self, _vm, offset, width, bank):
        end = 0x2B90 if self.profile == 6 else 0x33DC
        assert width == 4 and not offset % 4 and 0x2AE0 <= offset <= end
        assert bank == (AHB1 if self.profile in (7, 8) else AHB0)
        self.fifo_reads.append(offset)
        return self.fifo.get(bank + offset, 0) ^ self.flip.get(offset, 0)

    def ahb_write(self, _vm, offset, width, value, bank):
        assert self.profile in (1, 8) and bank == AHB1 and width == 4
        assert 0x2000 <= offset < 0x2048 and offset % 4 == 0
        self.ahb1_samples[(offset - 0x2000) // 4] = value

    def timer(self, _vm, offset, width, _data):
        assert width == 4
        if self.mode == "missing_1394":
            assert offset == 4  # Paced profiles must refuse all fallback clocks.
            return 0
        clock = {"ahb": 0x230, "eth": 0x24, "no_clock": -1}.get(self.mode, 4)
        if offset != clock and not (self.profile == 5 and offset == 0x24):
            return 0
        self.clock_reads += 1
        if not self.manual_clock:
            self.clock += 1
        return self.clock

    def gate_write(self, _vm, offset, width, value, _data):
        assert width == 4
        if offset == 0x28:
            self.gate |= value
        elif offset == 0x20:
            assert self.gate & 4 and value == 0xF00000
            self.reset |= value
        else:
            assert offset == 0x24 and self.reset == value == 0xF00000
            if self.mode != "reset":
                self.reset &= ~value
                self.reset_released = True

    def gate_read(self, _vm, offset, width, _data):
        assert width == 4 and offset in (0x20, 0x28)
        return self.gate if offset == 0x28 else self.reset

    def ptu_read(self, _vm, offset, width, _data):
        assert width == 4
        return {0x20: 0x40404040 if self.mode == "route" else 0x4040403E,
                0x800: 0 if self.ptu_fill else 0x10000,
                0x820: self.ptu_fill, 0xC24: self.abort}[offset]

    def read(self, vm, offset, width, _data):
        assert width == 4 and self.gate & 4 and self.reset_released
        r = self.registers
        if offset >= 0x8000:
            assert offset == self.fast
        if offset == self.fast and self.pending and self.mode != "stuck":
            self.pending -= 1
            if not self.pending:
                r[offset] &= ~0x800
                if self.mode != "ignored":
                    self.write_pending = 3
        if offset == 0x47D8 and self.write_pending:
            self.write_pending -= 1
            if not self.write_pending:
                packet = (tuple(self.ahb1_samples) if r[0x47C8] == AHB1_SOURCE
                          else struct.unpack("<18I", vm.mem_read(r[0x47C8], 72)))
                self.packets.append(packet)
                bank = AHB1 if r[0x47DC] & 0x8000 else AHB0
                pos = r[0x47D0] & 0xFFFF
                start, end = r[0x47D4] & 0xFFFF, r[0x47D4] >> 16
                for word in packet:
                    assert start <= pos <= end
                    self.fifo[bank + pos] = word
                    pos = start if pos == end else pos + 4
                r[0x47D0] = (r[0x47D0] & 0xFFFF0000) | pos
                r[0x47D8] = (r[0x47D8] + 0x2000) & ~0x40000
                r[0x804] = 0
                self.ptu_fill = 8
                if self.mode in ("immediate", "paced", "timing"):
                    self.consume(1)
                    self.ptu_fill = 0
                if self.dma_pause:
                    self.clock = (self.clock + self.dma_pause) % TICKS
                    self.dma_pause = 0
        if offset == 0x57C0 and self.mode == "readback":
            return 0
        if offset == 0x47D0 and self.wrong_ptr:
            return 0xFFFFFFFF
        return r.get(offset, 0)

    def write(self, _vm, offset, width, value, _data):
        assert width == 4 and self.gate & 4 and self.reset_released
        r = self.registers
        if offset == 0x834:
            assert value == FLAG
            r[0x824] &= ~FLAG
        elif offset == self.fast:
            if value & 0x800:
                assert value == 0x83E and not self.pending and not r[0x824] & FLAG
                self.pending = 3
            else:
                self.pending = 0
        elif offset == 0x47C8:
            assert not self.pending and not self.write_pending
            if self.profile in (1, 8):
                assert value == AHB1_SOURCE
            else:
                assert 0x60200000 <= value <= 0x602FFFFF - 71
            assert value % 32 == 0
        elif 0x5000 <= offset < 0x5C00:
            assert offset % 32 == 0 and value == ((offset - 0x5000) // 32) * 0x10001
        else:
            assert offset in (0x10, 0x30, 0x5C, 0x60, 0x70, 0x804, 0x824) or (
                0x47C0 <= offset <= 0x47DC and offset % 4 == 0)
        r[offset] = value

    def consume(self, count):
        r = self.registers
        flags = r[0x47D8]
        assert count <= ((flags >> 13) - flags) & 31
        r[0x47D8] = (flags & ~31) | ((flags + count) & 31)
        start, end = r[0x47D4] & 0xFFFF, r[0x47D4] >> 16
        pos = start + ((r[0x47D0] >> 16) - start + count * 72) % (end + 4 - start)
        r[0x47D0] = (pos << 16) | (r[0x47D0] & 0xFFFF)
        if (flags >> 13) & 31 == r[0x47D8] & 31:
            r[0x804] = FLAG


def verify(image, symbols, mode):
    d = Device(mode)
    vm = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    vm.ctl_set_cpu_model(UC_CPU_ARM_926)
    vm.reg_write(UC_ARM_REG_CPSR, 0xD3)
    start, stack = symbols["__runtime_start"], symbols["__stack_top"]
    vm.mem_map(start, stack - start)
    vm.mem_map(0x60200000, 0x100000)
    for bank in (AHB0, AHB1):
        vm.mmio_map(bank, 0x10000, d.fifo_read, bank, d.ahb_write, bank)
    copy = symbols["__runtime_load"] - ENTRY
    vm.mem_write(start, image[copy:copy + symbols["__runtime_end"] - start])
    vm.mmio_map(TG, 4096, d.gate_read, None, d.gate_write, None)
    vm.mmio_map(DMA, 0x9000, d.read, None, d.write, None)
    vm.mmio_map(PTU, 4096, d.ptu_read, None, None, None)
    for base in (CTR, TIMER):
        vm.mmio_map(base, 4096, d.timer, None, None, None)

    def call(name, *values):
        vm.reg_write(UC_ARM_REG_SP, stack - 16)
        vm.reg_write(UC_ARM_REG_LR, stack)
        regs = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
        for reg, value in zip(regs, values):
            vm.reg_write(reg, value)
        vm.emu_start(symbols["nx_av_dma_" + name], stack, count=200000)
        assert vm.reg_read(UC_ARM_REG_PC) == stack
        return vm.reg_read(UC_ARM_REG_R0)

    assert not call("init", 48000)
    metrics = call("metrics")

    def snapshot():
        return struct.unpack("<7I", vm.mem_read(metrics + 56, 28))

    def timing_stats():
        return struct.unpack("<3I", vm.mem_read(metrics + 84, 12))

    def pcm_stats():
        return struct.unpack("<4I", vm.mem_read(metrics + 96, 16))

    def pcm_probe():
        return struct.unpack("<4I", vm.mem_read(metrics + 112, 16))

    if mode == "gain":
        def pack(sample, gain, fine):
            divisor = 128 if fine else 32768
            value = (abs(sample) * gain + divisor // 2) // divisor
            if not fine:
                value *= 256
            return 0x40000000 | ((-value if sample < 0 else value) & 0xFFFFFF)

        values = [-32768, 32767, -1, 1, 0, -64, 64, 63, 65, -32767, -16384,
                  16384, -50, 50, -1025, 1025]
        vm.mem_write(SOURCE, struct.pack("<16h", *values))
        assert not call("write_pcm", SOURCE, 8, 328, 1)
        assert call("init", 44100)
        assert not call("write_pcm", SOURCE, 8, 32769, 0)
        assert not call("write_pcm", SOURCE, 8, 0xFFFFFFFF, 1)
        assert not call("write_pcm", 0, 8, 328, 1)
        assert not call("write_pcm", SOURCE, 7, 328, 1)
        assert not d.packets
        for fine in (0, 1):
            for gain in (0, 1, 64, 328, 5827, 16384, 32767, 32768):
                assert call("write_pcm", SOURCE, 8, gain, fine)
                assert d.packets[-1][2:] == tuple(pack(x, gain, fine) for x in values)
                assert pcm_probe() == (len(d.packets), gain, 24 if fine else 16, 0x8000)
                assert pcm_stats()[:2] == (pack(-32768, gain, fine),) * 2
                assert pcm_stats()[3] == 0
                if gain == 32768:
                    assert call("write", SOURCE, 8)
                    assert d.packets[-2][2:] == d.packets[-1][2:]
        call("stop")
        # A silent pre-roll must leave the signal probe armed. The last
        # word of packet 3 wraps inside the 180-byte diagnostic FIFO.
        for profile, silent, fault in ((6, 2, ""), (7, 31, ""), (8, 32, ""),
                                       (0, 37, "corrupt"), (0, 1, "pointer"), (5, 1, "")):
            d.profile = profile
            d.fifo_reads.clear()
            d.flip.clear()
            d.wrong_ptr = False
            assert call("profile", profile) and call("init", 44100)
            vm.mem_write(SOURCE, bytes(32))
            for _ in range(silent):
                assert call("write", SOURCE, 8)
                d.consume(1)
            assert d.fifo_reads == [0x2AE0, 0x2AE4, 0x2AE8]
            assert pcm_stats() == (0, 0, 0, 0)
            assert pcm_probe() == (0, 0, 0, 0)
            d.fifo_reads.clear()
            length = 180 if profile == 6 else 32 * 72
            offsets = [0x2AE0 + (silent * 72 + 4*i) % length for i in range(18)]
            vm.mem_write(SOURCE, struct.pack("<16h", *([0]*15 + [-12345])))
            if fault == "corrupt":
                d.flip = {offsets[i]: 1 for i in (0, 1, 2, 17)}
            d.wrong_ptr = fault == "pointer"
            assert call("write_pcm", SOURCE, 8, 328, 1)
            d.consume(1)
            expected = pack(-12345, 328, True)
            if profile == 5:
                assert d.packets[-1][2:] == (0x40000000,) * 16
                assert pcm_stats() == (0, 0, 0, 0) and not d.fifo_reads
            elif d.wrong_ptr:
                assert pcm_stats() == (expected, 0, offsets[-1], 1 << 18)
                assert not d.fifo_reads
            else:
                assert d.fifo_reads == offsets
                actual = expected ^ int(bool(d.flip))
                assert pcm_stats() == (expected, actual, offsets[-1], 0x38001 if d.flip else 0)
            before = pcm_stats()
            d.fifo_reads.clear()
            assert call("write_pcm", SOURCE, 8, 328, 1)
            d.consume(1)
            assert pcm_stats() == before and not d.fifo_reads
            if profile != 5:
                # Gain-only and precision-only updates re-arm a single
                # probe on the next audible packet. Keep earlier faults.
                assert pcm_probe() == (silent + 1, 328, 24, 0xCFC7)
                d.flip.clear()
                d.wrong_ptr = False
                vm.mem_write(SOURCE, bytes(32))
                assert call("write_pcm", SOURCE, 8, 33, 1)
                d.consume(1)
                assert pcm_stats() == before and not d.fifo_reads
                vm.mem_write(SOURCE, struct.pack("<16h", 64, -20143, *([1] * 14)))
                for n, (gain, fine) in enumerate(((33, 1), (33, 0), (0, 0), (33, 0))):
                    d.fifo_reads.clear()
                    assert call("write_pcm", SOURCE, 8, gain, fine)
                    d.consume(1)
                    assert len(d.fifo_reads) == 18
                    assert pcm_probe() == (silent + 4 + n, gain, 24 if fine else 16, 0xB151)
                    word = pack(-20143, gain, fine)
                    assert pcm_stats() == (word, word, d.fifo_reads[3], before[3])
                    assert word == d.packets[-1][3]
                if fault == "corrupt":
                    d.wrong_ptr = True
                    d.fifo_reads.clear()
                    assert call("write_pcm", SOURCE, 8, 130, 0)
                    assert not d.fifo_reads and pcm_stats()[3] == before[3] | (1 << 18)
            call("stop")
        return

    if mode == "profiles":
        vm.mem_write(SOURCE, bytes(64))
        for i in (*range(9), 0):
            d.profile = i
            assert call("profile", i)
            assert not call("profile", 15) and not call("profile", 0xFFFFFFFF)
            for _ in range(2):  # Profile persists across stop/init.
                assert call("init", 44100)
                assert not call("profile", (i + 1) % 9) and not call("init", 44100)
                assert snapshot() == (0,) * 7
                assert call("writable") == (16 if i == 6 else 240)
                r = d.registers
                assert r[0x10] == (5 if i == 3 else 13)
                assert r[0x47D4] == (0x2B902AE0 if i == 6 else 0x33DC2AE0)
                assert r[0x47DC] == (0x8048 if i in (7, 8) else 0x48)
                clock = int.from_bytes(vm.mem_read(metrics + 36, 4), "little")
                assert clock == (CTR + 0x24 if i == 5 else CTR + 4)
                d.fifo_reads.clear()
                if i == 5:  # Even nonzero input must produce silence.
                    vm.mem_write(SOURCE, bytes([0x7F]) * 64)
                assert call("write", SOURCE, 16)
                vm.mem_write(SOURCE, bytes(64))
                assert r[d.fast] == 0x3E and call("writable") == (0 if i == 6 else 224)
                assert d.fifo_reads == [0x2AE0, 0x2AE4, 0x2AE8]
                stamp = (d.clock + (49152 if i == 4 else 24576)) % TICKS
                assert d.packets[-2] == (0x26000044, stamp) + (0x40000000,) * 16
                assert snapshot() == (0x26000044, stamp, 0x40000000, stamp,
                                      0x20202080, 0x2AE02B28, r[0x47C8])
                d.consume(2)
                d.ptu_fill = 0
                assert call("drained")
                call("stop")
                call("stop")
        return
    if mode == "missing_1394":
        profiles = (*PACED_CYCLES, 6) if "nx_av_dma_timing" in symbols else PACED_CYCLES
        for i in profiles:
            assert call("profile", i)
            if "nx_av_dma_timing" in symbols:
                assert call("timing", 6144, 98304)
            assert not call("init", 44100)
            call("stop")
        return
    if mode == "oem_paced":
        d.profile = 6
        first, steady = 6144, 12288
        assert call("profile", 6)
        assert not call("timing", 3071, steady)
        assert call("timing", first, steady) and call("init", 44100)
        assert not call("timing", first, steady)
        r = d.registers
        assert r[0x47D4] == 0x2B902AE0 and r[0x47DC] == 72
        d.manual_clock = True
        anchor = d.clock = TICKS - 1000

        def stamp(n):
            return (anchor + first + n * 8 * TICKS // 44100) % TICKS

        vm.mem_write(SOURCE, bytes(64))
        assert call("writable") == 8 and call("write", SOURCE, 8)
        assert call("writable") == 8 and call("write", SOURCE, 8)
        assert not call("writable") and not call("write", SOURCE, 8)
        d.consume(1)

        # A slot is free, but the third packet still lies outside the SYT window.
        due = (stamp(2) - steady) % TICKS
        d.clock = (due - 1) % TICKS
        assert not call("writable")
        d.clock = due
        d.fifo_reads.clear()
        samples = [-32768, 32767, 1, -1, 0, 32, -32, 1024,
                   -1024, 23, -23, 512, -512, 64, -64, 12345]
        vm.mem_write(SOURCE, struct.pack("<16h", *samples))
        assert call("writable") == 8 and call("write", SOURCE, 8)

        # Nine words before the physical end, nine after the wrap. Neither
        # the pending packet nor storage outside the 180-byte FIFO is touched.
        offsets = list(range(0x2B70, 0x2B94, 4)) + list(range(0x2AE0, 0x2B04, 4))
        expected = (0x26000044, stamp(2)) + tuple(0x40000000 | ((s & 0xFFFF) << 8)
                                                 for s in samples)
        assert d.packets[2] == expected
        assert tuple(d.fifo[AHB0 + offset] for offset in offsets) == expected
        assert tuple(d.fifo[AHB0 + offset] for offset in range(0x2B28, 0x2B70, 4)) == d.packets[1]
        assert set(d.fifo) == set(range(AHB0 + 0x2AE0, AHB0 + 0x2B94, 4))
        assert d.fifo_reads == offsets and r[0x47D0] & 0xFFFF == 0x2B04
        assert pcm_stats() == (0x40800000, 0x40800000, offsets[2], 0)
        assert pcm_probe() == (3, 32768, 16, 0x8000)

        d.clock = (stamp(4) - steady) % TICKS
        assert not call("writable")  # The hardware limit wins even when both SYTs are due.
        d.consume(2)
        assert call("writable") == 16 and not call("write", SOURCE, 24)
        assert call("writable") == 16 and call("write", SOURCE, 16)
        assert not call("writable")
        assert [p[:2] for p in d.packets] == [(0x26000044, stamp(n)) for n in range(5)]
        assert timing_stats() == (first, steady, 0)
        call("stop")
        return
    if mode == "timing":
        vm.mem_write(SOURCE, bytes(960))
        for i in (0, 1, 2, 3, 4, 5, 7, 8):
            assert call("profile", i) and not call("timing", 6144, 24576)
        assert call("profile", 13)

        def offset(n):
            return n * TICKS * 8 // 44100

        def start():
            d.manual_clock = False
            d.clock = TICKS - 50002
            assert call("init", 44100) and timing_stats() == (0, 0, 0)
            assert not call("timing", 6144, 24576)
            d.manual_clock = True
            assert call("writable") == 8
            # Scheduling the first presentation must wait for actual submission.
            d.clock = TICKS - 3000
            assert call("write", SOURCE, 8)
            return d.clock

        for first, steady in ((3072, 3072), (98304, 98304), (6144, 12288),
                              (6201, 23700), (6144, 98304), (3072, 98304)):
            assert call("timing", first, steady)
            for bad in ((0, 0), (3071, 3072), (6144, 6143),
                        (3072, 98305), (0xFFFFFFFF, 0xFFFFFFFF)):
                assert not call("timing", *bad)
            anchor = start()
            assert d.packets[-1][1] == (anchor + first) % TICKS
            assert timing_stats() == (first, first, 0)
            # The first DMA write must return before filling the larger
            # window so the caller can start its AV port immediately.
            count = sum(first + offset(n) <= steady for n in range(1, 30))
            assert call("writable") == count * 8
            if count:
                assert call("write", SOURCE, count * 8)
                assert [p[1] for p in d.packets[-count:]] == [
                    (anchor + first + offset(n)) % TICKS for n in range(1, count + 1)]
            assert call("poll") and not call("writable")
            for n in range(count + 1, 180):
                stamp = (anchor + first + offset(n)) % TICKS
                d.clock = (stamp - steady - 1) % TICKS
                assert call("poll") and not call("writable")
                d.clock = (stamp - steady) % TICKS
                assert call("writable") == 8 and call("write", SOURCE, 8)
                assert d.packets[-1][1] == stamp
            assert timing_stats() == (first, steady, 0)

            # The original offer is still valid for space but the first
            # SYT has expired. Recover once, keeping the whole burst bounded.
            stamp = (anchor + first + offset(180)) % TICKS
            d.clock = (stamp - 1) % TICKS
            space = call("writable")
            assert 8 <= space <= 240
            d.clock = (stamp + 1) % TICKS
            assert call("write", SOURCE, space)
            count = space // 8
            assert [p[1] for p in d.packets[-count:]] == [
                (d.clock + first + offset(n)) % TICKS for n in range(count)]
            assert first + offset(count - 1) <= steady
            assert timing_stats() == (first, steady, 1)
            assert not call("drained")
            d.clock = (d.clock + first + offset(count) + 1) % TICKS
            assert call("drained") and call("writable") == 8
            assert call("poll") and call("writable") == 8
            assert timing_stats() == (first, steady, 1)  # Queries never count slips.
            assert call("write", SOURCE, 8)
            assert timing_stats() == (first, steady, 2)
            assert struct.unpack("<I", vm.mem_read(metrics + 12, 4)) == (2,)
            call("stop")

        # stop/init retains the last override. A gap during a single
        # burst should affect only the packets beyond the missed deadline.
        anchor = start()
        assert d.packets[-1][1] == (anchor + 3072) % TICKS
        assert call("writable") >= 24
        d.dma_pause = 15000
        assert call("write", SOURCE, 24)
        assert [p[1] for p in d.packets[-3:]] == [
            (anchor + 3072 + offset(1)) % TICKS, (d.clock + 3072) % TICKS,
            (d.clock + 3072 + offset(1)) % TICKS]
        assert timing_stats() == (3072, 3072 + offset(1), 1)
        call("stop")
        # Even reselecting the same profile drops both override values.
        assert call("profile", 13)
        anchor = start()
        assert d.packets[-1][1] == (anchor + 6144) % TICKS
        assert not call("writable")
        call("stop")
        return
    if mode in ("paced", "paced_full"):
        vm.mem_write(SOURCE, bytes(960))
        for i, cycles in PACED_CYCLES.items():
            lead = cycles * 3072
            d.profile = i
            d.clock = TICKS - 50002
            d.manual_clock = False
            assert call("profile", i) and call("init", 44100)
            assert int.from_bytes(vm.mem_read(metrics + 36, 4), "little") == CTR + 4
            d.manual_clock = True
            anchor = d.clock
            assert call("writable") == 8 and not call("write", SOURCE, 16)
            assert call("write", SOURCE, 8)
            assert d.packets[-1][1] == (anchor + lead) % TICKS
            assert call("poll") and not call("writable") and not call("drained")
            if mode == "paced_full":
                # A physically full queue takes priority over elapsed time.
                for n in range(1, 30):
                    d.clock = (anchor + n * TICKS * 8 // 44100) % TICKS
                    assert call("writable") == 8 and call("write", SOURCE, 8)
                d.clock = (d.clock + 100000) % TICKS
                assert not call("writable") and not call("write", SOURCE, 8)
                d.consume(30)
                d.ptu_fill = 0
                call("stop")
                continue
            # PTU immediately consumes each packet. The hardware clock
            # alone should then set the long-run rate, even across wrap.
            for n in range(1, 260):
                due = n * TICKS * 8 // 44100
                d.clock = (anchor + due - 1) % TICKS
                assert call("poll") and not call("writable")
                d.clock = (anchor + due) % TICKS
                reads = d.clock_reads
                assert call("writable") == 8 and call("write", SOURCE, 8)
                assert d.clock_reads == reads + 1
                assert d.packets[-1][1] == (anchor + lead + due) % TICKS
            # A small scheduling gap recovers all due packets within the
            # requested lead. A missed presentation time re-anchors once.
            gap = lead - 1
            due = 260 * TICKS * 8 // 44100
            d.clock = (anchor + due + gap) % TICKS
            count = sum(n * TICKS * 8 // 44100 <= due + gap for n in range(260, 290))
            assert call("writable") == 8 * count and call("write", SOURCE, 8 * count)
            assert [p[1] for p in d.packets[-count:]] == [
                (anchor + lead + n * TICKS * 8 // 44100) % TICKS for n in range(260, 260 + count)]
            assert not call("writable")
            assert struct.unpack("<5I", vm.mem_read(metrics, 20)) == (
                260 + count, (260 + count) * 8, 0, 0, 0)
            d.clock = (d.clock + 200000) % TICKS
            assert call("drained") and call("writable") == 8 and call("poll")
            assert call("write", SOURCE, 8)
            assert d.packets[-1][1] == (d.clock + lead) % TICKS
            assert struct.unpack("<5I", vm.mem_read(metrics, 20)) == (
                261 + count, (261 + count) * 8, 0, 1, 0)
            call("stop")
            assert not call("write", SOURCE, 8)
        return
    if mode == "eth_missing":
        assert call("profile", 5)
        assert not call("init", 44100)
        call("stop")
        assert call("profile", 0) and call("init", 44100)
        call("stop")
        return
    if mode in ("route", "no_clock", "readback", "reset"):
        assert not call("init", 44100)
        call("stop")
        assert not d.packets
        return
    assert call("init", 44100)
    clock = int.from_bytes(vm.mem_read(metrics + 36, 4), "little")
    assert clock == {"ahb": TIMER + 0x230, "eth": CTR + 0x24}.get(mode, CTR + 4), (mode, hex(clock))
    r = d.registers
    assert r[0x10] == 0xD and r[0x30] == 0xC00 and r[0x70] == 0x800
    assert [r[0x5000 + i * 32] for i in range(96)] == [i * 0x10001 for i in range(96)]
    assert d.gate == 0x36 and r[0x57C0] == 0x003E003E
    assert [r[0x47C0 + i * 4] for i in range(8)] == [
        0x2AE02AE0, 0xB4000001, r[0x47C8], 0, 0x2AE02AE0, 0x33DC2AE0, 0x20200080, 72]
    samples = [-32768, 32767, -1, 0, 1, -257, 512, -512]
    samples += [((i * 317 + 123) & 0xFFFF) - 32768 for i in range(472)]
    vm.mem_write(SOURCE, struct.pack("<480h", *samples))
    assert call("writable") == 240
    assert not call("write", SOURCE, 248) and not call("write", SOURCE, 7)
    if mode in ("stuck", "ignored"):
        stale = (0x26000044, 13, 0x40000000)
        d.fifo = {AHB0 + 0x2AE0 + i * 4: v for i, v in enumerate(stale)}
        assert not call("write", SOURCE, 8)
        assert not call("poll") and call("writable") == 0xFFFFFFFF
        assert struct.unpack("<5I", vm.mem_read(metrics, 20)) == (0, 0, 1, 0, 1)
        assert int.from_bytes(vm.mem_read(metrics + 20, 4), "little") == 0x20200080
        fast = int.from_bytes(vm.mem_read(metrics + 32, 4), "little")
        assert fast == (0x83E if mode == "stuck" else 0x3E)
        assert snapshot() == (*stale, (d.clock + 24576) % TICKS,
                              0x20200080, 0x2AE02AE0, r[0x47C8])
        call("stop")
        assert not d.pending and not d.packets
        return
    if mode == "immediate":
        for _ in range(2):
            assert call("write", SOURCE, 128)
        assert call("drained") and r[0x47D8] == 0x20200080
        assert struct.unpack("<5I", vm.mem_read(metrics, 20)) == (32, 256, 0, 0, 0)
        call("stop")
        return

    assert call("write", SOURCE, 128)
    assert call("writable") == 112 and call("write", SOURCE, 112)
    assert not call("writable") and not call("drained")
    for _ in range(10):
        d.consume(16)
        assert call("writable") == 128
        assert call("write", SOURCE, 128)
    assert len(d.packets) == 190
    assert d.fifo_reads == [0x2AE0, 0x2AE4, 0x2AE8] + list(range(0x2AE0, 0x2B28, 4))
    assert pcm_stats() == (0x40800000, 0x40800000, 0x2AE8, 0)
    assert snapshot() == (*d.packets[0][:3], d.packets[0][1],
                          0x20202080, 0x2AE02B28, r[0x47C8])
    expected_first = 0 if mode == "ahb" else d.clock
    assert d.packets[0][1] == (expected_first + 24576) % TICKS
    assert d.packets[0][2:6] == (0x40800000, 0x407FFF00, 0x40FFFF00, 0x40000000)
    offsets = list(range(16)) + list(range(14)) + list(range(16)) * 10
    for i, words in enumerate(d.packets):
        assert words[0] == 0x26000044
        expected = (d.packets[0][1] + i * TICKS * 8 // 44100) % TICKS
        assert words[1] == expected
        base = 16 * offsets[i]
        assert words[2:] == tuple(0x40000000 | ((x & 0xffff) << 8)
                                  for x in samples[base:base + 16])
    d.consume(30)
    assert not call("drained")
    d.ptu_fill = 0
    assert call("drained") == 1
    assert call("poll") and call("poll")
    assert struct.unpack("<5I", vm.mem_read(metrics, 20)) == (190, 1520, 0, 0, 0)
    vm.mem_write(SOURCE, bytes(32))
    assert call("write", SOURCE, 8)
    assert d.packets[-1][2:] == (0x40000000,) * 16
    assert struct.unpack("<5I", vm.mem_read(metrics, 20)) == (191, 1528, 0, 1, 0)
    d.abort = 1
    assert not call("poll") and not call("write", SOURCE, 8)
    call("stop")
    assert r[0x804] == r[0x824] == FLAG


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--nm", default="llvm-nm-21")
    args = parser.parse_args()
    image = (args.build / "openNoxon.bin").read_bytes()
    symbols = load_symbols(args.nm, args.build / "openNoxon.elf")
    if "nx_av_dma_init" not in symbols:
        parser.error("build the standalone target with BOARD_AUDIO=1")
    for mode in ("ready", "ahb", "eth", "route", "no_clock", "readback", "reset",
                 "stuck", "ignored", "immediate"):
        verify(image, symbols, mode)
    if "nx_av_dma_profile" in symbols:  # --gc-sections in non-diagnostic builds
        verify(image, symbols, "gain")
        print("ARM926 DMA S16/S24 gain, mute, rounding, FIFO wrap, live re-probe and sticky faults passed")
        verify(image, symbols, "profiles")
        verify(image, symbols, "eth_missing")
        print("ARM926 AV DMA profiles 0–8, both SRAM banks, restart, clock selection and forced silence passed")
        for mode in ("missing_1394", "paced", "paced_full"):
            verify(image, symbols, mode)
        print("ARM926 DMA profiles 9–14, 1394 SYT timing, immediate PTU, full FIFO and late recovery passed")
        if "nx_av_dma_timing" in symbols:
            verify(image, symbols, "timing")
            verify(image, symbols, "oem_paced")
            print("ARM926 DMA first/steady lead, stale offers, burst slips, timing reset and bounds passed")
            print("ARM926 paced OEM DMA 180-byte ring, two-packet limit, SYT and exact 72-byte PCM wrap passed")
    print("ARM926 AV DMA reset, FIFO sample, WrPkt progress, stereo packets, SYT wrap, backpressure, drain and faults passed")


if __name__ == "__main__":
    main()
