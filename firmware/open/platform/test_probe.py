#!/usr/bin/env python3
"""Execute bare-metal ARM images against a bounded UART1 and memory model."""
import argparse
from pathlib import Path
import struct
import subprocess

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_MEM_WRITE, UC_MODE_ARM
from unicorn import UC_PROT_EXEC, UC_PROT_READ, UC_PROT_WRITE
from unicorn.arm_const import UC_ARM_REG_CPSR, UC_ARM_REG_PC, UC_ARM_REG_SP, UC_CPU_ARM_926


UART1 = 0xE0002000
UART_STATUS = 0x2C
UART_TX = 0x30
FIFO_FULL = 1 << 4
POLL_LIMIT = 65536
IMAGE_BYTES = 0x20000
RAM_BASE, RAM_BYTES = 0x60028000, 0xA000
WORK_BYTES = 0x8000
MARKER = b"openNoxon native platform probe\r\n"
UI_MARKER = (
    b"openNoxon ARM UI IR Play/Stop LCD OK\r\n"
    b"openNoxon ARM DHCP discover/offer/request/ack OK\r\n"
    b"openNoxon ARM settings journal OK\r\n"
    b"openNoxon ARM HTTP MP3 headers and redirect OK\r\n"
    b"openNoxon ARM PCM attenuation and stop OK\r\n"
    b"openNoxon ARM radio event loop and maintenance OK\r\n"
    b"openNoxon ARM MACB/MDIO and descriptors OK\r\n"
)


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def load_symbols(nm, elf):
    result = subprocess.run(
        [nm, "--defined-only", "--format=posix", str(elf)],
        check=True, capture_output=True, text=True,
    )
    return {
        name: int(address, 16)
        for name, kind, address, size in (line.split() for line in result.stdout.splitlines())
    }


class UART:
    def __init__(self, blocked_after):
        self.blocked_after = blocked_after
        self.polls = 0
        self.transmitted = bytearray()
        self.invalid_accesses = []

    def read(self, vm, offset, size, data):
        if (offset, size) != (UART_STATUS, 4):
            self.invalid_accesses.append(("read", offset, size))
        self.polls += 1
        blocked = self.blocked_after is not None and len(self.transmitted) >= self.blocked_after
        return FIFO_FULL if blocked or self.polls < 3 else 0

    def write(self, vm, offset, size, value, data):
        if (offset, size) != (UART_TX, 4) or self.polls != 3 or not 1 <= value <= 127:
            self.invalid_accesses.append(("write", offset, size, value))
            return
        self.transmitted.append(value)
        self.polls = 0


