.syntax unified
.cpu arm926ej-s
.arm

.section .entry.sdram, "ax", %progbits
.global nx_early_sdram_init
.type nx_early_sdram_init, %function
/* NOXON iRadio Main V1.4 lab initialization. Runs before SDRAM and a stack
 * are available. The stage address is the on-chip window used during the
 * 6921 clock and DDR controller startup. Return 1 on success, 0 for an
 * unsupported silicon revision, 2 for a failed stage copy, 3 for a mismatched
 * active PLL, or 0x11 through 0x14 for a DDR command timeout. */
nx_early_sdram_init:
    ldr r0, =0xe0000044
    ldr r0, [r0]
    cmp r0, #0x17
    movne r0, #0
    bxne lr

    adr r0, .Lstage
    ldr r1, =0x04006004
    adr r2, .Lstage_end
    mov ip, r1
.Lstage_copy:
    ldr r3, [r0], #4
    str r3, [r1], #4
    cmp r0, r2
    blo .Lstage_copy

    adr r0, .Lstage
    mov r1, ip
.Lstage_verify:
    ldr r3, [r0], #4
    ldr r2, [r1], #4
    cmp r3, r2
    movne r0, #2
    bxne lr
    adr r2, .Lstage_end
    cmp r0, r2
    blo .Lstage_verify

    mrc p15, 0, r0, c1, c0, 0
    tst r0, #4
    beq .Lpublish
    bic r2, ip, #31
.Lstage_clean:
    mcr p15, 0, r2, c7, c10, 1
    add r2, r2, #32
    cmp r2, r1
    blo .Lstage_clean
.Lpublish:
    mov r2, #0
    mcr p15, 0, r2, c7, c10, 4
    tst r0, #0x1000
    mcrne p15, 0, r2, c7, c5, 0
    bx ip
.size nx_early_sdram_init, . - nx_early_sdram_init
.ltorg

.macro delay count
    mov r2, #\count
991:
    subs r2, r2, #1
    bne 991b
.endm

/* Relocatable into internal SRAM, including the table and literal pool.
 * Clock and controller values follow 6921's model-36 cold startup profile.
 * The controller's transient command bits clear on completion. */
.balign 4
.Lstage:
    ldr r0, =0xe0007000
    ldr r1, =0x00032101
    ldr r2, [r0, #0x14]
    cmp r1, r2
    ldr r3, =0x00053d00
    ldreq r2, [r0, #0x18]
    cmpeq r2, r3
    moveq ip, #0
    beq .Lpower_reset
    ldr r2, [r0, #0x14]
    and r2, r2, #7
    cmp r2, #1
    beq .Lpll_failed
    mov ip, #1

.Lpower_reset:
    mov r1, #0x20000
    str r1, [r0, #0x20]
    delay 64
    str r1, [r0, #0x24]

    /* H03/6856 early routing. MtxGpioSel at 0x40141754 also applies to
     * the LCD and Ethernet pins. Preserve unrelated MtxMemSel bits and
     * release both groups of forced chip selects (0x40141792–0x401417fa). */
    ldr r0, =0xe0013000
    ldr r1, =0x03244404
    str r1, [r0, #0x18]
    ldr r1, [r0, #0x28]
    ldr r2, =0x00013110
    bic r1, r1, r2
    str r1, [r0, #0x28]
    mov r1, #0
    str r1, [r0, #0x100]
    str r1, [r0, #0x104]

    ldr r0, =0xe0007000
    cmp ip, #0
    beq .Lclock_ready

    str r3, [r0, #0x18]
    delay 2048
    ldr r2, [r0, #0x14]
    and r2, r2, #7
    ldr r1, =0x00032101
    bic r3, r1, #7
    orr r2, r3, r2
    str r2, [r0, #0x14]
    nop
    nop
    str r1, [r0, #0x14]
    delay 2048

.Lclock_ready:
    mov r1, #0x10000
    str r1, [r0, #0x20]
    delay 64
    str r1, [r0, #0x24]

    ldr r0, =0xe001d000
    mov r1, #0x40
    str r1, [r0, #0x0c]
    delay 0x20000

    adr r3, .Lddr_modes
    adr ip, .Lddr_modes_end
.Lissue:
    ldr r1, [r3], #4
    str r1, [r0, #0x04]
    mov r2, #0x10000
.Lwait:
    ldr r1, [r0, #0x04]
    tst r1, #0x00180000
    beq .Lcommand_done
    subs r2, r2, #1
    bne .Lwait
    adr r0, .Lddr_modes
    sub r0, r3, r0
    mov r0, r0, lsr #2
    add r0, r0, #0x10
    bx lr
.Lcommand_done:
    cmp r3, ip
    blo .Lissue

    ldr r1, =0x00464000
    str r1, [r0, #0x08]
    ldr r1, =0x01000080
    str r1, [r0, #0x0c]
    delay 256
    mov r1, #1
    str r1, [r0]

    adr r3, .Lbus_timings
    adr ip, .Lbus_timings_end
.Ltiming:
    ldrb r2, [r3], #1
    ldrb r1, [r3], #1
    str r1, [r0, r2]
    cmp r3, ip
    blo .Ltiming

    mov r2, #0
    mcr p15, 0, r2, c7, c10, 4
    mov r0, #1
    bx lr
.Lpll_failed:
    mov r0, #3
    bx lr

.balign 4
.Lddr_modes:
    .word 0x91087c62, 0x91107c62, 0x91107c62, 0x91187c62
.Lddr_modes_end:
.Lbus_timings:
    .byte 0x20, 0x0a, 0x34, 0x05, 0x48, 0x06
    .byte 0x5c, 0x01, 0x70, 0x0b, 0x84, 0x00
    .byte 0x24, 0x1b, 0x38, 0x11, 0x4c, 0x11
    .byte 0x60, 0x03, 0x74, 0x1a, 0x88, 0x0a
.Lbus_timings_end:
.ltorg
.balign 4
.Lstage_end:

/* NOR helper. Exercise an eight-beat ARM transfer and its complement
 * with no intervening access. The caller has set up the on-chip stack. */
.global nx_sdram_burst
.type nx_sdram_burst, %function
nx_sdram_burst:
    push {r4-r9}
    mov r2, r1
    mov r3, r1
    mov r4, r1
    mov r5, r1
    mvn r6, r1
    mvn r7, r1
    mvn r8, r1
    mvn r9, r1
    stmia r0, {r2-r9}
    ldmia r0, {r2-r9}
    cmp r2, r1
    cmpeq r3, r1
    cmpeq r4, r1
    cmpeq r5, r1
    mvn r1, r1
    cmpeq r6, r1
    cmpeq r7, r1
    cmpeq r8, r1
    cmpeq r9, r1
    moveq r0, #1
    movne r0, #0
    pop {r4-r9}
    bx lr
.size nx_sdram_burst, . - nx_sdram_burst
