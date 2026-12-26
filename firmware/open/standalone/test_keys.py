#!/usr/bin/env python3
"""Exercise the standalone front-panel shift reader and NEC decoder on ARM926."""

from argparse import ArgumentParser
from pathlib import Path
from struct import pack, unpack

from test_boot import ENTRY, load_symbols
from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_ARM
from unicorn.arm_const import (
    UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
    UC_ARM_REG_R1, UC_ARM_REG_SP, UC_CPU_ARM_926,
)


GPIO = 0xFFFF0000
IR, DATA, CLOCK, LATCH = (1 << pin for pin in (6, 10, 11, 12))
RETURN, EVENT = 0x60200000, 0x601FF000
PRESS, HOLD, RELEASE = range(3)
UP, DOWN, LEFT, RIGHT, PLAY, PRESET_1 = 1, 2, 3, 4, 8, 14
OK, HOME, VOL_UP, VOL_DOWN, PREVIOUS, DIGIT_0 = 5, 7, 10, 11, 12, 21
STATIONS_KEY, SETTINGS_KEY, FAVORITES_KEY, SMILE, DISLIKE, INFO_KEY, PLAYER_KEY = range(31, 38)
POWER = 38
MENU, NOW_PLAYING, EDIT, ALARM_MENU, STANDBY = 0, 2, 8, 15, 19
ALARM_TEST_SYMBOLS = {"nx_alarm_configure", "nx_alarm_at", "nx_preset_assign"}


