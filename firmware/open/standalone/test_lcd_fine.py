#!/usr/bin/env python3
"""Exercise the ARM926 high and low IRQ vectors, timer-2 PWM and static fallback."""

from argparse import ArgumentParser
from pathlib import Path
from struct import pack

from test_boot import ENTRY, load_symbols
from test_lcd import DIM, GPIO, MATRIX, ON, RESET, RETURN, SPI, LCD
from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MODE_ARM
from unicorn.arm_const import (UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
                               UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_SP, UC_ARM_REG_SPSR, UC_CPU_ARM_926)


VECTOR, EOI, ID = 0x18, 0x94, 0x90
GLOBAL_OFF, GLOBAL_ON = 0x80, 0x84
SLOTS, INITIAL_SLOTS, INITIAL_MODE = 0x104, 0x7f727f7f, 0x140000
IRQ_ON, IRQ_OFF, TIMER_ON, TIMER_OFF = 0x18c, 0x19c, 0x200, 0x204
TIMER_COUNT, TIMER_LIMIT, AHB = 0x218, 0x228, 0x230
ITCM, ITCM_SIZE, STUB = 0x00580000, 0x4000, 0x00583fe0
VECTOR_LDR, LITERAL, CP15_V = 0xe59ff018, 0x38, 1 << 13
HOOK_WAIT, FRAME = 0x601ff800, 0x601ff000
PERIOD = 29983


def control(vm):
    return vm.cpr_read(15, 0, 1, 0, 0, 0, 0)


