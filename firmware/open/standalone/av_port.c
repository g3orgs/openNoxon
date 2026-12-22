#include "av_port.h"
#include "av_counter.h"
#include "av_gpio_test.h"
#include "av_pll.h"
#include "board.h"
#include "board_eth.h"

#define AV_REG(address) (*(volatile uint32_t *)(uintptr_t)UINT32_C(address))

enum {
    AV_GATE = 1u << 1,
    DMA_GATE = 1u << 2,
    COUNTER_GATE = 1u << 4,
    AV_RESET = 1u << 4,
    OSC_CALIBRATE = 1u << 13,
    AV_DCO_COEFFICIENT_MASK = 0x007f0f0f,
    AV_DCO_POSTDIV_MASK = 0x00033fff,
    AV_DCO_POSTDIV = 0x00030002,
    AV_DCO_ENABLE = 1u << 20,
    AV_DCO_CLEAR = 1u << 15,
    AV_PORT_4 = 1u << 4,
    AV_PORT_4_INTERFACE_0 = 1u << 16,
    AV_PORT_ON = 1u,
    AV_PORT_RUNNING = 1u << 24,
    AV_INTERFACE_0_SYNC = 1u,
    AV_PTU_CONTROL_MASK = 0x00f30033,
    AV_PTU_CONTROL = 0x22,
    AV_INTERFACE_CONFIG_MASK = 0x00010003,
    AV_INTERFACE_CONFIG = 0x00010002,
    AV_INTERNAL_WS_8_SYT = 0x10,
    AV_INTERFACE_OUTPUT = 1,
    AV_TRAILING_EDGE = 1u << 24,
    AV_EXTERNAL_CLOCK_INVERT = 1u << 8,
    DAC_NRESET = 1u << 4,
    DAC_NMUTE = 1u << 5,
    DAC_PINS = DAC_NRESET | DAC_NMUTE,
    BOARD_POWERED_UP = 1u << 13,
    WAIT_LIMIT = 1u << 20,
};

static bool av_ready;
static bool reset_requested;
static bool defer_output;
static unsigned port_profile;
/* Format fields decoded by the 6921 port diagnostics at 0x600457a4.
 * Bit 5 selects the word-strobe timing, bit 4 the left channel phase,
 * and bits 1:0 the sample width. The 6921 HAL at 0x6019b808 sets
 * TrailEdgeSmpl independently. Keep the OEM format at index zero. */
static const uint32_t i2s_formats[NX_AV_I2S_FORMATS] = {
    0x22, 0x02, 0x32, 0x12,
    0x20, 0x00, 0x30, 0x10,
    AV_TRAILING_EDGE | 0x22, AV_TRAILING_EDGE | 0x02,
};
static unsigned port_format;
/* 6921 reads wsDelay as an eight-bit field at 0x601be31c.
 * Its clock tables use 0xfc, 0xf7 and 0x00. The other entries
 * probe the range around the 64fs setting with the dividers fixed. */
static const uint8_t ws_delays[NX_AV_WS_DELAYS] = {
    0xfc, 0xfa, 0xfe, 0xf8, 0xf7, 0xff, 0x00, 0x04, 0x08, 0x10,
};
static unsigned ws_delay;
static uint32_t previous_cu;

bool nx_av_port_profile(unsigned id)
{
    if (av_ready || id > NX_AV_PORT_OEM_CSP) return false;
    port_profile = id;
    return true;
}

bool nx_av_port_format(unsigned id)
{
    if (av_ready || id >= NX_AV_I2S_FORMATS) return false;
    port_format = id;
    return true;
}

bool nx_av_word_strobe_delay(unsigned id)
{
    if (av_ready || id >= NX_AV_WS_DELAYS) return false;
    ws_delay = id;
    return true;
}

static void report_word(const char *label, uint32_t value)
{
    char hex[9];
    for (unsigned i = 0; i < 8; ++i) {
        hex[7 - i] = "0123456789abcdef"[value & 15u];
        value >>= 4;
    }
    hex[8] = '\0';
    nx_board_log(label);
    nx_board_log(hex);
}

struct nx_av_snapshot nx_av_snapshot(void)
{
    struct nx_av_snapshot s;
    s.control = AV_REG(0xe000c000);
    s.sync = AV_REG(0xe000c808);
    s.ts_error = AV_REG(0xe000c804);
    s.fill = AV_REG(0xe0012820);
    s.gpio = AV_REG(0xffff0408);
    s.counter = AV_REG(0xe001b004);
    return s;
}

