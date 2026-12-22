.syntax unified
.cpu arm926ej-s
.arm

.section .entry, "ax", %progbits
.global _start
.type _start, %function
_start:
    mrs r0, cpsr
    and r1, r0, #0x1f
    cmp r1, #0x10
    beq probe_halt

    @ Switch to supervisor mode and mask IRQ/FIQ. No previous stack is needed.
    bic r0, r0, #0x1f
    orr r0, r0, #0xd3
    msr cpsr_c, r0
    ldr sp, =__stack_top

    ldr r0, =__data_load
    ldr r1, =__data_start
    ldr r2, =__data_end
.Lcopy:
    cmp r1, r2
    ldrlo r3, [r0], #4
    strlo r3, [r1], #4
    blo .Lcopy

    ldr r1, =__bss_start
    ldr r2, =__bss_end
    mov r3, #0
.Lclear:
    cmp r1, r2
    strlo r3, [r1], #4
    blo .Lclear

    bl probe_main

.global probe_halt
.type probe_halt, %function
probe_halt:
    b probe_halt
.size probe_halt, . - probe_halt
.size _start, . - _start
.ltorg
