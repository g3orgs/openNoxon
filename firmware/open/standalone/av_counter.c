#include "av_counter.h"
#include "board.h"

#include <stdint.h>

#define COUNTER_REG(address) (*(volatile uint32_t *)(uintptr_t)UINT32_C(address))

enum {
    LLC_CLOCK = 1u << 0,
    COUNTER_CLOCK = 1u << 4,
    OSC_CALIBRATE = 1u << 13,
    SOF_CLOCK_MASK = 7u << 8,
    SOF_CLOCK_DCO3 = 4u << 8,
    DCO_COEFFICIENT_MASK = 0x007f0f0f,
    DCO_POSTDIV_MASK = 0x00033fff,
    DCO_POSTDIV = 0x00020002,
    DCO_ENABLE = 1u << 20,
    DCO_IIR_STOP = 1u << 28,
    PLL_CLEAR = 1u << 15,
    COUNTER_1394_ENABLE = 1u,
    COUNTER_RT_ENABLE = 1u << 2,
    COUNTER_DIVIDER_MASK = 7u << 8,
    COUNTER_DIVIDER = 3u << 8,
    LINEAR_COUNT_MASK = 0x01ffffff,
    LINEAR_COUNT_RATE = 24576000,
    LLC_CYCLE_TIMER = 1u << 28,
    DIAGNOSTIC_MS = 12,
    DIAGNOSTIC_POLL_LIMIT = 1u << 17,
};

static void drain_writes(void)
{
    uint32_t zero = 0;
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(zero) : "memory");
}

void nx_av_counter_start(void)
{
    if (COUNTER_REG(0xe0000044) != 0x17 || COUNTER_REG(0xe0007014) != 0x00032101 ||
        COUNTER_REG(0xe0007018) != 0x00053d00) return;

    COUNTER_REG(0xe0007028) = LLC_CLOCK | COUNTER_CLOCK;
    drain_writes();
    uint32_t first = COUNTER_REG(0xe001b004) & LINEAR_COUNT_MASK;
    for (unsigned attempt = 0; attempt < 128; ++attempt) {
        if ((COUNTER_REG(0xe001b004) & LINEAR_COUNT_MASK) != first) return;
    }

    uint32_t route = COUNTER_REG(0xe000701c);
    if (!(route & OSC_CALIBRATE)) {
        COUNTER_REG(0xe000701c) = route | OSC_CALIBRATE;
        drain_writes();
        for (unsigned attempt = 0; attempt < 100; ++attempt) {
            __asm__ volatile("nop");
        }
    }
    uint32_t calibration = COUNTER_REG(0xe0007844);
    if (calibration & 8u) return;

    /* H03 profile 0x40156d54 selects DCO3 for the USB SOF/CTR clock.
     * 6921 0x60092d18 and 0x6009306c program the divider 6.1 at the
     * 299.8272 MHz system PLL rate. This matches all 64 trim values. */
    uint32_t trim = calibration >> 24 & 0x3fu;
    uint32_t scaled = ((15u * trim + 8u) << 11) / 10u;
    uint32_t rate = UINT32_C(0x80200000) | ((scaled / 30720u) << 15) | (scaled % 30720u);
    uint32_t control = (COUNTER_REG(0xe0007348) & ~DCO_POSTDIV_MASK) | DCO_POSTDIV;
    COUNTER_REG(0xe0007344) = (COUNTER_REG(0xe0007344) & ~DCO_COEFFICIENT_MASK) |
                             (trim << 16) | 0x0f08u;
    COUNTER_REG(0xe0007348) = control;
    COUNTER_REG(0xe0007340) = rate;
    COUNTER_REG(0xe0007348) = control | DCO_ENABLE;
    COUNTER_REG(0xe0007310) |= UINT32_C(0x80000000);
    COUNTER_REG(0xe000701c) = (COUNTER_REG(0xe000701c) & ~SOF_CLOCK_MASK) | SOF_CLOCK_DCO3;
    drain_writes();

    /* The type-6 clock branch calls 0x60204a28 to start the IEEE1394 LLC
     * cycle timer. Register diagnostics at 0x602039b0 and 0x60203aa0
     * identify ctrlSet and its cycleTimer bit. Keep the companion bit in
     * the same write as the original clock service. */
    COUNTER_REG(0xb3000048) = LLC_CYCLE_TIMER | 8u;

    /* H03 USB SOF/CTR PLL loop setup at 0x60082a04–0x60082ad8. */
    COUNTER_REG(0xe0007310) = (COUNTER_REG(0xe0007310) & ~0x707u) | UINT32_C(0x80000200);
    COUNTER_REG(0xe0007304) = (COUNTER_REG(0xe0007304) & ~7u) | 1u;
    COUNTER_REG(0xe0007300) = (COUNTER_REG(0xe0007300) & ~0xffffu) | 0x0c00u;
    COUNTER_REG(0xe0007310) |= PLL_CLEAR;
    COUNTER_REG(0xe0007348) |= DCO_IIR_STOP;
    COUNTER_REG(0xe0007320) = 0x100u;
    COUNTER_REG(0xe0007324) = 0x7a30u;
    COUNTER_REG(0xe0007328) = 0xf8671u;
    COUNTER_REG(0xe0007348) &= ~DCO_IIR_STOP;
    COUNTER_REG(0xe0007308) = 7u;
    COUNTER_REG(0xe000730c) = 0xdau;

    /* 0x601f3da0 disables the RT counter. At 74.9568 MHz AHB, 0x601f3d04
     * chooses divider 3. 0x601f3df0 enables the 1394 domain. Preserve the
     * Ethernet enable and the separate Ethernet adjustment registers. */
    COUNTER_REG(0xe001b014) &= ~LINEAR_COUNT_MASK;
    COUNTER_REG(0xe001b064) = (COUNTER_REG(0xe001b064) & ~(COUNTER_DIVIDER_MASK | COUNTER_RT_ENABLE)) |
                             COUNTER_DIVIDER | COUNTER_1394_ENABLE;
    drain_writes();
}

