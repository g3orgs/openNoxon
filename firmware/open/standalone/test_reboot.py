"""Model the one-shot UART recovery request without executing the reset."""
from argparse import ArgumentParser
from pathlib import Path
from test_boot import ENTRY, load_symbols
from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_MEM_WRITE, UC_HOOK_CODE, UC_MODE_ARM
from unicorn.arm_const import (UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC,
                               UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP, UC_CPU_ARM_926)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--nm", default="llvm-nm-21")
    args = parser.parse_args()
    sym = load_symbols(args.nm, args.build / "openNoxon.elf")
    image = (args.build / "openNoxon.bin").read_bytes()
    vm = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    vm.ctl_set_cpu_model(UC_CPU_ARM_926)
    vm.reg_write(UC_ARM_REG_CPSR, 0xD3)
    start, stack = sym["__runtime_start"], sym["__stack_top"]
    vm.mem_map(start, stack - start)
    offset = sym["__runtime_load"] - ENTRY
    vm.mem_write(start, image[offset:offset + sym["__runtime_end"] - start])
    writes = []
    windows = []

    def itcm(cpu, pc, width, _user):
        # Unicorn does not implement ARM926's TCM region register. Model
        # only that instruction and check the value before mapping RAM.
        word = int.from_bytes(cpu.mem_read(pc, width), "little")
        if word & 0xffff0fff == 0xee090f31:
            assert not writes and not windows
            windows.append(cpu.reg_read(UC_ARM_REG_R0 + ((word >> 12) & 15)))
            assert windows == [0x00580015]
            cpu.mem_map(0x00580000, 16384)
            cpu.hook_add(UC_HOOK_MEM_WRITE, store, begin=0x00580000, end=0x00583fff)
            cpu.reg_write(UC_ARM_REG_PC, pc + 4)

    def store(cpu, _access, addr, width, value, _user):
        assert width == 4
        writes.append((addr, value))
        if addr == 0xffff0200:
            cpu.emu_stop()

    vm.hook_add(UC_HOOK_CODE, itcm)
    for page in (0xffff0000, 0xe0000000, 0xe0002000):
        vm.mem_map(page, 4096)
        if page == 0xffff0000:
            vm.hook_add(UC_HOOK_MEM_WRITE, store, begin=page, end=page + 4095)
    vm.mem_write(0xe000202c, b'\x08')

    def send(text, stopped):
        for byte in text:
            vm.reg_write(UC_ARM_REG_SP, stack - 4096)
            vm.reg_write(UC_ARM_REG_LR, stack)
            vm.reg_write(UC_ARM_REG_R0, byte)
            vm.reg_write(UC_ARM_REG_R1, stopped)
            vm.emu_start(sym["nx_board_update_key"], stack, count=100000)
            assert writes or vm.reg_read(UC_ARM_REG_PC) == stack

    send(b'!BOOT6856', 1)
    vm.mem_write(0xe0000044, b'\x17')
    send(b'?wsadpx!BOOT6855', 1)
    send(b'!BOOT6856', 0)
    assert not writes and not windows
    send(b'!BOOT6856', 1)
    assert writes == [
        (0x00583fec, 0xdeadbeef), (0x00583ff0, 0xa5810f5a),
        (0x00583ff8, 0x21524110), (0x00583ffc, 0x5a7ef0a5),
        (0x00583ff4, 0), (0xffff0204, 0x80000001), (0xffff0210, 0),
        (0xffff0220, 255), (0xffff0200, 0x80000001),
    ]
    print("ARM926 UART update: stop guard, one-shot ITCM request and watchdog passed")


if __name__ == "__main__":
    main()
