#include "av_pll.h"
#include <stdbool.h>
#include <stdint.h>

/* H03 0x602bfa7c chooses HWAVPLL_Digital for PLL 1. Its register bank
 * is separate from the Ethernet and CTR oscillators. */
#define PLL(offset) (*(volatile uint32_t *)(uintptr_t)(UINT32_C(0xe0007180) + (offset)))
#define TRIM (*(volatile uint32_t *)(uintptr_t)UINT32_C(0xe0007844))
enum {
    DIV = 0x00, REF_DIV = 0x04, LIMIT = 0x08, THRESHOLDS = 0x0c,
    MISC = 0x10, STATUS = 0x14, IIR_A1 = 0x20, IIR_B0 = 0x24, IIR_B1 = 0x28, IIR_ACCU = 0x2c,
    RATE = 0x40, COEFF = 0x44, CONTROL = 0x48,
    CLEAR = 1u << 15, ENABLE = 1u << 20, HOLD = 1u << 28,
};

static struct {
    uint32_t div, ref_div, limit, thresholds, misc;
    uint32_t a1, b0, b1, accu, rate, coeff, control;
    bool valid;
} saved;

static void drain(void)
{
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(0) : "memory");
}

void nx_av_pll_save(void)
{
    if (saved.valid) return;
    saved.div = PLL(DIV);
    saved.ref_div = PLL(REF_DIV);
    saved.limit = PLL(LIMIT);
    saved.thresholds = PLL(THRESHOLDS);
    saved.misc = PLL(MISC);
    saved.a1 = PLL(IIR_A1);
    saved.b0 = PLL(IIR_B0);
    saved.b1 = PLL(IIR_B1);
    saved.accu = PLL(IIR_ACCU);
    saved.rate = PLL(RATE);
    saved.coeff = PLL(COEFF);
    saved.control = PLL(CONTROL);
    saved.valid = true;
}

void nx_av_pll_digital(unsigned mode)
{
    /* H03 0x60081a20, 0x6008276c and 0x60082af8. The link modes
     * at 0x601f3660 are 4 (port reference), 1 (SYT Match) and 0 (CSP).
     * The player selects CSP at 0x60118ff4. Do not enable PLL IRQs. */
    static const struct {
        uint16_t source, divider, ref_divider;
    } config[] = {
        {0x402, 4096, 0}, {0x005, 4096, 1}, {0x400, 14112, 5},
        [NX_AV_PLL_OEM_CSP] = {0x400, 14112, 5},
    };
    if (!saved.valid || mode >= sizeof config / sizeof config[0]) return;
    uint32_t calibration = TRIM;
    if (calibration & 8u) return;
    uint32_t trim = (calibration >> 24) & 0x3f;
    PLL(CONTROL) &= ~ENABLE;
    PLL(MISC) = (PLL(MISC) & ~UINT32_C(0x8707)) | UINT32_C(0x80000000) | config[mode].source;
    PLL(REF_DIV) = config[mode].ref_divider;
    PLL(DIV) = config[mode].divider;
    PLL(LIMIT) = 7;
    PLL(THRESHOLDS) = 0xa8;

    /* 0x60082c30 selects hardware control and loads the digital filter
     * under bit 28. The first 0..8000 Hz row at 0x60051470 applies
     * both to 44100 / 8 and to 8000 / 5. */
    bool oem_csp = mode == NX_AV_PLL_OEM_CSP;
    if (oem_csp) PLL(RATE) = 0;
    else PLL(RATE) &= ~UINT32_C(0x80000000);
    PLL(COEFF) = (PLL(COEFF) & ~UINT32_C(0x007f0f0f)) | (trim << 16) | 0x0f08;
    uint32_t control = (PLL(CONTROL) & ~UINT32_C(0x10033fff)) | 0x30002;
    PLL(CONTROL) = control;
    PLL(CONTROL) = control | HOLD;
    drain();
    PLL(IIR_A1) = 0x100;
    PLL(IIR_B0) = 0x0e6ad;
    PLL(IIR_B1) = 0xf1bd4;
    PLL(IIR_ACCU) = 0;
    drain();
    PLL(CONTROL) = control;
    PLL(CONTROL) = control | ENABLE;
    PLL(MISC) |= CLEAR;
    drain();
}

bool nx_av_pll_oem_running(void)
{
    /* 6921 0x6001677c reads the lock state before using the running filter. */
    if (!saved.valid || (PLL(STATUS) & 7u) != 4u) return false;
    /* 6921 0x60093238 switches the active filter under Hold. The
     * running accumulator must survive the change in coefficients. */
    uint32_t control = PLL(CONTROL) & ~HOLD;
    PLL(CONTROL) = control | HOLD;
    drain();
    PLL(IIR_A1) = 0x00100;
    PLL(IIR_B0) = 0x07a30;
    PLL(IIR_B1) = 0xf8671;
    drain();
    PLL(CONTROL) = control;
    drain();
    return PLL(IIR_A1) == 0x00100 && PLL(IIR_B0) == 0x07a30 && PLL(IIR_B1) == 0xf8671;
}

void nx_av_pll_restore(void)
{
    if (!saved.valid) return;
    PLL(CONTROL) = (PLL(CONTROL) & ~ENABLE) | HOLD;
    drain();
    PLL(IIR_A1) = saved.a1;
    PLL(IIR_B0) = saved.b0;
    PLL(IIR_B1) = saved.b1;
    PLL(IIR_ACCU) = saved.accu;
    PLL(REF_DIV) = saved.ref_div;
    PLL(DIV) = saved.div;
    PLL(LIMIT) = saved.limit;
    PLL(THRESHOLDS) = saved.thresholds;
    PLL(MISC) = saved.misc & ~CLEAR;
    PLL(COEFF) = saved.coeff;
    PLL(RATE) = saved.rate;
    drain();
    PLL(CONTROL) = saved.control;
    drain();
    saved.valid = false;
}
