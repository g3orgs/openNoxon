#include "board.h"

/* Original SYSTEM_RESTART_BOOTLOADER (6921 0x6002e120, 0x601f2364).
 * The first-stage loader consumes this one-shot request via the low
 * ITCM alias (0x40005428). No NOR flag or factory-reset command. */
static void drain(void)
{
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(0) : "memory");
}

static void reset(bool recovery)
{
    volatile uint32_t *const request = (volatile uint32_t *)UINT32_C(0x00583fec);
    volatile uint32_t *const timer = (volatile uint32_t *)UINT32_C(0xffff0200);
    const uint32_t watchdog = UINT32_C(0x80000001);
#ifdef NX_BOARD_LCD_FINE
    nx_board_lcd_fine_off();
#endif
    uint32_t cpsr;
    __asm__ volatile("mrs %0, cpsr\n orr %0, %0, #0xc0\n msr cpsr_c, %0"
                     : "=&r"(cpsr) : : "memory");
    nx_board_log(recovery ? "UART update: bootloader 6856\r\n" : "UART restart: Anwendung\r\n");
    /* Let queued serial replies finish while the output remains muted. */
    for (unsigned i = 0; i < 65536; ++i) {
#if defined(NX_BOARD_KEYS) || defined(NX_BOARD_AUDIO)
        nx_board_flush_log();
#endif
        if (*(volatile uint32_t *)UINT32_C(0xe000202c) & 8u) break;
    }
    /* Standalone has no ITCM code. Select the same 16 KiB window as
     * 6921 at 0x401421b8 before writing the last five words. */
    __asm__ volatile("mcr p15, 0, %0, c9, c1, 1\n nop\n nop\n nop"
                     : : "r"(UINT32_C(0x00580015)) : "memory");
    request[0] = recovery ? UINT32_C(0xdeadbeef) : 0;
    request[1] = recovery ? UINT32_C(0xa5810f5a) : 0;
    request[3] = recovery ? UINT32_C(0x21524110) : 0;
    request[4] = recovery ? UINT32_C(0x5a7ef0a5) : 0;
    request[2] = 0;
    drain();
    /* 0x6022b4d8(10,0,0) at 74.9568 MHz AHB. Interrupts are masked
     * throughout standalone execution. Leave the unrelated timers alone. */
    timer[1] = watchdog;
    timer[4] = 0;
    timer[8] = 255;
    drain();
    timer[0] = watchdog;
    drain();
    for (;;) __asm__ volatile("nop");
}

bool nx_board_update_key(int byte, bool stopped)
{
    static const char command[] = "!BOOT6856";
    static unsigned used;
    static uint32_t began;
    if (!used && byte != command[0]) return false;
    uint32_t now = nx_board_millis(NULL);
    if (now - began > 3000u || byte == command[0]) used = 0;
    if (byte != command[used]) {
        used = 0;
        return true;
    }
    if (!used) began = now;
    if (++used == sizeof command - 1) {
        used = 0;
        if (stopped && *(volatile uint32_t *)UINT32_C(0xe0000044) == 0x17)
            reset(true);
        nx_board_log("UART update blocked: stop playback first\r\n");
    }
    return true;
}

bool nx_board_restart_key(int byte, bool ready)
{
    static const char command[] = "~RESTART";
    static unsigned used;
    static uint32_t began;
    if (!used && byte != command[0]) return false;
    uint32_t now = nx_board_millis(NULL);
    if (now - began > 3000u || byte == command[0]) used = 0;
    if (byte != command[used]) {
        used = 0;
        return true;
    }
    if (!used) began = now;
    if (++used == sizeof command - 1) {
        used = 0;
        if (ready && *(volatile uint32_t *)UINT32_C(0xe0000044) == 0x17) reset(false);
        nx_board_log("UART restart blockiert: Wiedergabe oder Speichern aktiv\r\n");
    }
    return true;
}
