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
    beq nx_halt
    bic r0, r0, #0x1f
    orr r0, r0, #0xd3
    msr cpsr_c, r0

    @ Mark the loader handoff before using RAM.
    ldr r1, =.Lhand_off
    bl .Luart

#ifndef NX_BOARD_SDRAM_INIT
    ldr r0, =__runtime_start
    ldr r1, =0xa55ac33c
    str r1, [r0]
    ldr r2, [r0]
    cmp r1, r2
    bne .Lbad_ram
#else
    ldr r1, =.Lcontroller
    bl .Luart
    ldr r0, =0xe0002000
    mov r1, #65536
.Luart_drain:
    ldr r2, [r0, #0x2c]
    tst r2, #8
    bne .Lcontroller_init
    subs r1, r1, #1
    bne .Luart_drain
.Lcontroller_init:
    bl nx_early_sdram_init
    cmp r0, #1
    bne .Lcontroller_failed
    @ The verified PLL profile runs AHB at 74.9568 MHz. Retain the loader's
    @ framing and set its UART divider to the documented 115200 baud value.
    ldr r0, =0xe0002000
    mov r1, #40
    str r1, [r0, #0x18]
    ldr r1, =.Lcontroller_done
    bl .Luart

    @ Repeat the exact aligned 09:15 access on either side of training.
    @ Only use on-chip SRAM for the NOR calibration's stack.
    ldr r1, =.Lbefore
    bl .Lprobe
    ldr sp, =0x04004000
    bl nx_sdram_train
    mov r7, r0
    mov r5, r1
    ldr r1, =.Lwindow
    bl .Luart
    bl .Lhex
    ldr r1, =.Lnewline
    bl .Luart
    cmp r7, #0
    beq .Ltraining_failed
    ldr r1, =.Lafter
    bl .Lprobe
    ldr r1, =0x3c5aa5c3
    cmp r2, r1
    bne .Lreport_sdram
    cmp r7, r8
    bne .Ltraining_failed
#endif
    ldr r1, =.Lmemory
    bl .Luart

.Lcopy_setup:
    ldr r0, =__runtime_load
    ldr r1, =__runtime_start
    ldr r2, =__runtime_end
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

    @ Publish copied instructions when the handoff left caches enabled.
    mrc p15, 0, r4, c1, c0, 0
    tst r4, #4
    beq .Lpublish
    ldr r0, =__runtime_start
    ldr r1, =__runtime_end
.Lclean:
    mcr p15, 0, r0, c7, c10, 1
    add r0, r0, #32
    cmp r0, r1
    blo .Lclean
.Lpublish:
    mov r0, #0
    mcr p15, 0, r0, c7, c10, 4
    tst r4, #0x1000
    mcrne p15, 0, r0, c7, c5, 0

    @ Check every copied instruction and constant before executing in RAM.
    ldr r0, =__runtime_load
    ldr r1, =__runtime_start
    ldr r2, =__runtime_end
.Lverify_copy:
    ldr r3, [r0], #4
    ldr r4, [r1], #4
    cmp r3, r4
    bne .Lbad_ram
    cmp r1, r2
    blo .Lverify_copy
    ldr r1, =.Linitialized
    bl .Luart

    ldr sp, =__stack_top
    adr lr, nx_halt
    ldr pc, =nx_standalone_main

.Lbad_ram:
    ldr r1, =.Lram_error
    bl .Luart
    b nx_halt

#ifdef NX_BOARD_SDRAM_INIT
.Lprobe:
    mov r10, lr
    bl .Luart
    ldr r0, =0xe0007030
    ldr r8, [r0]
    mov r5, r8
    bl .Lhex
    ldr r1, =.Lprobe_read
    bl .Luart
    ldr r0, =__runtime_start
    ldr r1, =0x3c5aa5c3
    str r1, [r0]
    ldr r9, [r0]
    mov r5, r9
    bl .Lhex
    ldr r1, =.Lnewline
    bl .Luart
    mov r2, r9
    bx r10
.Ltraining_failed:
    ldr r1, =.Ltraining_error
    bl .Luart
    b nx_halt

.Lcontroller_failed:
    mov r5, r0
    @ A command timeout occurs after the clock profile has been applied.
    cmp r5, #0x10
    ldrhs r0, =0xe0002000
    movhs r1, #40
    strhs r1, [r0, #0x18]
    ldr r1, =.Lcontroller_error
    bl .Luart
    bl .Lhex
    ldr r1, =.Lnewline
    bl .Luart
    b nx_halt

.Lreport_sdram:
    mov r5, r2
    ldr r1, =.Lreadback
    bl .Luart
    bl .Lhex
    ldr r1, =.Lregisters
    bl .Luart
    ldr r7, =0xe001d000
    mov r8, #4
.Lreport_register:
    ldr r5, [r7], #4
    bl .Lhex
    ldr r1, =.Lspace
    bl .Luart
    subs r8, r8, #1
    bne .Lreport_register
    ldr r1, =.Lnewline
    bl .Luart
    b nx_halt

    @ Print the word in r5 as eight hexadecimal digits without a stack.
.Lhex:
    ldr r0, =0xe0002000
    mov r6, #8
.Lhex_next:
    mov r2, r5, lsr #28
    cmp r2, #10
    addlo r2, r2, #'0'
    addhs r2, r2, #('a' - 10)
    mov r3, #65536
.Lhex_wait:
    ldr r4, [r0, #0x2c]
    tst r4, #16
    beq .Lhex_send
    subs r3, r3, #1
    bne .Lhex_wait
    bx lr
.Lhex_send:
    str r2, [r0, #0x30]
    lsl r5, r5, #4
    subs r6, r6, #1
    bne .Lhex_next
    bx lr
#endif

.global nx_halt
nx_halt:
    b nx_halt

.Luart:
    ldr r0, =0xe0002000
.Lnext_byte:
    ldrb r2, [r1], #1
    cmp r2, #0
    bxeq lr
    mov r3, #65536
.Lwait_uart:
    ldr r4, [r0, #0x2c]
    tst r4, #16
    beq .Lsend_byte
    subs r3, r3, #1
    bne .Lwait_uart
    bx lr
.Lsend_byte:
    str r2, [r0, #0x30]
    b .Lnext_byte

.Lhand_off:
    .asciz "openNoxon standalone: NOR entry\r\n"
#ifdef NX_BOARD_SDRAM_INIT
.Lcontroller:
    .asciz "openNoxon standalone: initializing SDRAM controller\r\n"
.Lcontroller_done:
    .asciz "openNoxon standalone: SDRAM commands completed\r\n"
.Lbefore:
    .asciz "openNoxon standalone: SDRAM before tgSDDel=0x"
.Lafter:
    .asciz "openNoxon standalone: SDRAM after tgSDDel=0x"
.Lprobe_read:
    .asciz " read=0x"
.Lwindow:
    .asciz "openNoxon standalone: SDRAM window [first,end) 0x"
.Ltraining_error:
    .asciz "openNoxon standalone: SDRAM training failed\r\n"
.Lcontroller_error:
    .asciz "openNoxon standalone: SDRAM controller status 0x"
.Lreadback:
    .asciz "openNoxon standalone: SDRAM verify failed, read 0x"
.Lregisters:
    .asciz "\r\nopenNoxon standalone: SDRAM registers "
.Lspace:
    .asciz " "
.Lnewline:
    .asciz "\r\n"
#endif
.Lmemory:
    .asciz "openNoxon standalone: SDRAM writable\r\n"
.Linitialized:
    .asciz "openNoxon standalone: image copied\r\n"
.Lram_error:
    .asciz "openNoxon standalone: SDRAM verify failed\r\n"
.balign 4
.ltorg
.size _start, . - _start