class FineLCD(LCD):
    def __init__(self, mode, handler):
        super().__init__("ready")
        self.fine_mode = mode
        self.low = mode.startswith("low")
        self.handler = handler
        self.low_fetches = 0
        self.handler_entries = 0
        self.remaps = 0
        self.now = 0xffffe100
        self.timer_on = mode == "busy"
        self.irq_on = False
        self.global_on = False
        self.compare = self.now
        self.timer_pending = False
        self.delivered = 0
        self.stop_at = None
        self.old = {VECTOR: VECTOR_LDR if self.low else 0xeafffffe, TIMER_COUNT: 21,
                    TIMER_LIMIT: 3277, SLOTS: INITIAL_SLOTS}
        self.mode_bits = INITIAL_MODE
        self.control_writes = []
        self.initial_itcm = (ITCM | 0x15) if mode == "low_entry" else 0x15
        self.itcm = self.initial_itcm
        self.initial_stack = 0x601fe400
        self.vectors = []
        self.interrupt_times = []
        self.edges = []
        self.ack = []

    def move_itcm(self, vm, descriptor):
        assert vm.reg_read(UC_ARM_REG_CPSR) & 0x80
        assert descriptor in (0x15, ITCM | 0x15)
        if self.low and descriptor != self.itcm:
            src, dst = self.itcm & ~0x3fff, descriptor & ~0x3fff
            vm.mem_write(dst, bytes(vm.mem_read(src, ITCM_SIZE)))
            vm.mem_write(src, bytes(ITCM_SIZE))
            if dst == 0 and vm.mem_read(VECTOR, 4) == pack("<I", VECTOR_LDR):
                assert vm.mem_read(LITERAL, 4) == pack("<I", self.handler)
                self.remaps += 1
                # Break the remapped readback, not the initial writes at 0x00580000.
                if self.fine_mode == "low_vector":
                    vm.mem_write(VECTOR, bytes(4))
                elif self.fine_mode == "low_entry":
                    vm.mem_write(LITERAL, bytes(4))
        self.itcm = descriptor

    def write_itcm(self, vm, _access, address, width, _value, _data):
        assert vm.reg_read(UC_ARM_REG_CPSR) & 0x80
        assert width == 4 and address - (self.itcm & ~0x3fff) in (VECTOR, LITERAL)

    def instruction(self, vm, address, width, _data):
        self.instructions += 1
        self.now += 16
        cpsr = vm.reg_read(UC_ARM_REG_CPSR)
        if (cpsr & 31) == 0x12:
            if self.low:
                if address == VECTOR:
                    self.low_fetches += 1
                elif address == self.handler:
                    self.handler_entries += 1
                else:
                    assert 0x60008000 <= address < 0x601f0000
            else:
                assert address in (GPIO + VECTOR, STUB) or 0x60008000 <= address < 0x601f0000
        if self.stop_at is not None and self.delivered == self.stop_at and (cpsr & 31) == 0x13:
            vm.emu_stop()
            return
        if self.timer_on and self.now >= self.compare:
            period = self.old[TIMER_LIMIT]
            self.compare += (1 + (self.now - self.compare) // period) * period
            self.timer_pending = True
        if self.timer_pending and self.global_on and not (cpsr & 0x80) and self.routed():
            assert (cpsr & 0x5f) == 0x53
            vm.reg_write(UC_ARM_REG_CPSR, (cpsr & ~0x3f) | 0x92)
            vm.reg_write(UC_ARM_REG_SPSR, cpsr)
            vm.reg_write(UC_ARM_REG_LR, address + 4)
            # Enter the exception vector itself. Unicorn executes the actual
            # LDR at 0x18 and fetches the linked SDRAM handler via 0x38.
            vector = (GPIO if control(vm) & CP15_V else 0) + VECTOR
            assert vector == (VECTOR if self.low else GPIO + VECTOR)
            vm.reg_write(UC_ARM_REG_PC, vector)
            self.vectors.append(self.old[VECTOR])
            self.interrupt_times.append(self.now)
            self.delivered += 1
            return
        if width != 4:
            return
        insn = int.from_bytes(vm.mem_read(address, width), "little")
        opcode = insn & 0xffff0fff
        reg = UC_ARM_REG_R0 + ((insn >> 12) & 15)
        # Unicorn does not implement ARM926 TCM. Substitute the device's
        # documented c0 status/c9 region and emulate relocation of ITCM.
        if opcode in (0xee100f50, 0xee190f31):
            tcm_status = 0x10000 if self.fine_mode == "no_itcm" else 0x10001
            vm.reg_write(reg, tcm_status if opcode == 0xee100f50 else self.itcm)
            vm.reg_write(UC_ARM_REG_PC, address + 4)
        if opcode == 0xee090f31:
            self.move_itcm(vm, vm.reg_read(reg))
            vm.reg_write(UC_ARM_REG_PC, address + 4)
        if opcode == 0xee010f10 and self.fine_mode == "cp15_v" and vm.reg_read(reg) & (1 << 13):
            vm.reg_write(UC_ARM_REG_PC, address + 4)

    def read_stub(self, vm, _access, address, width, _value, _data):
        if vm.mem_read(address, width) == pack("<I", 0xe51ff004):
            vm.mem_write(address, pack("<I", 0))

    def routed(self):
        slot = self.old[SLOTS] >> 24
        if self.fine_mode == "no_irq":
            return False
        if self.fine_mode in ("low_oem", "low_direct") and self.mode_bits != 0xc0000:
            return False
        if self.fine_mode == "low_direct":
            return slot == 110 and not self.irq_on
        return slot == 125 and self.irq_on

    def read(self, vm, _access, address, width, _value, _data):
        offset = address - GPIO
        values = {AHB: self.now & 0xffffffff, TIMER_ON: 4 if self.timer_on else 0,
                  GLOBAL_OFF: self.mode_bits | int(self.global_on),
                  ID: 0x70 if self.fine_mode == "foreign" else 0x6e}
        if offset == ID:
            assert self.timer_pending and self.routed() and self.global_on
        assert width == 4 and (offset in values or offset in self.old), hex(offset)
        value = values[offset] if offset in values else self.old[offset]
        vm.mem_write(address, pack("<I", value))

    def write(self, vm, _access, address, width, value, _data):
        offset = address - GPIO
        assert width == 4
        if offset >= 0x400:
            if value in (DIM, ON) and offset in (0x408, 0x40c) and self.route:
                self.light = self.light | value if offset == 0x408 else self.light & ~value
                assert self.light != ON
            else:
                self.write_gpio(vm, offset, width, value, None)
            if value in (DIM, ON) and offset != 0x404:
                self.edges.append((self.now, self.light))
            return
        self.control_writes.append((offset, value))
        assert not (self.low and offset == VECTOR), "board high vector is read-only"
        if offset in self.old:
            if offset == SLOTS:
                assert vm.reg_read(UC_ARM_REG_CPSR) & 0x80 and not self.global_on
                assert value & 0xffffff == INITIAL_SLOTS & 0xffffff
                if self.fine_mode == "slot":
                    return
            if self.fine_mode != "vector" or offset != VECTOR:
                self.old[offset] = value
        elif offset == TIMER_ON:
            assert value == 4 and self.old[TIMER_COUNT] == 0 and self.old[TIMER_LIMIT] == PERIOD
            self.timer_on = True
            self.compare = self.now + PERIOD
        elif offset == TIMER_OFF:
            assert value in (4, 0x40)
            if value == 4:
                self.timer_on = False
                self.timer_pending = False
        elif offset in (IRQ_ON, IRQ_OFF):
            assert value == 1 << 14
            self.irq_on = offset == IRQ_ON
        elif offset in (GLOBAL_ON, GLOBAL_OFF):
            assert vm.reg_read(UC_ARM_REG_CPSR) & 0x80
            if value != 1:
                assert value and not value & ~0x1c0000 and not self.global_on
                if offset == GLOBAL_ON:
                    self.mode_bits |= value
                else:
                    self.mode_bits &= ~value
                return
            if self.fine_mode == "slot":
                assert offset == GLOBAL_OFF
                return
            assert self.global_on == (offset == GLOBAL_OFF)
            if offset == GLOBAL_ON:
                assert not self.timer_on and self.old[SLOTS] >> 24 == (125 if self.irq_on else 110)
                if self.low:
                    assert self.remaps and self.itcm == 0x15 and not control(vm) & CP15_V
                    assert vm.mem_read(VECTOR, 4) == pack("<I", VECTOR_LDR)
                    assert vm.mem_read(LITERAL, 4) == pack("<I", self.handler)
                else:
                    assert self.old[VECTOR] == 0xea164ff0
            self.global_on = offset == GLOBAL_ON
        elif offset == EOI:
            assert value == 0x80 and self.fine_mode != "foreign"
            self.timer_pending = False
            self.ack.append(self.now)
        else:
            raise AssertionError(f"write outside timer 2/IRQ vector: {offset:#x}")


class Radio:
    def __init__(self, image, symbols, mode):
        self.symbols, self.lcd = symbols, FineLCD(mode, symbols["fine_irq"])
        self.vm = vm = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        vm.ctl_set_cpu_model(UC_CPU_ARM_926)
        vm.reg_write(UC_ARM_REG_CPSR, 0xD2)
        vm.reg_write(UC_ARM_REG_SP, self.lcd.initial_stack)
        vm.reg_write(UC_ARM_REG_CPSR, 0xD3)
        if self.lcd.low:
            vm.cpr_write(15, 0, 1, 0, 0, 0, 0, control(vm) | CP15_V)
        self.original_control = control(vm)
        begin = symbols["__runtime_start"]
        vm.mem_map(begin, symbols["__stack_top"] - begin)
        offset = symbols["__runtime_load"] - ENTRY
        vm.mem_write(begin, image[offset:offset + symbols["__runtime_end"] - begin])
        vm.mmio_map(SPI, 4096, self.lcd.read_spi, None, self.lcd.write_spi, None)
        vm.mmio_map(RESET, 4096, None, None, self.lcd.write_reset, None)
        vm.mmio_map(MATRIX, 4096, self.lcd.read_matrix, None, self.lcd.write_matrix, None)
        vm.mem_map(GPIO, 4096)
        vm.mem_map(ITCM, ITCM_SIZE)
        self.itcm_before = bytes(range(256)) * (ITCM_SIZE // 256)
        self.original_base = self.lcd.initial_itcm & ~0x3fff if self.lcd.low else ITCM
        if self.lcd.low:
            vm.mem_map(0, ITCM_SIZE)
            for base in (0, ITCM):
                vm.hook_add(UC_HOOK_MEM_WRITE, self.lcd.write_itcm, begin=base, end=base + ITCM_SIZE - 1)
        vm.mem_write(self.original_base, self.itcm_before)
        vm.mem_write(HOOK_WAIT, bytes.fromhex("feffffea"))  # SDRAM busy loop, no service call.
        vm.hook_add(UC_HOOK_MEM_READ, self.lcd.read, begin=GPIO, end=GPIO + 4095)
        vm.hook_add(UC_HOOK_MEM_WRITE, self.lcd.write, begin=GPIO, end=GPIO + 4095)
        vm.hook_add(UC_HOOK_CODE, self.lcd.instruction)
        if mode == "stub":
            vm.hook_add(UC_HOOK_MEM_READ, self.lcd.read_stub, begin=STUB, end=STUB)
        self.log = []
        vm.hook_add(UC_HOOK_CODE, self.log_string, begin=symbols["nx_board_log"], end=symbols["nx_board_log"])
        self.bus = self.call("nx_board_lcd_init")
        assert self.bus and self.lcd.light == 0

    def log_string(self, vm, _address, _width, _data):
        address = vm.reg_read(UC_ARM_REG_R0)
        line = bytearray()
        for i in range(128):
            byte = vm.mem_read(address + i, 1)[0]
            if not byte:
                break
            line.append(byte)
        self.log.append(line.decode("ascii"))
        vm.reg_write(UC_ARM_REG_PC, vm.reg_read(UC_ARM_REG_LR))

    def call(self, name, *args):
        self.vm.reg_write(UC_ARM_REG_SP, RETURN - 16)
        self.vm.reg_write(UC_ARM_REG_LR, RETURN)
        for reg, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2), args):
            self.vm.reg_write(reg, value)
        self.vm.emu_start(self.symbols[name], RETURN, count=500000)
        assert self.vm.reg_read(UC_ARM_REG_PC) == RETURN, (name, self.vm.reg_read(UC_ARM_REG_PC))
        return self.vm.reg_read(UC_ARM_REG_R0)

    def tick(self):
        self.lcd.stop_at = self.lcd.delivered + 1
        self.vm.emu_start(HOOK_WAIT, RETURN, count=200000)
        assert self.lcd.delivered == self.lcd.stop_at
        self.lcd.stop_at = None
        return self.lcd.light

    def verify_restored(self):
        lcd = self.lcd
        assert self.vm.reg_read(UC_ARM_REG_CPSR) & 0xdf == 0xd3
        assert not lcd.global_on and not lcd.irq_on and lcd.timer_on == (lcd.fine_mode == "busy")
        assert lcd.old == {VECTOR: VECTOR_LDR if lcd.low else 0xeafffffe, TIMER_COUNT: 21,
                           TIMER_LIMIT: 3277, SLOTS: INITIAL_SLOTS}
        assert lcd.mode_bits == INITIAL_MODE
        assert control(self.vm) == self.original_control
        assert lcd.itcm == lcd.initial_itcm
        assert self.vm.mem_read(self.original_base, ITCM_SIZE) == self.itcm_before
        if lcd.low:
            assert lcd.low_fetches == lcd.handler_entries == lcd.delivered
        self.vm.reg_write(UC_ARM_REG_CPSR, 0xd2)
        assert self.vm.reg_read(UC_ARM_REG_SP) == lcd.initial_stack
        self.vm.reg_write(UC_ARM_REG_CPSR, 0xd3)