def execute(image, symbols, marker, blocked_after=None, mode=0x13, corrupt_cookie=False):
    entry = symbols["_start"]
    require(entry % 4 == 0 and 1 <= len(image) <= IMAGE_BYTES, "invalid image range")
    require(symbols["__stack_bottom"] == RAM_BASE + WORK_BYTES, "stack partition")
    require(symbols["__stack_top"] == RAM_BASE + RAM_BYTES, "stack bounds")
    require(symbols["__data_start"] == RAM_BASE, ".data region")
    require(symbols["__bss_end"] <= symbols["__stack_bottom"], "static data exceeds ram")
    data_start = symbols["__data_start"]
    data_end = symbols["__data_end"]
    data_load = symbols["__data_load"]
    cookie = data_load - entry + symbols["startup_cookie"] - data_start
    require(data_load + data_end - data_start == entry + len(image), ".data load extent")
    require(image[cookie:cookie + 4] == struct.pack("<I", 0x4F4E5801), "missing .data initialization")
    if corrupt_cookie:
        image = image[:cookie] + bytes(4) + image[cookie + 4:]

    vm = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    vm.ctl_set_cpu_model(UC_CPU_ARM_926)
    vm.reg_write(UC_ARM_REG_CPSR, mode)
    vm.reg_write(UC_ARM_REG_SP, 0xDEADF000)

    # Even the NOR case exposes the image range as read/execute only.
    code = entry & ~0xFFF
    code_size = (entry + len(image) - code + 0xFFF) & ~0xFFF
    vm.mem_map(code, code_size, UC_PROT_READ | UC_PROT_EXEC)
    vm.mem_write(entry, image)
    vm.mem_map(RAM_BASE, RAM_BYTES, UC_PROT_READ | UC_PROT_WRITE)
    vm.mem_write(RAM_BASE, b"\xA5" * RAM_BYTES)

    ram_writes = []
    def record_write(vm, access, addr, size, value, data):
        ram_writes.append((addr, size))

    vm.hook_add(UC_HOOK_MEM_WRITE, record_write, begin=RAM_BASE, end=RAM_BASE + RAM_BYTES - 1)
    uart = UART(blocked_after)
    vm.mmio_map(UART1, 0x1000, uart.read, None, uart.write, None)

    vm.emu_start(entry, symbols["probe_halt"], count=2000000)
    require(vm.reg_read(UC_ARM_REG_PC) == symbols["probe_halt"], "probe failed to halt")
    require(not uart.invalid_accesses, f"invalid UART access {uart.invalid_accesses}")
    status, = struct.unpack("<I", vm.mem_read(symbols["probe_status"], 4))

    if mode == 0x10:
        require(not ram_writes and uart.polls == 0 and not uart.transmitted,
                "user mode must stop before memory and UART access")
        require(status == 0xA5A5A5A5, "user mode changed probe status")
        return

    require(vm.reg_read(UC_ARM_REG_CPSR) & 0xFF == 0xD3, "supervisor/IRQ mask")
    require(vm.reg_read(UC_ARM_REG_SP) == symbols["__stack_top"], "stack not restored")
    require(ram_writes and all(
        RAM_BASE <= addr and addr + size <= symbols["__bss_end"] or
        symbols["__stack_bottom"] <= addr and addr + size <= symbols["__stack_top"]
        for addr, size in ram_writes
    ), "writes outside data, bss and stack")
    if corrupt_cookie:
        require(status == 2 and not uart.transmitted and uart.polls == 0, "bad data guard")
    elif blocked_after is None:
        verify_success(vm, symbols, marker, status, uart)
    else:
        require(status == 3 and uart.transmitted == marker[:blocked_after], "UART timeout output")
        require(uart.polls == POLL_LIMIT, f"unexpected FIFO poll limit {uart.polls}")


def verify_success(vm, symbols, marker, status, uart):
    if "probe_ui_stage" in symbols:
        ui_stage, = struct.unpack("<I", vm.mem_read(symbols["probe_ui_stage"], 4))
        require(ui_stage == 7, f"UI scenario stopped at stage {ui_stage}, status {status}")
    require(status == 1 and uart.transmitted == marker and uart.polls == 0,
            f"unexpected UART output with probe status {status}: {bytes(uart.transmitted)!r}")


def run_probe(build, nm, name, address):
    image = (build / f"probe-{name}.bin").read_bytes()
    symbols = load_symbols(nm, build / f"probe-{name}.elf")
    require(symbols["_start"] == address, f"entry mismatch for {name}")
    for mode in (0x13, 0x1F, 0x12, 0x10):
        execute(image, symbols, MARKER, mode=mode)
    execute(image, symbols, MARKER, blocked_after=0)
    execute(image, symbols, MARKER, blocked_after=8)
    execute(image, symbols, MARKER, corrupt_cookie=True)
    print(f"{name} @ {address:#010x}: .data/.bss, own stack, privileged entry, UART1 and FIFO timeout OK")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=Path("build"))
    parser.add_argument("--nm", default="llvm-nm")
    parser.add_argument("--ui", action="store_true")
    args = parser.parse_args()
    run_probe(args.build, args.nm, "nor-model", 0x40140080)
    run_probe(args.build, args.nm, "sdram-model", 0x60008000)
    if args.ui:
        symbols = load_symbols(args.nm, args.build / "probe-ui-model.elf")
        image = (args.build / "probe-ui-model.bin").read_bytes()
        require(symbols["_start"] == 0x60008000, "UI test entry")
        execute(image, symbols, MARKER + UI_MARKER)
        print("ARM926 UI probe: menu, IR frames, Play/Stop, LCD framebuffer and bus framing OK")
        print("ARM926 services probe: DHCP, settings journal, HTTP MP3/redirect and PCM OK")
        print("ARM926 device loop: changes, persistence retry and maintenance handoff OK")
        print("ARM926 Ethernet helpers: MACB/MDIO and bounded descriptor handling OK")


if __name__ == "__main__":
    main()
