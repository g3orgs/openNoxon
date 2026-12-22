#!/usr/bin/env python3
"""Exercise the linked ARM926 I2S and DAC control routines."""

from argparse import ArgumentParser
from pathlib import Path

from test_boot import ENTRY, load_symbols
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM
from unicorn.arm_const import (
    UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
    UC_ARM_REG_SP, UC_CPU_ARM_926,
)


SILICON, UART, CLOCK, PORT = 0xE0000000, 0xE0002000, 0xE0007000, 0xE000C000
AV, PTU, COUNTER, GPIO = 0xE0010000, 0xE0012000, 0xE001B000, 0xFFFF0000
MATRIX, LLC = 0xE0013000, 0xB3000000
DAC_RESET, DAC_MUTE = 0x10, 0x20
POWERED_UP = 0x2000
PORT_ON, PORT_RUNNING = 1, 1 << 24
PORT_4, PORT_4_INTERFACE_0 = 0x10, 0x10000
# MISC, DIV, REF_DIV, RATE. All digital profiles use the same initial filter.
DIGITAL_PLL = {
    15: (0x80000402, 0x1000, 0, 0x5E626),
    16: (0x80000005, 0x1000, 1, 0x5E626),
    17: (0x80000400, 0x3720, 5, 0x5E626),
    19: (0x80000400, 0x3720, 5, 0),
}


class AudioRegisters:
    def __init__(self, mode):
        self.mode = mode
        self.profile = 0
        self.values = {
            SILICON + 0x44: 0x17, CLOCK + 0x14: 0x32101, CLOCK + 0x18: 0x53D00,
            CLOCK + 0x1C: 0x320000, CLOCK + 0x28: 0x84, CLOCK + 0x844: 0x12000000,
            CLOCK + 0x2C0: 0x93850, CLOCK + 0x2C8: 0x00120002,
            CLOCK + 0x580: 0x80000000, AV + 0x00: 0x08, AV + 0x10: 0x02000000,
            MATRIX + 12: 0xabcdefff,
            AV + 0x100: 0x1000, AV + 0x804: 0x1D, PTU + 0x00: 0x12000000,
            PTU + 0xFF8: 0x04041301, COUNTER + 0x14: 0x82012345, COUNTER + 0x64: 0x1506,
        }
        self.direction = 0xFFFFF
        self.pins = 0x1028
        self.ticks = 0
        self.linear_ticks = 0
        self.linear_running = True
        self.enabled_since = 0
        self.reset_begin = 0
        self.reset_done = False
        self.reset_release = 0
        self.running = False
        self.sync = False
        self.writes = []
        self.log = bytearray()

    def read(self, _vm, offset, width, base):
        assert width == 4
        address = base + offset
        if address == COUNTER + 0x20:
            self.ticks += 100000
            return self.ticks
        if address == COUNTER + 4:
            if self.linear_running and self.values.get(LLC + 0x48, 0) & 0x10000000 and self.values[COUNTER + 0x64] & 1:
                self.linear_ticks += 16
            return self.linear_ticks
        if address == COUNTER + 0x24:
            return self.ticks * 24576000 // 33554432 % 24576000
        if address == GPIO + 0x230:
            return self.ticks * 74956800 // 33554432
        if address == UART + 0x2C:
            return 0
        if address == GPIO + 0x400:
            return self.direction
        if address == GPIO + 0x408:
            if self.reset_release and self.ticks - self.reset_release < 250000:
                return self.pins & ~DAC_RESET
            return self.pins
        if address == PORT + 0x808:
            return int(self.sync)
        if address == PORT:
            on = self.values.get(PORT, 0)
            return on | (PORT_RUNNING if on and self.running else 0)
        return self.values.get(address, 0)

    def write(self, _vm, offset, width, value, base):
        assert width == 4
        address = base + offset
        if base == UART:
            assert address == UART + 0x30
            self.log.append(value)
            return
        self.writes.append((address, value))
        if base == GPIO:
            assert value in (DAC_RESET, DAC_MUTE, DAC_RESET | DAC_MUTE, POWERED_UP)
            if offset == 0x400 + 4:
                if value == POWERED_UP:
                    assert not self.pins & (DAC_RESET | DAC_MUTE)
                self.direction &= ~value
            elif offset == 0x400 + 12:
                self.pins &= ~value
            else:
                assert offset == 0x400 + 8
                if value == DAC_RESET and self.mode != "reset_stalled":
                    assert self.pins & (DAC_MUTE | POWERED_UP) == POWERED_UP
                    assert self.values[PTU + 0x20] == 0x4040403E
                    assert self.ticks - self.enabled_since >= 335544
                    self.pins |= value
                    self.reset_release = self.ticks
                elif value == DAC_MUTE:
                    assert self.running and self.sync and self.pins & DAC_RESET
                    self.pins |= value
                elif value == POWERED_UP:
                    assert not self.pins & (DAC_RESET | DAC_MUTE)
                    self.pins |= value
            return
        if address == CLOCK + 0x28:
            assert value in (0x16, 0x11)
            value |= self.values[address]
        if address == CLOCK + 0x20:
            assert value == 0x10 and self.values[CLOCK + 0x28] & 0x96 == 0x96
            self.reset_begin = self.ticks
        if address == CLOCK + 0x24:
            assert value == 0x10 and self.values[CLOCK + 0x20] == 0x10
            assert self.ticks - self.reset_begin >= 33554
            self.values[CLOCK + 0x20] = 0
            self.reset_done = True
        if address == CLOCK + 0x190:
            if self.profile not in DIGITAL_PLL:
                assert value == 0x80008000
            value &= ~0x8000
        if address == CLOCK + 0x1C0:
            assert value == 0x8005E626 or (
                self.profile in DIGITAL_PLL and value == DIGITAL_PLL[self.profile][-1])
            value = 0 if self.mode == "dco_stalled" else value
        if address == CLOCK + 0x590 and self.mode == "delay_stalled":
            value ^= 1
        if address == PORT + 8 and self.mode == "edge_stalled":
            value ^= 1 << 24
        if address == LLC + 0x48:
            assert value == 0x10000008 and self.values[CLOCK + 0x28] == 0x97
            assert self.values[CLOCK + 0x1C] == 0x322400
            assert self.values[CLOCK + 0x340] == 0x8020E666
            assert self.values[CLOCK + 0x344] == 0x00120F08
            assert self.values[CLOCK + 0x348] == 0x00120002
        if address == COUNTER + 0x64:
            assert self.values[LLC + 0x48] == 0x10000008
            assert self.values[COUNTER + 0x14] == 0x82000000
            assert self.values[CLOCK + 0x30C] == 0xDA
        if address == PTU + 0x20 and value == 0x4040403E and self.mode == "route_stalled":
            value = 0x40404040
        if address == PORT and value:
            assert self.reset_done and self.values[COUNTER + 0x64] == 0x1303
            assert value == PORT_ON and not self.pins & DAC_MUTE
            if self.pins & DAC_RESET:
                assert self.profile in (11, 14, 17, 18, 19)
            assert self.values[CLOCK + 0x1C8] == (0x00130004 if getattr(self, "profile", 0) == 9 else 0x00130002)
            assert self.values[AV] == (0x18 if getattr(self, "activate_first", False) else 0x08)
            self.enabled_since = self.ticks
        self.values[address] = value