class KeyBoard:
    def __init__(self, clock_running):
        self.clock_running = clock_running
        self.clock_writes = []
        self.read_count = 0
        self.time_us = 0
        self.raw = 0
        self.latched = self.raw
        self.bit = 0
        self.ir_high = True
        self.latch = False
        self.clock = False
        self.logs = bytearray()
        self.directions = []

    def read(self, _vm, offset, width, _data):
        assert width == 4
        if offset == 0x230:
            if not self.clock_running:
                return 0
            self.read_count += 1
            return (0xFFD00000 + self.time_us * 749568 // 10000 + self.read_count) & 0xFFFFFFFF
        assert offset == 0x408
        data_high = self.latch and self.latched & (1 << self.bit)
        return (IR if self.ir_high else 0) | (DATA if data_high else 0)

    def write(self, _vm, offset, width, value, _data):
        assert width == 4
        if offset == 0x200:
            assert value == 0x1000
            self.clock_running = True
            self.clock_writes.append(value)
            return
        if offset in (0x400, 0x404):
            self.directions.append((offset, value))
            return
        assert offset in (0x408, 0x40C) and value & ~(CLOCK | LATCH) == 0
        high = offset == 0x408
        if value & LATCH:
            if high:
                assert not self.clock and not self.latch
                self.latched = self.raw
                self.bit = 0
            elif self.latch:
                assert not self.clock and self.bit == 24
            self.latch = high
        if value & CLOCK:
            if high and not self.clock and self.latch:
                self.bit += 1
            self.clock = high


def verify(image, symbols, *, clock_running):
    board = KeyBoard(clock_running)
    vm = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    vm.ctl_set_cpu_model(UC_CPU_ARM_926)
    vm.reg_write(UC_ARM_REG_CPSR, 0xD3)
    start = symbols["__runtime_start"]
    vm.mem_map(start, symbols["__stack_top"] - start)
    copy = symbols["__runtime_load"] - ENTRY
    amount = symbols["__runtime_end"] - start
    assert 0 < copy < len(image) and copy + amount <= len(image)
    vm.mem_write(start, image[copy:copy + amount])
    vm.mmio_map(GPIO, 4096, board.read, None, board.write, None)

    def return_from_stub(result):
        vm.reg_write(UC_ARM_REG_R0, result)
        vm.reg_write(UC_ARM_REG_PC, vm.reg_read(UC_ARM_REG_LR))

    def log(_vm, _address, _width, _data):
        address = vm.reg_read(UC_ARM_REG_R0)
        while byte := vm.mem_read(address, 1)[0]:
            board.logs.append(byte)
            address += 1
        return_from_stub(0)

    def millis(_vm, _address, _width, _data):
        return_from_stub(board.time_us // 1000)

    for name, hook in (("nx_board_log", log), ("nx_board_millis", millis)):
        address = symbols[name]
        vm.hook_add(UC_HOOK_CODE, hook, begin=address, end=address)

    def call(name, arg=EVENT, second=EVENT + 4):
        vm.reg_write(UC_ARM_REG_SP, RETURN - 16)
        vm.reg_write(UC_ARM_REG_LR, RETURN)
        vm.reg_write(UC_ARM_REG_R0, arg)
        vm.reg_write(UC_ARM_REG_R1, second)
        vm.emu_start(symbols[name], RETURN, count=100_000)
        assert vm.reg_read(UC_ARM_REG_PC) == RETURN
        return vm.reg_read(UC_ARM_REG_R0)

    def line(row, size, *, local=False):
        rows = EVENT + 64
        call("nx_local_lines" if local else "nx_lines", rows)
        address, = unpack("<I", vm.mem_read(rows + 4 * row, 4))
        return bytes(vm.mem_read(address, size))

    def run_ms(duration):
        events = []
        for _ in range(duration):
            board.time_us += 1000
            while call("nx_keys_poll"):
                events.append(unpack("<2I", vm.mem_read(EVENT, 8)))
        return events

    def edge(high, duration):
        board.time_us += duration
        board.ir_high = high
        call("nx_keys_sample")

    def send(frame, wait_us=100000, *, shifted_edge=None, shift_us=0):
        periods = [wait_us, 9000, 4500]
        for bit in range(32):
            periods.extend((560, 1690 if frame & (1 << bit) else 560))
        periods.append(560)
        if shifted_edge is not None:
            periods[shifted_edge] += shift_us
            if shifted_edge + 1 < len(periods):
                periods[shifted_edge + 1] -= shift_us
        for index, duration in enumerate(periods):
            edge(bool(index & 1), duration)

    def command(cmd, wait_us=82000):
        # A full frame takes ~68 ms. By default leave ~150 ms between
        # consecutive frames, below the 180 ms release timeout.
        send(((cmd ^ 255) << 24) | (cmd << 16) | 0xF304, wait_us)

    def full_repeat(cmd):
        # The physical handset sends complete copies about 108 ms apart.
        command(cmd, 39000)
        assert run_ms(1) == []

    def repeat_nec():
        edge(False, 95000)
        edge(True, 9000)
        edge(False, 2250)
        edge(True, 560)
        return run_ms(1)

    def hold():
        events = []
        for _ in range(6):
            events.extend(repeat_nec())
        events.extend(run_ms(190))
        return events

    call("nx_keys_init")
    assert board.clock_writes == ([] if clock_running else [0x1000])
    assert board.directions == [(0x400, IR | DATA), (0x404, CLOCK | LATCH)]
    call("nx_keys_init")
    assert len(board.directions) == 2
    assert run_ms(65) == []
    for mask, code in ((8, DOWN), (2, UP), (4, RIGHT), (1, LEFT),
                       (1 << 10, PLAY), (1 << 6, PRESET_1), (1 << 9, POWER)):
        board.raw = mask
        assert run_ms(108) == [(code, PRESS)]
        if code == PRESET_1:
            assert run_ms(630) == [(code, HOLD)]
        board.raw = 0
        assert run_ms(108) == [(code, RELEASE)]
    assert b"Keys: front raw 0x00000008\r\nKeys: front raw 0x00000000" in board.logs

    board.raw = (1 << 23) | (1 << 10) | (1 << 2)
    assert run_ms(108) == [(RIGHT, PRESS), (PLAY, PRESS)]
    assert run_ms(630) == [(RIGHT, HOLD), (PLAY, HOLD)]
    board.raw = 1 << 23
    assert run_ms(108) == [(RIGHT, RELEASE), (PLAY, RELEASE)]
    board.raw = 0
    assert run_ms(108) == []

    send(0xEB14F304)
    assert run_ms(1) == [(DOWN, PRESS)]
    events = hold()
    assert (DOWN, HOLD) in events and (DOWN, PRESS) in events and events[-1] == (DOWN, RELEASE)
    send(0xEF1004F3)  # swapped address
    send(0xEE10F304)  # invalid complementary command
    assert run_ms(190) == []
    assert b"Keys: NEC raw 0xeb14f304" in board.logs
    edge(False, 100000)
    edge(True, 2000)
    edge(False, 2000)
    edge(True, 500)
    assert run_ms(26) == []
    assert b"Keys: IR unparsed edges 0x00000004" in board.logs

    # Move one edge at a time in either direction without moving its
    # neighbours. All data edges and the final rising edge are covered.
    for index in range(3, 68):
        for shift in (-350, 350):
            send(0xFD02F304, shifted_edge=index, shift_us=shift)
            assert run_ms(1) == [(DIGIT_0 + 1, PRESS)], (index, shift)
            board.time_us += 190000
            assert run_ms(1) == [(DIGIT_0 + 1, RELEASE)]
    # A runt mark, an ambiguous bit interval, a runt space and an
    # overlong final mark must not decode, even with correct data bits.
    for index, shift in ((3, -500), (4, 540), (3, 500), (67, 600)):
        send(0xFD02F304, shifted_edge=index, shift_us=shift)
        assert run_ms(26) == [], (index, shift)

    # Outside the editor, preset holds and volume auto-repeat still work.
    command(0x02)
    assert run_ms(1) == [(DIGIT_0 + 1, PRESS)]
    assert hold() == [(DIGIT_0 + 1, HOLD), (DIGIT_0 + 1, RELEASE)]
    command(0x1C)
    assert run_ms(1) == [(VOL_UP, PRESS)]
    assert (VOL_UP, PRESS) in hold()

    # TerraTec 6921 handset shortcuts, including the Info command outside
    # the contiguous 0x01..0x1f range.
    for cmd, code in ((0x17, PLAYER_KEY), (0x18, STATIONS_KEY), (0x19, HOME), (0x1A, FAVORITES_KEY),
                      (0x0F, SMILE), (0x0E, DISLIKE), (0x4C, INFO_KEY)):
        command(cmd)
        assert run_ms(1) == [(code, PRESS)]
        full_repeat(cmd)
        assert run_ms(190) == [(code, RELEASE)]

    # Open a draft WLAN key via Settings -> Network -> WLAN.
    call("nx_init")
    for code in (UP, RIGHT, RIGHT, RIGHT, UP, UP):
        call("nx_key", code)
    command(0x13)
    assert run_ms(1) == [(RIGHT, PRESS)]
    call("nx_key", RIGHT)
    assert call("nx_page") == EDIT
    full_repeat(0x13)
    full_repeat(0x13)
    assert hold() == [(RIGHT, HOLD), (RIGHT, RELEASE)]
    board.logs.clear()
    for digit, cmd in enumerate((0x0C, *range(0x02, 0x0B))):
        command(cmd)
        assert run_ms(1) == [(DIGIT_0 + digit, PRESS)]
        assert run_ms(190) == [(DIGIT_0 + digit, RELEASE)]
    for cmd, code in ((0x02, DIGIT_0 + 1), (0x1C, VOL_UP), (0x1E, VOL_DOWN),
                      (0x1F, PREVIOUS), (0x13, RIGHT)):
        command(cmd)
        assert run_ms(1) == [(code, PRESS)]
        for copies in (1, 2):
            for _ in range(copies):
                full_repeat(cmd)
            command(cmd)
            assert run_ms(1) == [(code, RELEASE), (code, PRESS)]
        assert hold() == [(code, HOLD), (code, RELEASE)]
    board.raw = 1 << 6
    assert run_ms(108) == [(PRESET_1, PRESS)]
    board.raw = 0
    assert run_ms(108) == [(PRESET_1, RELEASE)]
    # A held Right must not open another menu after leaving the editor.
    command(0x13)
    assert run_ms(1) == [(RIGHT, PRESS)]
    assert not board.logs, "raw buttons must stay off UART while editing"
    call("nx_key", OK)
    assert call("nx_page") != EDIT
    full_repeat(0x13)
    full_repeat(0x13)
    assert hold() == [(RIGHT, HOLD), (RIGHT, RELEASE)]

    # Two frames sampled during a slow operation must still be dispatched
    # against their own page. Only the opening button may appear on UART.
    board.logs.clear()
    command(0x13)
    command(0x03)  # 2 / ABC
    assert call("nx_keys_poll")
    assert unpack("<2I", vm.mem_read(EVENT, 8)) == (RIGHT, PRESS)
    call("nx_key", RIGHT)
    assert call("nx_page") == EDIT
    assert run_ms(1) == [(RIGHT, RELEASE), (DIGIT_0 + 2, PRESS)]
    assert board.logs == b"Keys: NEC raw 0xec13f304\r\n"

    # Follow the decoded presses all the way through the linked editor.
    # Only the physical LCD may see the first entry, including settled letters.
    def type_digit(code):
        call("nx_input_time", board.time_us // 1000)
        call("nx_key", code)
        assert line(2, 1) == b"*"
        return line(2, 2, local=True)

    assert type_digit(DIGIT_0 + 2) == b"a "
    full_repeat(0x03)
    full_repeat(0x03)
    for cmd, expected in ((0x03, b"b "), (0x03, b"c "), (0x04, b"cd")):
        command(cmd)
        events = run_ms(1)
        assert len(events) == 2 and events[1][1] == PRESS
        assert type_digit(events[1][0]) == expected
        full_repeat(cmd)
    assert call("nx_input_time", board.time_us // 1000 + 1000) == 1
    assert line(2, 2, local=True) == b"cd"
    assert line(2, 2) == b"**"
    assert board.logs == b"Keys: NEC raw 0xec13f304\r\n"

    def dispatch(events):
        handlers = ("nx_key", "nx_key_long", "nx_key_up")
        for code, kind in events:
            call(handlers[kind], code)

    run_ms(190)
    call("nx_init")
    while call("nx_poll"):
        pass
    call("nx_key", STATIONS_KEY)
    call("nx_key", PLAY)
    assert call("nx_poll") == 1
    request = call("nx_action_id")
    call("nx_player_result_for", request, 2)
    call("nx_key", SETTINGS_KEY)
    command(0x17)
    dispatch(run_ms(1))
    dispatch(run_ms(190))
    assert call("nx_page") == NOW_PLAYING and call("nx_poll") == 0
    for _ in range(2):
        command(0x11)
        dispatch(run_ms(1))
        dispatch(run_ms(190))
    assert call("nx_page") == MENU and call("nx_poll") == 0

    # The remote turns playback off once even if Power is held.
    command(0x01)
    events = run_ms(1)
    assert events == [(POWER, PRESS)]
    dispatch(events)
    full_repeat(0x01)
    events = hold()
    assert events == [(POWER, HOLD), (POWER, RELEASE)]
    dispatch(events)
    assert call("nx_page") == STANDBY
    assert call("nx_poll") == 2  # NX_STOP_STREAM
    assert call("nx_poll") == 4 and call("nx_action_value") == 0  # Backlight off
    assert call("nx_poll") == 0

    # The physical Power key wakes the same standby state.
    board.raw = 1 << 9
    dispatch(run_ms(108))
    board.raw = 0
    dispatch(run_ms(108))
    assert call("nx_page") == NOW_PLAYING
    assert call("nx_poll") == 4 and call("nx_action_value") > 0
    assert call("nx_poll") == 0

    if ALARM_TEST_SYMBOLS <= symbols.keys():
        # Feed both the front-panel and NEC tap/hold/release sequences
        # through the real alarm menu with a preset already assigned.
        def enabled():
            return unpack("<iiIIII", vm.mem_read(call("nx_alarm_at", 1), 24))[1]

        run_ms(190)
        call("nx_init")
        vm.mem_write(EVENT + 4, pack("<iiIIII", 0, 0, 420, 40, 20, 0))
        assert call("nx_alarm_configure", 1) == 1
        assert call("nx_preset_assign", 1, 1) == 1
        call("nx_key", STATIONS_KEY)
        call("nx_key", PLAY)
        assert call("nx_poll") == 1
        request = call("nx_action_id")
        call("nx_player_result_for", request, 2)
        while call("nx_poll"):
            pass
        command(0x19)  # Setup opens the main menu during playback.
        dispatch(run_ms(1))
        dispatch(run_ms(190))
        assert call("nx_page") == MENU and call("nx_poll") == 0
        assert call("nx_player_status") == 2  # NX_PLAYING
        if "nx_player_request" in symbols:
            assert call("nx_player_request") == request
        assert line(1, 8).startswith(b"> Alarm")
        call("nx_key", PLAY)
        assert call("nx_page") == ALARM_MENU
        assert enabled() == 0

        command(0x02)
        dispatch(run_ms(1))
        for _ in range(5):
            assert repeat_nec() == []
        assert enabled() == 0
        events = repeat_nec()
        assert events == [(DIGIT_0 + 1, HOLD)]
        dispatch(events)
        assert enabled() == 1
        assert repeat_nec() == []
        dispatch(run_ms(190))
        assert enabled() == 1 and call("nx_poll") == 6 and call("nx_poll") == 0

        board.raw = 1 << 6
        dispatch(run_ms(108))
        assert run_ms(480) == [] and enabled() == 1
        events = run_ms(180)
        assert events == [(PRESET_1, HOLD)]
        dispatch(events)
        board.raw = 0
        dispatch(run_ms(108))
        assert enabled() == 0 and call("nx_poll") == 6 and call("nx_poll") == 0

        command(0x02)
        dispatch(run_ms(1))
        assert call("nx_page") == ALARM_MENU and call("nx_poll") == 0
        dispatch(run_ms(190))
        assert call("nx_page") == NOW_PLAYING and call("nx_poll") == 1
        assert line(1, 12) == b"Secret Agent"


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--nm", default="llvm-nm-21")
    args = parser.parse_args()
    image = (args.build / "openNoxon.bin").read_bytes()
    symbols = load_symbols(args.nm, args.build / "openNoxon.elf")
    for clock_running in (False, True):
        verify(image, symbols, clock_running=clock_running)
    print("ARM926 keys front-panel reads, NEC frames, repeats and Home playback shortcut passed")
    if ALARM_TEST_SYMBOLS <= symbols.keys():
        print("ARM926 alarm hold toggles once on IR and front panel and preserves playback")


if __name__ == "__main__":
    main()
