#include "board_eth.h"

#define ETH_CLOCK_REG(address) (*(volatile uint32_t *)(uintptr_t)UINT32_C(address))

/* DM840E rev 0x17, 24.576 MHz crystal and 299.8272 MHz system PLL.
 * Original 6921 profile 0x40156d54 selects the 25 MHz DCO2 output.
 * The running clock service programs it at 0x60092464–0x600925ac,
 * 0x60092d18–0x60092db8, 0x6009306c–0x60093220 and 0x60093630–0x60093678.
 * On the working 6856 recovery, bit 31 is clear in both latch registers
 * after startup. Only compare persistent fields during readback. */

enum {
    OSC_CALIBRATE = 1u << 13,
    ETH_CLOCK_ROUTE_MASK = 7u << 20,
    ETH_CLOCK_ROUTE_DCO2 = 3u << 20,
    ETH_DCO_SETTINGS_MASK = 0x007f0f0f,
    ETH_DCO_N = 15u << 8,
    ETH_DCO_M = 8,
    ETH_DCO_POSTDIV_MASK = 0x00033fff,
    ETH_DCO_POSTDIV = 0x00020002,
    ETH_DCO_ENABLE = 1u << 20,
};

static uint32_t dco_rate(uint32_t trim)
{
    /* The fractional part of 299827200 / 25000000 / 2 in binary32.
     * The DCO consumes three packed fields and a latch/enable bit. */
    const float fraction = 0x1.fe3bp-1f;
    uint32_t scaled = (uint32_t)((float)((15u * trim + 8u) << 11) * fraction);
    uint32_t whole = scaled / (15u << 11);
    uint32_t remainder = scaled - whole * (15u << 11);
    return UINT32_C(0x80000000) | (whole << 15) | remainder;
}

static void drain_clock_writes(void)
{
    uint32_t zero = 0;
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(zero) : "memory");
}

/* 0 unsupported clock profile, 1 configured or already active,
 * 2 the requested register settings did not read back. */
unsigned nx_eth_clock_start(void)
{
    if (ETH_CLOCK_REG(0xe0000044) != 0x17 ||
        ETH_CLOCK_REG(0xe0007014) != 0x00032101 ||
        ETH_CLOCK_REG(0xe0007018) != 0x00053d00) {
        return 0;
    }

    uint32_t route = ETH_CLOCK_REG(0xe000701c);
    uint32_t control = ETH_CLOCK_REG(0xe00072c8);
    if (!(route & OSC_CALIBRATE)) {
        ETH_CLOCK_REG(0xe000701c) = route | OSC_CALIBRATE;
        drain_clock_writes();
        for (unsigned count = 0; count < 100; ++count) {
            __asm__ volatile("nop");
        }
    }

    uint32_t calibration = ETH_CLOCK_REG(0xe0007844);
    if (calibration & 8u) return 0;
    uint32_t trim = (calibration >> 24) & 0x3fu;
    uint32_t coefficient = trim << 16 | ETH_DCO_N | ETH_DCO_M;
    uint32_t rate = dco_rate(trim);
    if ((route & ETH_CLOCK_ROUTE_MASK) == ETH_CLOCK_ROUTE_DCO2 &&
        (control & (ETH_DCO_POSTDIV_MASK | ETH_DCO_ENABLE)) == (ETH_DCO_POSTDIV | ETH_DCO_ENABLE) &&
        (ETH_CLOCK_REG(0xe00072c4) & ETH_DCO_SETTINGS_MASK) == coefficient &&
        !((ETH_CLOCK_REG(0xe00072c0) ^ rate) & 0x003fffffu)) {
        return 1;
    }
    ETH_CLOCK_REG(0xe00072c4) = (ETH_CLOCK_REG(0xe00072c4) & ~ETH_DCO_SETTINGS_MASK) | coefficient;
    control = (control & ~ETH_DCO_POSTDIV_MASK) | ETH_DCO_POSTDIV;
    ETH_CLOCK_REG(0xe00072c8) = control;
    ETH_CLOCK_REG(0xe00072c0) = rate;
    ETH_CLOCK_REG(0xe00072c8) = control | ETH_DCO_ENABLE;
    ETH_CLOCK_REG(0xe0007290) |= UINT32_C(0x80000000);
    ETH_CLOCK_REG(0xe000701c) = (ETH_CLOCK_REG(0xe000701c) & ~ETH_CLOCK_ROUTE_MASK) | ETH_CLOCK_ROUTE_DCO2;
    drain_clock_writes();

    if ((ETH_CLOCK_REG(0xe00072c4) & ETH_DCO_SETTINGS_MASK) != coefficient ||
        (ETH_CLOCK_REG(0xe00072c8) & (ETH_DCO_POSTDIV_MASK | ETH_DCO_ENABLE)) != (ETH_DCO_POSTDIV | ETH_DCO_ENABLE) ||
        ((ETH_CLOCK_REG(0xe00072c0) ^ rate) & 0x003fffffu) ||
        (ETH_CLOCK_REG(0xe000701c) & ETH_CLOCK_ROUTE_MASK) != ETH_CLOCK_ROUTE_DCO2) {
        return 2;
    }
    return 1;
}