def verify(image, symbols, mode):
    model = AudioRegisters(mode)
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
    for base in (SILICON, UART, CLOCK, PORT, AV, PTU, COUNTER, GPIO, MATRIX, LLC):
        vm.mmio_map(base, 4096, model.read, base, model.write, base)

    def call(name, value=0):
        vm.reg_write(UC_ARM_REG_SP, end - 16)
        vm.reg_write(UC_ARM_REG_LR, end)
        vm.reg_write(UC_ARM_REG_R0, value)
        vm.emu_start(symbols[name], end, count=500000)
        assert vm.reg_read(UC_ARM_REG_PC) == end
        return vm.reg_read(UC_ARM_REG_R0)

    assert call("nx_av_init", 48000) == 0 and not model.writes
    configured = mode in ("ready", "reset_stalled")
    assert call("nx_av_init", 44100) == configured
    if not configured:
        assert not model.pins & (DAC_RESET | DAC_MUTE)
        assert model.values[AV + 0x100] == 0x1000
        assert b"AV unavailable" in model.log
        return

    assert not model.pins & (DAC_RESET | DAC_MUTE)
    assert model.values[MATRIX + 12] == 0xabcdef30
    assert not call("nx_av_release_dac")
    assert model.values[CLOCK + 0x1C] == 0x322400
    assert model.values[CLOCK + 0x28] == 0x97
    assert model.values[CLOCK + 0x190] == 0x80000000
    assert model.values[CLOCK + 0x1C4] == 0x00120F08
    assert [model.values[CLOCK + offset] for offset in range(0x580, 0x594, 4)] == [0x1000, 8, 64, 2, 0xFC]
    assert [model.values[PORT + offset] for offset in (0x08, 0x0C, 0x10, 0x20)] == [0x22, 0x10, 0, 1]
    assert model.values[PTU] == 0x12000022
    assert model.values[PTU + 4] == 0x3D13 and model.values[PTU + 8] == 0x1C
    assert model.values[AV + 0x10] == 0x02010002
    assert model.values[AV + 0x100] == 0x1000 | PORT_4_INTERFACE_0
    assert model.values[CLOCK + 0x2C0] == 0x93850 and model.values[CLOCK + 0x2C8] == 0x00120002
    assert model.values[COUNTER + 0x64] == 0x1303

    # A running counter must survive repeated playback without retuning.
    writes_before = len(model.writes)
    call("nx_av_counter_start")
    assert model.writes[writes_before:] == [(CLOCK + 0x28, 0x11)]
    assert model.linear_ticks > 0

    if mode == "ready":
        for advancing in (True, False):
            model.linear_running = advancing
            model.log.clear()
            writes_before = len(model.writes)
            call("nx_av_counter_report")
            assert len(model.writes) == writes_before
            first = model.log.decode().splitlines()[0]
            assert first.startswith("CTR delta ")
            result = dict(pair.split("=") for pair in first.split()[2:])
            assert int(result["ms"], 16) == 12
            assert bool(int(result["1394lin"], 16)) == advancing
            assert int(result["ethlin"], 16) > 0 and int(result["timer"], 16) > 0
            assert b"llc=10000008" in model.log and b"DCO3 factor=8020e666" in model.log
        model.linear_running = True

    assert call("nx_av_synced") == 0
    model.sync = True
    call("nx_av_mute", 0)
    assert not model.pins & DAC_MUTE
    model.running = True
    assert call("nx_av_release_dac")
    assert not call("nx_av_synced")
    model.ticks += 21 * 33555
    if mode == "reset_stalled":
        assert not call("nx_av_synced")
        call("nx_av_mute", 0)
        assert not model.pins & DAC_MUTE
        call("nx_av_stop")
        return
    assert call("nx_av_synced") == 1
    call("nx_av_mute", 0)
    assert model.pins & DAC_MUTE
    call("nx_av_stop")
    assert model.writes[-6:] == [
        (GPIO + 0x40C, DAC_MUTE), (AV + 0x100, 0x1000), (PORT, 0),
        (AV, 0x08), (PTU + 0x20, 0x40404040), (GPIO + 0x40C, DAC_RESET),
    ]
    assert not model.pins & (DAC_RESET | DAC_MUTE)
    assert model.pins & POWERED_UP
    assert call("nx_av_synced") == 0
    assert call("nx_av_init", 44100) == 1
    assert not call("nx_av_port_profile", 1)
    assert not call("nx_av_port_format", 1)
    assert call("nx_av_hold_output")
    assert model.values[AV] == 8 and model.values[AV + 0x100] == 0x1000
    assert not call("nx_av_digital_sync")
    call("nx_av_stop")
    assert not call("nx_av_port_profile", 20)
    for profile in (*range(1, 20), 0):
        model.values[AV + 0x10] = 0
        model.profile = profile
        model.activate_first = profile == 3
        assert call("nx_av_port_profile", profile)
        if profile == 19:
            # Detect skipped ACCU initialization and loss of prior PLL state.
            model.values[CLOCK + 0x1AC] = 0x1234
        begin = len(model.writes)
        assert call("nx_av_init", 44100)
        route = {2: 0, 8: 0x1400, 18: 0x1140, 19: 0x1140}
        assert model.values[CLOCK + 0x580] == route.get(profile, 0x1040 if profile >= 12 else 0x1000)
        assert model.values[CLOCK + 0x584] == (4 if profile == 9 else 8)
        assert model.values[CLOCK + 0x588] == 64
        assert model.values[CLOCK + 0x58C] == (1 if profile == 9 else 2)
        assert model.values[CLOCK + 0x590] == 0xFC
        assert model.values[PORT + 8] == 0x22 | ((profile - 3) << 16 if 4 <= profile <= 6 else 0)
        assert model.values[AV + 0x10] == (0x02010002 if profile == 1 else 0x10002)
        assert not model.pins & DAC_MUTE
        assert bool(model.pins & DAC_RESET) == (profile in (10, 11, 14, 17, 18, 19))
        assert bool(model.values[PORT]) == (profile not in (7, 11, 13, 14, 16, 17, 18, 19))
        call("nx_av_packet_ready")
        assert model.values[PORT] == PORT_ON
        if profile >= 12:
            ops = model.writes[begin:]
            assert ops.index((AV + 0x100, 0x11000)) < ops.index((AV, 0x18))
            assert not any(addr in (PTU + 4, PTU + 8) for addr, _ in ops)
        if profile in DIGITAL_PLL:
            misc, div, ref_div, rate = DIGITAL_PLL[profile]
            assert model.values[CLOCK + 0x190] == misc
            assert model.values[CLOCK + 0x180] == div
            assert model.values[CLOCK + 0x184] == ref_div
            assert [model.values[CLOCK + reg] for reg in (0x188, 0x18C, 0x1A0, 0x1A4, 0x1A8, 0x1AC)] == [
                7, 0xA8, 0x100, 0xE6AD, 0xF1BD4, 0]
            assert model.values[CLOCK + 0x1C0] == rate
        elif profile == 18:
            assert (CLOCK + 0x1C0, 0x8005E626) in ops
            assert not any(CLOCK + 0x1A0 <= addr <= CLOCK + 0x1AC for addr, _ in ops)
        if profile == 19:
            # 6921 changes filter coefficients under HOLD only after sync.
            # Preserve the live accumulator, without writing even a copy.
            model.ticks += 21 * 33555
            model.values[CLOCK + 0x1AC] = 0x345678
            model.values[CLOCK + 0x194] = 4
            begin = len(model.writes)
            for model.running, model.sync in ((False, True), (True, False)):
                assert not call("nx_av_release_dac")
                assert len(model.writes) == begin
            model.running = model.sync = True
            model.values[CLOCK + 0x194] = 0
            assert not call("nx_av_release_dac")
            assert len(model.writes) == begin
            model.values[CLOCK + 0x194] = 4
            assert call("nx_av_release_dac")
            assert not model.pins & DAC_MUTE
            assert model.writes[begin:] == [
                (CLOCK + 0x1C8, 0x10130002), (CLOCK + 0x1A0, 0x100),
                (CLOCK + 0x1A4, 0x7A30), (CLOCK + 0x1A8, 0xF8671),
                (CLOCK + 0x1C8, 0x00130002), (GPIO + 0x408, DAC_RESET),
            ]
            assert model.values[CLOCK + 0x1AC] == 0x345678
            model.ticks += 21 * 33555
            assert call("nx_av_synced")
        call("nx_av_stop")
        assert model.values[CLOCK + 0x190] == 0x80000000
        assert model.values[CLOCK + 0x1C0] == 0x8005E626
        if profile == 19:
            assert model.values[CLOCK + 0x1AC] == 0x1234
            assert model.values[CLOCK + 0x1A4] == model.values[CLOCK + 0x1A8] == 0
        assert model.values[AV + 0x10] == 0x10002

    delays = (0xFC, 0xFA, 0xFE, 0xF8, 0xF7, 0xFF, 0x00, 0x04, 0x08, 0x10)
    for index in (*range(1, len(delays)), 0):
        begin = len(model.writes)
        assert call("nx_av_word_strobe_delay", index)
        assert not call("nx_av_word_strobe_delay", len(delays))
        assert not call("nx_av_word_strobe_delay", 0xFFFFFFFF)
        assert len(model.writes) == begin
        assert call("nx_av_init", 44100)
        assert model.values[PORT + 8] == 0x22
        assert [model.values[CLOCK + off] for off in (0x584, 0x588, 0x58C)] == [8, 64, 2]
        assert model.values[CLOCK + 0x590] & 0xFF == delays[index]
        assert not model.pins & DAC_MUTE
        begin = len(model.writes)
        assert not call("nx_av_word_strobe_delay", (index + 1) % len(delays))
        assert len(model.writes) == begin
        call("nx_av_stop")

    formats = (0x22, 0x02, 0x32, 0x12, 0x20, 0x00, 0x30, 0x10,
               0x01000022, 0x01000002)
    assert not call("nx_av_port_format", len(formats))
    assert not call("nx_av_port_format", 0xFFFFFFFF)
    for index, kind in enumerate(formats):
        assert call("nx_av_port_format", index)
        assert call("nx_av_init", 44100)
        assert model.values[PORT + 8] == kind
        assert [model.values[CLOCK + offset] for offset in (0x584, 0x588, 0x58C, 0x590)] == [8, 64, 2, 0xFC]
        assert not model.pins & DAC_MUTE
        call("nx_av_stop")


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--nm", default="llvm-nm-21")
    args = parser.parse_args()
    symbols = load_symbols(args.nm, args.build / "openNoxon.elf")
    image = (args.build / "openNoxon.bin").read_bytes()
    for mode in ("ready", "dco_stalled", "delay_stalled", "edge_stalled",
                 "route_stalled", "reset_stalled"):
        verify(image, symbols, mode)
    print("Standalone ARM926 I2S formats, word-strobe delays, PTU and DAC register model passed.")


if __name__ == "__main__":
    main()