void nx_av_report(void)
{
    report_word("AV gate=", AV_REG(0xe0007028));
    report_word(" reset=", AV_REG(0xe0007020));
    report_word(" activate=", AV_REG(0xe0010000));
    report_word(" allOn=", AV_REG(0xe0010100));
    report_word(" common=", AV_REG(0xe0010010));
    report_word(" pll=", AV_REG(0xe0007580));
    report_word("\r\nPLL rate=", AV_REG(0xe00071c0));
    report_word(" control=", AV_REG(0xe00071c8));
    report_word(" misc=", AV_REG(0xe0007190));
    report_word(" divider=", AV_REG(0xe0007180));
    report_word(" SYT=", AV_REG(0xe0007184));
    report_word("\r\nAV4 ctl=", AV_REG(0xe000c000));
    report_word(" flag=", AV_REG(0xe000c004));
    report_word(" kind=", AV_REG(0xe000c008));
    report_word(" cfg0=", AV_REG(0xe000c00c));
    report_word(" cfg1=", AV_REG(0xe000c010));
    report_word(" if0=", AV_REG(0xe000c020));
    report_word("\r\nAV4 data=", AV_REG(0xe000c800));
    report_word(" ts=", AV_REG(0xe000c804));
    report_word(" sync=", AV_REG(0xe000c808));
    report_word(" aes=", AV_REG(0xe000c80c));
    report_word(" osc=", AV_REG(0xe000c810));
    report_word(" irq=", AV_REG(0xe000cc00));
    report_word("\r\nPTU ctl0=", AV_REG(0xe0012000));
    report_word(" ctl1=", AV_REG(0xe0012004));
    report_word(" ctl2=", AV_REG(0xe0012008));
    report_word(" lookup=", AV_REG(0xe0012020));
    report_word(" empty=", AV_REG(0xe0012800));
    report_word(" full=", AV_REG(0xe0012804));
    report_word(" fill=", AV_REG(0xe0012820));
    report_word(" abort=", AV_REG(0xe0012c24));
    report_word(" rev=", AV_REG(0xe0012ff8));
    report_word("\r\nCTR misc=", AV_REG(0xe001b064));
    report_word(" 1394lin=", AV_REG(0xe001b004));
    report_word(" 1394=", AV_REG(0xe001b000));
    report_word(" AV4Mux=", AV_REG(0xe001300c));
    report_word(" GPIO=", AV_REG(0xffff0408));
    nx_board_log("\r\n");
}

static void drain_writes(void)
{
    uint32_t zero = 0;
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(zero) : "memory");
}

static bool wait_ms(uint32_t duration)
{
    uint32_t start = nx_board_millis(NULL);
    for (unsigned count = 0; count < WAIT_LIMIT; ++count) {
        if (nx_board_millis(NULL) - start > duration) return true;
    }
    return false;
}

/* The clock service uses a binary32 ratio of the system PLL to the target
 * and chooses the first even postdivider yielding a period below 7.5.
 * 6921 0x6009306c–0x60093220, 299827200 / 22579200 / 2 = 6.6394558. */
static uint32_t dco_rate(uint32_t trim)
{
    const float fraction = 0x1.4766cp-1f;
    uint32_t scaled = (uint32_t)((float)((15u * trim + 8u) << 11) * fraction);
    uint32_t whole = scaled / (15u << 11);
    uint32_t remainder = scaled - whole * (15u << 11);
    return UINT32_C(0x80000000) | whole << 15 | remainder;
}

static bool uses_digital_pll(void)
{
    return port_profile >= 15 && port_profile != NX_AV_PORT_OEM_OPEN_LOOP;
}