struct counters {
    uint32_t ieee1394, ieee1394_linear, ethernet, ethernet_linear, timer;
};

static struct counters counter_snapshot(void)
{
    return (struct counters) {
        .ieee1394 = COUNTER_REG(0xe001b000),
        .ieee1394_linear = COUNTER_REG(0xe001b004) & LINEAR_COUNT_MASK,
        .ethernet = COUNTER_REG(0xe001b020),
        .ethernet_linear = COUNTER_REG(0xe001b024) & LINEAR_COUNT_MASK,
        .timer = COUNTER_REG(0xffff0230),
    };
}

static uint32_t linear_delta(uint32_t begin, uint32_t end)
{
    /* Each linear clock rolls over after one second in its own domain. */
    if (begin >= LINEAR_COUNT_RATE || end >= LINEAR_COUNT_RATE) return UINT32_MAX;
    if (end < begin) end += LINEAR_COUNT_RATE;
    return end - begin;
}

static void report_word(const char *label, uint32_t value)
{
    char digits[9];
    for (unsigned i = 0; i < 8; ++i) {
        digits[7 - i] = "0123456789abcdef"[value & 15u];
        value >>= 4;
    }
    digits[8] = '\0';
    nx_board_log(label);
    nx_board_log(digits);
}

void nx_av_counter_report(void)
{
    uint32_t start = nx_board_millis(NULL);
    struct counters before = counter_snapshot();
    uint32_t elapsed = 0;
    for (unsigned poll = 0; poll < DIAGNOSTIC_POLL_LIMIT; ++poll) {
        elapsed = nx_board_millis(NULL) - start;
        if (elapsed >= DIAGNOSTIC_MS) break;
    }
    struct counters after = counter_snapshot();

    report_word("CTR delta ms=", elapsed);
    report_word(" 1394lin=", linear_delta(before.ieee1394_linear, after.ieee1394_linear));
    report_word(" ethlin=", linear_delta(before.ethernet_linear, after.ethernet_linear));
    report_word(" timer=", after.timer - before.timer);
    nx_board_log("\r\n");
    report_word("CTR packed 1394=", before.ieee1394);
    report_word("->", after.ieee1394);
    report_word(" eth=", before.ethernet);
    report_word("->", after.ethernet);
    nx_board_log("\r\n");
    report_word("CTR state misc=", COUNTER_REG(0xe001b064));
    report_word(" llc=", COUNTER_REG(0xb3000048));
    report_word(" route=", COUNTER_REG(0xe000701c));
    report_word(" gates=", COUNTER_REG(0xe0007028));
    report_word(" reset=", COUNTER_REG(0xe0007020));
    nx_board_log("\r\n");
    report_word("DCO3 factor=", COUNTER_REG(0xe0007340));
    report_word(" trim=", COUNTER_REG(0xe0007344));
    report_word(" control=", COUNTER_REG(0xe0007348));
    report_word(" misc=", COUNTER_REG(0xe0007310));
    nx_board_log("\r\n");
    if (elapsed < DIAGNOSTIC_MS) nx_board_log("CTR sample timer stalled\r\n");
}
