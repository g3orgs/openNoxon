#!/usr/bin/env python3
"""Exercise the 6921 web directory loader on H01 and a relocated H02 directory."""

import argparse
from hashlib import sha256
from pathlib import Path
from struct import iter_unpack, pack, unpack_from

from unicorn import (
    UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_ARM, UC_PROT_EXEC, UC_PROT_READ, UC_PROT_WRITE, Uc,
)
from unicorn.arm_const import (
    UC_CPU_ARM_926, UC_ARM_REG_CPSR, UC_ARM_REG_LR, UC_ARM_REG_PC,
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP,
)

from pack_h02 import H01_HASH, H01_PATH, ROOT_PATH, WEB_START, build_h02, parse_web, verify_h02


APPLICATION_ENTRY = 0x40140080
SDRAM_COPY_RECORD = 0x40157134
RESOURCE_WEB_ADDRESS = 0x40640080 + WEB_START
DIRECTORY_LOADER = 0x601B8694
ALLOCATE = 0x6020BBD8
ZERO_MEMORY = 0x6000C8BC
RELEASE_RESOURCE_REFERENCE = 0x600C806C
RUNTIME_GLOBAL = 0x60324984
STACK = 0x6037F000
TABLE = 0x60380000
RETURN = 0x60372000
SCRATCH_ACCESS = UC_PROT_READ | UC_PROT_WRITE


def web_section(image: bytes) -> bytes:
    resource_offset, = unpack_from("<I", image, 0x70)
    web_size, = unpack_from("<I", image, 0x94)
    start = resource_offset + WEB_START
    return image[start:start + web_size]


def check_loader(image: bytes, expected_root: bytes) -> None:
    app_offset, _, app_size, _ = unpack_from("<4I", image, 0x30)
    app = image[app_offset:app_offset + app_size]
    source, dest, length = unpack_from("<3I", app, SDRAM_COPY_RECORD - APPLICATION_ENTRY)
    source -= APPLICATION_ENTRY
    code = app[source:source + length]
    web = web_section(image)
    entries = parse_web(web)
    table_size = (len(entries) + 1) * 16

    vm = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    vm.ctl_set_cpu_model(UC_CPU_ARM_926)
    vm.mem_map(dest, (length + 4095) & ~4095, UC_PROT_READ | UC_PROT_EXEC)
    vm.mem_write(dest, code)
    vm.mem_protect(RUNTIME_GLOBAL & ~4095, 4096, SCRATCH_ACCESS)
    vm.mem_map(0x60325000, 0xB0000, SCRATCH_ACCESS)
    web_page = RESOURCE_WEB_ADDRESS & ~4095
    vm.mem_map(web_page, (RESOURCE_WEB_ADDRESS - web_page + len(web) + 4095) & ~4095, UC_PROT_READ)
    vm.mem_write(RESOURCE_WEB_ADDRESS, web)
    vm.reg_write(UC_ARM_REG_CPSR, 0x13)
    vm.reg_write(UC_ARM_REG_SP, STACK)
    # Resume after the original virtual resource lookup returned the web block.
    vm.mem_write(STACK + 8, pack("<I", RESOURCE_WEB_ADDRESS))
    vm.mem_write(STACK + 36, pack("<I", RETURN))
    calls = []

    def external(machine, pc, _instruction_size, _user_data):
        r0, r1 = machine.reg_read(UC_ARM_REG_R0), machine.reg_read(UC_ARM_REG_R1)
        if pc == ALLOCATE:
            assert (r0, r1) == (table_size, 1)
            machine.reg_write(UC_ARM_REG_R0, TABLE)
        elif pc == ZERO_MEMORY:
            assert (r0, r1) == (TABLE, table_size)
            machine.mem_write(TABLE, bytes(table_size))
        elif pc == RELEASE_RESOURCE_REFERENCE:
            assert r0 == STACK + 12
        else:
            raise AssertionError(f"Unerwarteter Aufruf {pc:#x}")
        calls.append(pc)
        machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

    for pc in (ALLOCATE, ZERO_MEMORY, RELEASE_RESOURCE_REFERENCE):
        vm.hook_add(UC_HOOK_CODE, external, begin=pc, end=pc)
    vm.emu_start(DIRECTORY_LOADER, RETURN, timeout=1_000_000, count=20_000)
    assert vm.reg_read(UC_ARM_REG_PC) == RETURN and vm.reg_read(UC_ARM_REG_R0) == 1
    assert calls == [ALLOCATE, ZERO_MEMORY, RELEASE_RESOURCE_REFERENCE]
    assert unpack_from("<I", vm.mem_read(RUNTIME_GLOBAL, 4))[0] == TABLE
    actual = list(iter_unpack("<4I", vm.mem_read(TABLE, table_size)))
    assert actual[-1] == (0, 0, 0, 0)
    for index, (name, body) in enumerate(entries):
        name_addr, body_addr, size, flags = actual[index]
        path_offset, body_offset, recorded_size = unpack_from("<3I", web, 12 * index)
        assert (name_addr, body_addr, size, flags) == (
            RESOURCE_WEB_ADDRESS + path_offset, RESOURCE_WEB_ADDRESS + body_offset,
            recorded_size, 0,
        )
        assert vm.mem_read(name_addr, len(name) + 1) == name + b"\0"
        assert vm.mem_read(body_addr, size) == body
        if name == ROOT_PATH:
            assert body == expected_root
    print(f"ARM926 6921-Webloader OK · {len(entries)} Dateien · /index.asp {len(expected_root)} Byte "
          f"· Webbereich {len(web)} Byte")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", type=Path, default=H01_PATH)
    parser.add_argument("--candidate", type=Path, help="Fertige H02-BCD statt der 8-KiB-Testseite")
    args = parser.parse_args()
    base = args.base.read_bytes()
    if sha256(base).hexdigest() != H01_HASH:
        parser.error("H01-Basis stimmt nicht.")
    if args.candidate is None:
        html = b"<!doctype html><meta charset=utf-8><title>openNoxon</title>" + b" " * 8192
        candidate = build_h02(base, html, "20261221071900")
    else:
        candidate = args.candidate.read_bytes()
    root = verify_h02(base, candidate)
    check_loader(base, dict(parse_web(web_section(base)))[ROOT_PATH])
    check_loader(candidate, root)
    print(f"BCD SHA-256 {sha256(candidate).hexdigest()}")


if __name__ == "__main__":
    main()