static bool start_i2s_clock(void)
{
    if (!(AV_REG(0xe000701c) & OSC_CALIBRATE)) {
        AV_REG(0xe000701c) |= OSC_CALIBRATE;
        drain_writes();
        if (!wait_ms(1)) return false;
    }
    uint32_t calibration = AV_REG(0xe0007844);
    if (calibration & 8u) return false;
    uint32_t trim = calibration >> 24 & 0x3fu;
    uint32_t coefficient = trim << 16 | 0x0f08u;
    uint32_t rate = dco_rate(trim);
    uint32_t control = AV_REG(0xe00071c8);

    /* Select DCO0 and the internal clock generator before starting port 4.
     * The 6921 64fs path at 0x60082334–0x600824bc derives an I2S bit clock
     * of 2.8224 MHz. Set the master clock to 11.2896 MHz (256fs). */
    /* pllSel at 6921 0x601bdd8c. H03 0x600822ec also selects the port
     * number in bits 6:4, including for the internally clocked output. */
    uint32_t route = port_profile == 2 ? 0u : 0x1000u;
    if (port_profile >= 12) route |= 4u << 4;
    /* A read during 6921 PLAYING gives 0x1140, including extInv. */
    if (port_profile >= NX_AV_PORT_OEM_OPEN_LOOP) route |= AV_EXTERNAL_CLOCK_INVERT;
    /* ClearOnSync is bit 10 (6921 0x601bddd4). Profile 9 uses the
     * 256fs DCO rate from the same clock service, with both divisors
     * halved to preserve the external clock frequencies. */
    if (port_profile == 8) route |= 1u << 10;
    uint32_t postdiv = port_profile == 9 ? 0x00030004 : AV_DCO_POSTDIV;
    unsigned bclk = port_profile == 9 ? 4 : 8;
    unsigned mclk = port_profile == 9 ? 1 : 2;
    AV_REG(0xe0007580) = (AV_REG(0xe0007580) & ~UINT32_C(0x80007573)) | route;
    AV_REG(0xe0007584) = bclk;
    AV_REG(0xe0007588) = 64;
    AV_REG(0xe000758c) = mclk;
    AV_REG(0xe0007590) = ws_delays[ws_delay];

    if (uses_digital_pll()) {
        nx_av_pll_digital(port_profile == NX_AV_PORT_OEM_CSP ? NX_AV_PLL_OEM_CSP : port_profile - 15);
    } else {
        AV_REG(0xe00071c4) = (AV_REG(0xe00071c4) & ~AV_DCO_COEFFICIENT_MASK) | coefficient;
        control = (control & ~AV_DCO_POSTDIV_MASK) | postdiv;
        AV_REG(0xe00071c8) = control;
        AV_REG(0xe00071c0) = rate;
        AV_REG(0xe00071c8) = control | AV_DCO_ENABLE;
        /* Select DCO and pulse Clear (6921 0x601bd550–0x601bd5ac). */
        AV_REG(0xe0007190) |= UINT32_C(0x80000000) | AV_DCO_CLEAR;
    }
    drain_writes();

    return (uses_digital_pll() || ((AV_REG(0xe00071c0) ^ rate) & 0x003fffffu) == 0) &&
           (AV_REG(0xe00071c4) & AV_DCO_COEFFICIENT_MASK) == coefficient &&
           (AV_REG(0xe00071c8) & (AV_DCO_POSTDIV_MASK | AV_DCO_ENABLE)) ==
               (postdiv | AV_DCO_ENABLE) &&
           (AV_REG(0xe0007580) & UINT32_C(0x80007573)) == route &&
           (AV_REG(0xe0007584) & 0x3fu) == bclk &&
           (AV_REG(0xe0007588) & 0x3ffu) == 64u &&
           (AV_REG(0xe000758c) & 3u) == mclk &&
           (AV_REG(0xe0007590) & 0xffu) == ws_delays[ws_delay];
}

static void disable_port(void)
{
    AV_REG(0xe0010100) &= ~AV_PORT_4_INTERFACE_0;
    AV_REG(0xe000c000) = 0;
    AV_REG(0xe0010000) &= ~AV_PORT_4;
    AV_REG(0xe0012020) = 0x40404040;
    if (port_profile == 1)
        AV_REG(0xe0010010) = (AV_REG(0xe0010010) & ~(1u << 25)) | previous_cu;
    drain_writes();
}

static void enable_port(void)
{
    /* H03 writes AllAvOn before Activate at 0x6019d4b0–0x6019d4dc. */
    if (port_profile != 3) AV_REG(0xe000c000) = AV_PORT_ON;
    if (port_profile >= 12) AV_REG(0xe0010100) |= AV_PORT_4_INTERFACE_0;
    AV_REG(0xe0010000) |= AV_PORT_4;
    if (port_profile == 3) AV_REG(0xe000c000) = AV_PORT_ON;
    if (port_profile < 12) AV_REG(0xe0010100) |= AV_PORT_4_INTERFACE_0;
    drain_writes();
}

