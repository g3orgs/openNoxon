"""Check ARM926 cache transitions and identity mapping of all DMA windows."""
from argparse import ArgumentParser
from pathlib import Path
from struct import pack, unpack
from test_boot import ENTRY, load_symbols
from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_ARM
from unicorn.arm_const import (UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC,
                               UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP,
                               UC_CPU_ARM_926)


CP15_CACHE_MODE = 0x1005
FLAT_TTBR = 0x70000000
FLAT_DACR = 0x40000000
INVALIDATE_I = (0, 7, 5, 0)
INVALIDATE_BOTH = (0, 7, 7, 0)
DRAIN_WRITES = (0, 7, 10, 4)
ALLOWED_CACHE_OPS = {INVALIDATE_I, INVALIDATE_BOTH, DRAIN_WRITES}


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
    runtime = image[offset:offset + sym["__runtime_end"] - start]
    vm.mem_write(start, runtime)

    # Unicorn can accept CP15 encodings absent from ARM926EJ-S TRM Table
    # 2-17. Check the real ARM instructions reached by each transition.
    cache_ops = []

    def trace_cache_op(cpu, address, size, operation):
        assert operation in ALLOWED_CACHE_OPS, (hex(address), operation)
        cache_ops.append(operation)

    for offset in range(0, len(runtime) - 3, 4):
        word = int.from_bytes(runtime[offset:offset + 4], "little")
        if word & 0x0f1f0f10 == 0x0e070f10:  # MCR p15, ..., c7, ...
            operation = ((word >> 21) & 7, 7, word & 15, (word >> 5) & 7)
            address = start + offset
            vm.hook_add(UC_HOOK_CODE, trace_cache_op, operation, begin=address, end=address)

    def cp15(reg):
        return vm.cpr_read(15, 0, reg, 0, 0, 0, 0)

    def set_cp15(reg, value):
        vm.cpr_write(15, 0, reg, 0, 0, 0, 0, value)

    def call_at(addr, r0=0, r1=0, expected_ops=()):
        cache_ops.clear()
        vm.reg_write(UC_ARM_REG_SP, stack - 4096)
        vm.reg_write(UC_ARM_REG_LR, stack)
        vm.reg_write(UC_ARM_REG_R0, r0)
        vm.reg_write(UC_ARM_REG_R1, r1)
        vm.emu_start(addr, stack, count=100000)
        assert vm.reg_read(UC_ARM_REG_PC) == stack
        assert tuple(cache_ops) == expected_ops, (hex(addr), cache_ops)
        return vm.reg_read(UC_ARM_REG_R0)

    def call(name, *args, expected_ops=()):
        return call_at(sym["nx_board_cache_" + name], *args, expected_ops=expected_ops)

    def check_flat():
        assert call("mode") == 0
        assert cp15(1) & CP15_CACHE_MODE == 0x1000
        assert cp15(2) == FLAT_TTBR and cp15(3) == FLAT_DACR

    set_cp15(2, FLAT_TTBR)
    set_cp15(3, FLAT_DACR)
    assert call("start", expected_ops=(INVALIDATE_I,)) == 1
    assert call("start") == 1
    check_flat()
    assert 0x60200000 == stack == sym["__av_start"] < sym["__av_end"] <= 0x60300000

    initial_control = cp15(1)
    set_cp15(1, initial_control | 4)
    assert call("start") == 0 and call("profile", 1) == 0
    assert cp15(1) == initial_control | 4
    set_cp15(1, initial_control)

    # str r1, [r0]; ldr r0, [r0]; bx lr. Exercise physical addresses both
    # before and after the translation change by running ARM instructions.
    probe = stack - 64
    vm.mem_write(probe, pack("<III", 0xe5801000, 0xe5900000, 0xe12fff1e))
    addresses = (stack - 0x2000, 0x00514000, 0x60200000,
                 0xb5000000, 0xe0017000, 0xffff0200)
    for physical in addresses[1:]:
        vm.mem_map(physical & ~0xfff, 4096)

    for attempt in range(2):
        assert call("profile", 1, expected_ops=(INVALIDATE_BOTH, DRAIN_WRITES)) == 1
        assert call("mode") == 1 and cp15(1) == initial_control | 5
        table = cp15(2)
        assert table & 0x3fff == 0 and start <= table < stack - 0x4000
        assert cp15(3) == 1
        descriptors = unpack("<4096I", vm.mem_read(table, 0x4000))
        for i, descriptor in enumerate(descriptors):
            flags = 0xc1a if i in (0x600, 0x601) else 0xc12
            assert descriptor == (i << 20) | flags, (i, descriptor)

        assert call("start") == 1 and call("profile", 1) == 1
        assert call("profile", 2) == 0 and call("mode") == 1
        assert cp15(2) == table and cp15(3) == 1
        for i, physical in enumerate(addresses):
            value = 0x6A50C2E8 + i + attempt
            assert call_at(probe, physical, value) == value

        disable_ops = (DRAIN_WRITES, INVALIDATE_BOTH, DRAIN_WRITES)
        assert call("profile", 0, expected_ops=disable_ops) == 1
        check_flat()
        for i, physical in enumerate(addresses):
            assert unpack("<I", vm.mem_read(physical, 4))[0] == 0x6A50C2E8 + i + attempt

    print("ARM926 I-cache, reversible write-through CPU mapping and uncached DMA passed")


if __name__ == "__main__":
    main()