def verify_low(image, symbols):
    live = Radio(image, symbols, "low")
    assert live.call("nx_board_lcd_fine_enable")
    assert live.lcd.delivered == 3 and not live.lcd.light
    live.verify_restored()
    levels = (0, DIM, DIM | ON)
    for level in range(0, 101, 10):
        assert live.call("nx_lcd_backlight", live.bus, level)
        base, duty = divmod(level // 10, 5)
        if not duty:
            live.verify_restored()
            assert live.lcd.light == levels[base]
        else:
            samples = [live.tick() for _ in range(5)]
            assert samples.count(levels[base]) == 5 - duty
            assert samples.count(levels[base + 1]) == duty
    assert live.call("nx_lcd_backlight", live.bus, 70)
    live.tick()
    live.call("nx_board_lcd_fine_pause")
    live.verify_restored()
    assert live.lcd.light == DIM
    live.lcd.now += PERIOD * 200  # A long NOR operation must not trip the jitter guard.
    live.call("nx_board_lcd_fine_resume")
    samples = [live.tick() for _ in range(5)]
    assert samples.count(DIM) == 3 and samples.count(DIM | ON) == 2
    assert live.call("nx_board_lcd_fine_watch")
    live.call("nx_board_lcd_fine_off")
    live.verify_restored()
    assert len(live.lcd.ack) == live.lcd.delivered


def verify(image, symbols):
    for mode, route in (("low_oem", 1), ("low_direct", 2)):
        board = Radio(image, symbols, mode)
        assert board.call("nx_board_lcd_fine_enable")
        board.verify_restored()
        board.call("nx_board_lcd_fine_report")
        assert f"LCD IRQ route 0x{route:08x}" in "".join(board.log)
        assert board.call("nx_lcd_backlight", board.bus, 30)
        assert [board.tick() for _ in range(5)] == [DIM, DIM, 0, 0, DIM]
        board.call("nx_board_lcd_fine_off")
        board.verify_restored()
    failures = {"busy": 1, "no_itcm": 2, "no_irq": 3, "foreign": 4,
                "vector": 6, "stub": 7, "cp15_v": 8, "low_vector": 9, "low_entry": 9, "slot": 10}
    for mode, fault in failures.items():
        failed = Radio(image, symbols, mode)
        assert not failed.call("nx_board_lcd_fine_enable"), mode
        failed.verify_restored()
        failed.call("nx_board_lcd_fine_report")
        log = "".join(failed.log)
        assert f"LCD fine fault 0x{fault:08x}\r\n" in log, log
        gate = [reg for reg, val in failed.lcd.control_writes if reg in (GLOBAL_ON, GLOBAL_OFF) and val == 1]
        assert gate == {"slot": [GLOBAL_OFF], "no_irq": [GLOBAL_ON, GLOBAL_OFF] * 3,
                        "foreign": [GLOBAL_ON, GLOBAL_OFF]}.get(mode, [])
        if not gate:
            assert all(reg == VECTOR for reg, _ in failed.lcd.control_writes)
        if mode == "no_itcm":
            assert "LCD TCM status 0x00010000" in log
        elif mode == "vector":
            assert "LCD IRQ vector read 0xeafffffe" in log and "LCD ITCM opcode read 0xe51ff004" in log
        elif mode == "stub":
            assert "LCD IRQ vector read 0xea164ff0" in log and "LCD ITCM opcode read 0x00000000" in log
        elif mode == "cp15_v":
            assert "LCD IRQ vector read 0xea164ff0" in log and "LCD ITCM opcode read 0xe51ff004" in log
            assert not int(log.split("LCD CP15 control read ")[1], 16) & (1 << 13)
        elif mode.startswith("low_"):
            assert failed.lcd.remaps == 1 and not failed.lcd.delivered
        assert failed.call("nx_lcd_backlight", failed.bus, 50)
        assert not failed.call("nx_lcd_backlight", failed.bus, 30) and failed.lcd.light == DIM
        assert not failed.call("nx_board_lcd_fine_watch")
    live = Radio(image, symbols, "ready")
    assert live.call("nx_board_lcd_fine_enable") == 1
    assert live.lcd.delivered == 3 and not live.lcd.light
    live.verify_restored()
    assert live.call("nx_lcd_backlight", live.bus, 30)
    assert live.vm.reg_read(UC_ARM_REG_CPSR) & 0xdf == 0x53
    assert [live.tick() for _ in range(5)] == [DIM, DIM, 0, 0, DIM]
    assert live.call("nx_lcd_backlight", live.bus, 80)
    assert [live.tick() for _ in range(5)] == [ON | DIM, ON | DIM, DIM, DIM, ON | DIM]
    before = live.lcd.delivered
    live.vm.mem_write(FRAME, bytes(range(256)) * 4)
    assert live.call("nx_lcd_present", live.bus, 0, FRAME) == 1
    assert live.lcd.delivered > before
    assert live.call("nx_lcd_backlight", live.bus, 100)
    live.verify_restored()
    assert live.lcd.light == ON | DIM
    assert live.call("nx_lcd_backlight", live.bus, 20)
    live.tick()
    live.lcd.now += PERIOD * 2
    live.tick()
    assert not live.call("nx_board_lcd_fine_watch") and not live.lcd.light
    live.verify_restored()
    assert all(v == 0xea164ff0 for v in live.lcd.vectors)
    assert all(abs((b - a) - PERIOD) < 32 for a, b in zip(live.lcd.interrupt_times[:2], live.lcd.interrupt_times[1:3]))
    assert live.call("nx_board_lcd_fine_enable") == 1
    assert live.call("nx_lcd_backlight", live.bus, 70)
    live.call("nx_board_lcd_fine_off")
    live.verify_restored()
    assert live.lcd.light == DIM and not live.call("nx_board_lcd_fine_watch")
    verify_low(image, symbols)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--nm", default="llvm-nm-21")
    args = parser.parse_args()
    image = (args.build / "openNoxon.bin").read_bytes()
    symbols = load_symbols(args.nm, args.build / "openNoxon.elf")
    verify(image, symbols)
    print("ARM926 LCD timer2 high/low IRQ vectors, 11 levels, NOR pause, 500 Hz waveform, fallback and register restore passed")


if __name__ == "__main__":
    main()