static bool start_port(void)
{
    /* 6921 0x6019d5e8 and the H03 AV/PTU console. Interface 0 is fed by
     * context 62. The other interfaces of port 4 are unused. */
    AV_REG(0xe0012000) = (AV_REG(0xe0012000) & ~AV_PTU_CONTROL_MASK) | AV_PTU_CONTROL;
    if (port_profile < 12) {
        AV_REG(0xe0012004) |= 0x3d13u;
        AV_REG(0xe0012008) |= 0x1cu;
    }
    AV_REG(0xe0012020) = 0x4040403e;
    AV_REG(0xe0010010) = (AV_REG(0xe0010010) & ~AV_INTERFACE_CONFIG_MASK) | AV_INTERFACE_CONFIG;
    /* H03 idle avComConfig0 = 0x02010002. Compare its CU state without
     * activating AES or changing the output format. */
    if (port_profile == 1) AV_REG(0xe0010010) |= 1u << 25;
    /* 6921 0x6021caa0 identifies bits 17:16 as TsValidRange. */
    uint32_t window = port_profile >= 4 && port_profile <= 6 ? port_profile - 3 : 0;
    uint32_t format = i2s_formats[port_format] | (window << 16);
    AV_REG(0xe000c008) = format;
    AV_REG(0xe000c00c) = AV_INTERNAL_WS_8_SYT;
    AV_REG(0xe000c010) = 0;
    AV_REG(0xe000c020) = AV_INTERFACE_OUTPUT;
    enable_port();

    /* Startup only requires the register route and the On bit. Check the
     * live status after the caller has put timestamped silence in the PTU. */
    return (AV_REG(0xe000c000) & AV_PORT_ON) &&
           (AV_REG(0xe000c008) & (AV_TRAILING_EDGE | 0x0003003fu)) == format &&
           (AV_REG(0xe0010000) & AV_PORT_4) &&
           (AV_REG(0xe0010100) & AV_PORT_4_INTERFACE_0) &&
           (AV_REG(0xe0012020) & 0x7fu) == 62u;
}

bool nx_av_init(unsigned rate)
{
    if (rate != 44100 || AV_REG(0xe0000044) != 0x17 ||
        AV_REG(0xe0007014) != 0x00032101 || AV_REG(0xe0007018) != 0x00053d00) {
        nx_board_log("AV unavailable: sample rate or clock profile\r\n");
        return false;
    }
    if (av_ready) return true;

    /* Match individual pin direction/low writes in 6921 HWCom at
     * 0x6019a668 and 0x6019a71c. Both stay low during clock setup. */
    AV_REG(0xffff0404) = DAC_NRESET;
    AV_REG(0xffff040c) = DAC_NRESET;
    AV_REG(0xffff0404) = DAC_NMUTE;
    AV_REG(0xffff040c) = DAC_NMUTE;
    drain_writes();
    if ((AV_REG(0xffff0400) | AV_REG(0xffff0408)) & DAC_PINS) {
        nx_board_log("AV unavailable: DAC reset/mute GPIO readback\r\n");
        return false;
    }
    /* V1.4 HWCom sequence at 0x6019a894–0x6019a948 keeps PoweredUp high
     * during playback and standby. The DAC remains in reset and muted. */
    AV_REG(0xffff0404) = BOARD_POWERED_UP;
    AV_REG(0xffff0408) = BOARD_POWERED_UP;
    drain_writes();
    if ((AV_REG(0xffff0400) & BOARD_POWERED_UP) ||
        !(AV_REG(0xffff0408) & BOARD_POWERED_UP)) {
        nx_board_log("AV unavailable: PoweredUp GPIO readback\r\n");
        return false;
    }
    if (!nx_board_clock_init()) {
        nx_board_log("AV unavailable: board timer stopped\r\n");
        return false;
    }

    /* A normal PLAY after power-up does not require the UART suite. */
    if ((port_profile == 11 || port_profile >= 15) && !nx_av_matrix_prepare()) {
        nx_board_log("AV unavailable: audio matrix readback\r\n");
        return false;
    }

    /* 6921 0x401416ba–0x401416d4 routes the AV4 signals to the pins.
     * The matrix also controls unrelated peripherals in the upper bits. */
    AV_REG(0xe001300c) = (AV_REG(0xe001300c) & ~0xffu) | 0x30u;
    drain_writes();
    if ((AV_REG(0xe001300c) & 0xffu) != 0x30u) {
        nx_board_log("AV unavailable: port 4 pin routing\r\n");
        return false;
    }

    AV_REG(0xe0007028) = AV_GATE | DMA_GATE | COUNTER_GATE;
    drain_writes();
    /* 6921 tgResetSet/tgResetClr diagnostics at 0x601bc9e8 and 0x601bcae0. */
    AV_REG(0xe0007020) = AV_RESET;
    drain_writes();
    bool reset_held = wait_ms(1);
    AV_REG(0xe0007024) = AV_RESET;
    drain_writes();
    if (!reset_held || !wait_ms(1)) {
        nx_board_log("AV unavailable: timeout during AV reset\r\n");
        return false;
    }
    nx_av_counter_start();
    if (!(AV_REG(0xe0010804) & AV_PORT_4)) {
        nx_board_log("AV unavailable: I2S port 4 absent\r\n");
        return false;
    }
    if (AV_REG(0xe0012ff8) != 0x04041301u) {
        nx_board_log("AV unavailable: PTU revision readback\r\n");
        return false;
    }
    if (uses_digital_pll()) nx_av_pll_save();
    if (!start_i2s_clock()) {
        if (uses_digital_pll()) nx_av_pll_restore();
        nx_board_log("AV unavailable: DCO0 or I2S clock setup\r\n");
        return false;
    }

    previous_cu = AV_REG(0xe0010010) & (1u << 25);
    disable_port();
    if (!start_port() || !wait_ms(10)) {
        nx_board_log("AV unavailable: port 4 configuration or PTU route readback\r\n");
        nx_av_report();
        disable_port();
        if (uses_digital_pll()) nx_av_pll_restore();
        return false;
    }
    reset_requested = false;
    av_ready = true;
    defer_output = port_profile == 7 || port_profile == 11 ||
                   (port_profile >= 13 && port_profile != 15);
    if (defer_output && !nx_av_hold_output()) {
        nx_av_stop();
        return false;
    }
    AV_REG(0xe000cc04) = 6u; /* clear old SyncWarn/TsErr indications */
    if (port_profile == 10 || port_profile == 11 || port_profile == 14 || port_profile >= 17) {
        /* HWCom releases NReset before the first timestamp. Keep NMute
         * low until the same sync/readback gates as regular playback. */
        AV_REG(0xffff0408) = DAC_NRESET;
        drain_writes();
        if (!wait_ms(20)) {
            nx_av_stop();
            return false;
        }
        report_word("AV muted early reset pins=", AV_REG(0xffff0408));
        nx_board_log("\r\n");
    }
    return true;
}

