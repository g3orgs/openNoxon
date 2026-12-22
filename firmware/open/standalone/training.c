/* Model 36 SDRAM sampling delay. This entire translation unit lives in NOR.
 * The stack is internal SRAM and the only external writes are test data in
 * the same scratch window used by the 6856 and H03 calibration routines. */
#include <stdbool.h>
#include <stdint.h>

enum { ENABLE = 0x100, TAPS = 64, MIN_SCORE = 5, SAMPLES = 256 };
static volatile uint32_t *const tg_sdel = (volatile uint32_t *)UINT32_C(0xe0007030);
static const uintptr_t scratch = UINT32_C(0x70007000);

extern int nx_sdram_burst(uintptr_t address, uint32_t pattern);

static void select_delay(unsigned tap, unsigned periods)
{
    *tg_sdel = ENABLE | tap;
    do {
        __asm__ volatile(".rept 8\n\tnop\n\t.endr" : : : "memory");
    } while (--periods);
}

static bool memory_passes(void)
{
    static const uint32_t patterns[] = {
        0xffff0000, 0x5555aaaa, 0xcccc3333, 0xf0f00f0f, 0xff0000ff
    };
    bool valid = true;
    for (unsigned i = 0; i < sizeof patterns / sizeof *patterns; ++i) {
        uintptr_t address = scratch + (16u << i) - 16u;
        valid &= nx_sdram_burst(address, patterns[i]) != 0;
    }

    volatile uint32_t *words = (volatile uint32_t *)(scratch + 0xf0);
    volatile uint16_t *halves = (volatile uint16_t *)(scratch + 0xf0);
    volatile uint8_t *bytes = (volatile uint8_t *)(scratch + 0xf0);
    for (uint32_t i = 0; i < SAMPLES; ++i) words[i] = (~i << 16) | i;
    for (uint32_t i = 0; i < SAMPLES; ++i) valid &= words[i] == ((~i << 16) | i);
    for (unsigned i = 0; i < SAMPLES; ++i) halves[i] = (uint16_t)i;
    for (unsigned i = 0; i < SAMPLES; ++i) valid &= halves[i] == i;
    for (unsigned i = 0; i < SAMPLES; ++i) bytes[i] = (uint8_t)i;
    for (unsigned i = 0; i < SAMPLES; ++i) valid &= bytes[i] == i;
    return valid;
}

/* AAPCS little endian: r0 = selected register value (zero on failure),
 * r1 = diagnostic (first << 16 | exclusive end) of the winning window. */
uint64_t nx_sdram_train(void)
{
    int best = 0, first = 0, selected = 0;
    uint32_t window = 0;
    select_delay(0, 100);
    for (int end = 0; end <= TAPS; ++end) {
        if (end < TAPS) {
            select_delay((unsigned)end, 10);
            if (memory_passes()) continue;
        }
        /* H03 0x401408e8..0x4014094c favours earlier windows. A failing
         * tap or the sentinel at 64 closes the interval [first, end). */
        int score = end - first - ((end + first) >> 4);
        if (score > best) {
            best = score;
            selected = first + score / 2;
            window = ((uint32_t)first << 16) | (uint32_t)end;
        }
        first = end + 1;
    }
    uint64_t result = (uint64_t)window << 32;
    if (best < MIN_SCORE) return result;
    select_delay((unsigned)selected, 100);
    if (memory_passes()) result |= ENABLE | (unsigned)selected;
    return result;
}