void nx_av_packet_ready(void)
{
    if (!av_ready || !defer_output) return;
    enable_port();
    defer_output = false;
}

bool nx_av_hold_output(void)
{
    if (!av_ready || reset_requested || (AV_REG(0xffff0408) & DAC_PINS)) return false;
    AV_REG(0xe0010100) &= ~AV_PORT_4_INTERFACE_0;
    AV_REG(0xe000c000) = 0;
    AV_REG(0xe0010000) &= ~AV_PORT_4;
    drain_writes();
    return !(AV_REG(0xe0010100) & AV_PORT_4_INTERFACE_0) &&
           !(AV_REG(0xe000c000) & AV_PORT_ON) && !(AV_REG(0xe0010000) & AV_PORT_4);
}

bool nx_av_digital_sync(void)
{
    return av_ready && (AV_REG(0xe000c000) & AV_PORT_RUNNING) &&
           (AV_REG(0xe000c808) & AV_INTERFACE_0_SYNC);
}

bool nx_av_release_dac(void)
{
    if (reset_requested || !nx_av_digital_sync()) return false;
    if (port_profile == NX_AV_PORT_OEM_CSP && !nx_av_pll_oem_running()) return false;
    /* The original player waits 20 ticks between releasing reset and
     * unmuting. Keep feeding digital silence during that interval. */
    AV_REG(0xffff0408) = DAC_NRESET;
    drain_writes();
    reset_requested = true;
    nx_board_log("AV digital sync, DAC reset release requested\r\n");
    return true;
}

bool nx_av_synced(void)
{
    /* Port diagnostics read the interface sync flags at 6921 0x6021d1b0. */
    return reset_requested && (AV_REG(0xffff0408) & DAC_NRESET) && nx_av_digital_sync();
}

void nx_av_mute(bool muted)
{
    if (!av_ready) return;
    if (muted || !nx_av_synced()) {
        AV_REG(0xffff040c) = DAC_NMUTE;
    } else {
        AV_REG(0xffff0408) = DAC_NMUTE;
        drain_writes();
        report_word("AV unmute requested GPIO=", AV_REG(0xffff0408));
        nx_board_log("\r\n");
    }
    drain_writes();
}

void nx_av_stop(void)
{
    if (!av_ready) return;
    AV_REG(0xffff040c) = DAC_NMUTE;
    drain_writes();
    disable_port();
    AV_REG(0xffff040c) = DAC_NRESET;
    drain_writes();
    if (uses_digital_pll()) nx_av_pll_restore();
    av_ready = false;
}
