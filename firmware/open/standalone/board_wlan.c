#include "board.h"
#ifdef NX_BOARD_KEYS
#include "board_keys.h"
#endif
#include "../platform/bcm4318_pccard.h"
#ifdef NX_BOARD_WLAN_FW_DIAG
#include "board_wlan.h"
#include "../network/wlan_scan.h"
#include "../platform/bcm4318_d11.h"
#include "../platform/bcm4318_gphy.h"
#include "../platform/bcm4318_pio.h"
#include <string.h>
static bool wlan_link_leased;
static void entropy_yield_card(void);
static bool station_ofdm = true;
/* Start with the TerraTec RF setup and leave antenna selection to the PHY. */
static bool station_rf_init = true;
static bool station_cck;
#ifndef NX_BOARD_WLAN_CHANNEL
#define NX_BOARD_WLAN_CHANNEL 0
#endif
static unsigned station_channel = NX_BOARD_WLAN_CHANNEL;
static bool station_channel_override;
static enum nx_board_wlan_antenna station_antenna = NX_WLAN_ANTENNA_LEGACY;
#endif

static volatile uint32_t *const gpio = (volatile uint32_t *)UINT32_C(0xffff0400);
static volatile uint16_t *const window = (volatile uint16_t *)UINT32_C(0x54000000);
enum {
    GPIO_INPUT = 0, GPIO_OUTPUT = 1, GPIO_HIGH = 2, GPIO_LOW = 3,
    WLAN_RESET = 1u << 0, WLAN_NREG = 1u << 2, WLAN_IRQ = 1u << 19,
};

static void drain_writes(void)
{
    uint32_t zero = 0;
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(zero) : "memory");
}

static uint16_t read_window(void *context, bool attribute, unsigned offset)
{
    (void)context;
    if (attribute) {
        gpio[GPIO_LOW] = WLAN_NREG;
        drain_writes();
    }
    uint16_t result = window[offset / 2];
    if (attribute) gpio[GPIO_HIGH] = WLAN_NREG;
    return result;
}

static void write_window(void *context, bool attribute, unsigned offset, uint16_t value)
{
    (void)context;
    if (attribute) {
        gpio[GPIO_LOW] = WLAN_NREG;
        drain_writes();
    }
    window[offset / 2] = value;
    drain_writes();
    if (attribute) gpio[GPIO_HIGH] = WLAN_NREG;
}

static void log_word(const char *label, uint32_t value)
{
    const char digits[] = "0123456789abcdef";
    char word[] = "0x00000000\r\n";
    for (unsigned i = 0; i < 8; ++i) word[9 - i] = digits[(value >> (4 * i)) & 15u];
    nx_board_log(label);
    nx_board_log(word);
}

static const struct nx_bcm4318_pccard card = {
    .read = read_window, .write = write_window,
};

static void prepare_pccard(void)
{
#ifdef NX_BOARD_WLAN_FW_DIAG
    entropy_yield_card();
#endif
    /* Match PcmciaHal in 6921, 0x601b6978–0x601b6a78. The existing
     * memory timings are set during SDRAM startup. Leave RF disabled. */
    gpio[GPIO_INPUT] = WLAN_IRQ;
    gpio[GPIO_OUTPUT] = WLAN_RESET | WLAN_NREG;
    gpio[GPIO_LOW] = WLAN_RESET;
    gpio[GPIO_HIGH] = WLAN_NREG;
    drain_writes();
}

void nx_board_wlan_probe(void)
{
#ifdef NX_BOARD_WLAN_FW_DIAG
    if (wlan_link_leased) return;
#endif
    nx_board_log("WLAN PCMCIA probe\r\n");
    log_word("WLAN GpioSel ", *(volatile const uint32_t *)UINT32_C(0xe0013018));
    log_word("WLAN SMC ", *(volatile const uint32_t *)UINT32_C(0xe001d004));
    prepare_pccard();
    struct nx_bcm4318_probe probe;
    enum nx_bcm4318_status result = nx_bcm4318_probe_card(&card, &probe);
    log_word("WLAN Card ID ", probe.card_id);
    log_word("WLAN COR before ", probe.cor);
    log_word("WLAN SSB Chip ID ", probe.chip_id);
    for (unsigned i = 0; i < probe.core_count; ++i) {
        log_word("WLAN SSB core ", i);
        log_word("WLAN SSB IDHIGH ", probe.core_id[i]);
    }
    static const char *const results[] = {
        "WLAN card ID did not match\r\n", "WLAN configuration readback failed\r\n",
        "WLAN SSB discovery failed\r\n", "WLAN D11 core missing\r\n",
        "WLAN BCM4318 D11 detected\r\n",
    };
    nx_board_log(results[result]);
}

#ifdef NX_BOARD_WLAN_FW_DIAG
extern const uint8_t nx_wlan_ucode_start[], nx_wlan_ucode_end[];
extern const uint8_t nx_wlan_base_start[], nx_wlan_base_end[];
extern const uint8_t nx_wlan_band_start[], nx_wlan_band_end[];

#define ASSET_SIZE(name) ((uintptr_t)nx_wlan_##name##_end - (uintptr_t)nx_wlan_##name##_start)

static const volatile uint32_t *const ahb_counter = (const volatile uint32_t *)UINT32_C(0xffff0230);

static void wait_us(void *context, unsigned us)
{
    (void)context;
    const uint32_t ticks = (uint32_t)(((uint64_t)us * 749568 + 9999) / 10000);
    uint32_t start = *ahb_counter;
    for (unsigned limit = 1000 + 100 * us; limit && (uint32_t)(*ahb_counter - start) < ticks; --limit)
        nx_board_service();
}

static bool start_openfwwf(const struct nx_d11_io *io, const uint8_t *ucode, size_t size,
                          struct nx_d11_pio_rx *rx)
{
    uint16_t phy = 0;
    if (!io->read16(io->context, 0x3e0, &phy)) return false;
    log_word("WLAN PHY version ", phy);
    if ((phy & 0x0fff) != 0x0207) return false;
    if (!nx_d11_start(io, ucode, size)) return false;

    struct nx_d11_version version;
    if (!nx_d11_version(io, &version)) return false;
    log_word("WLAN PSM revision ", version.revision);
    log_word("WLAN PSM patch ", version.patch);
    log_word("WLAN PSM date ", version.date);
    log_word("WLAN PSM time ", version.time);
    if (version.revision != 410 || version.patch != 0x0870 ||
        version.date != 0xffff || version.time != 31754) return false;

    return nx_d11_initvals(io, nx_wlan_base_start, ASSET_SIZE(base)) &&
           nx_d11_initvals(io, nx_wlan_band_start, ASSET_SIZE(band)) &&
           nx_d11_pio_enable(rx, io, 9);
}

static bool open_d11(struct nx_bcm4318_access *access, struct nx_bcm4318_sprom *sprom)
{
    uint32_t clock = *ahb_counter;
    nx_board_service();
    if (*ahb_counter == clock) {
        nx_board_log("WLAN start needs AHB clock\r\n");
        return false;
    }

    prepare_pccard();
    if (sprom) {
        /* After a power cycle the PC Card can still return invalid SPROM
         * data. Retry the checked read before opening the D11 window. */
        static const unsigned retry_delay_ms[] = {10, 40, 150, 500, 1000};
        bool ready = nx_bcm4318_read_sprom(&card, wait_us, sprom);
        for (unsigned i = 0; !ready && i < sizeof retry_delay_ms / sizeof *retry_delay_ms; ++i) {
            nx_board_log("WLAN SPROM retry\r\n");
            wait_us(NULL, retry_delay_ms[i] * 1000u);
            ready = nx_bcm4318_read_sprom(&card, wait_us, sprom);
        }
        if (!ready) {
            nx_board_log("WLAN SPROM unavailable\r\n");
            return false;
        }
    }
    struct nx_bcm4318_probe probe;
    static const uint32_t d11_rev9_id = UINT32_C(0x42438129);
    enum nx_bcm4318_status result = nx_bcm4318_probe_card(&card, &probe);
    if (result == NX_BCM4318_CARD_MISSING || result == NX_BCM4318_SSB_FAILED) {
        /* A first probe after boot can precede valid PC Card or SSB reads. */
        log_word("WLAN D11 probe retry, status ", result);
        wait_us(NULL, 10000);
        result = nx_bcm4318_probe_card(&card, &probe);
    }
    if (result != NX_BCM4318_D11_FOUND || probe.core_count < 2 || probe.core_id[1] != d11_rev9_id) {
        log_word("WLAN D11 probe status ", result);
        log_word("WLAN D11 probe card ", probe.card_id);
        log_word("WLAN D11 probe IDHIGH ", probe.core_id[1]);
        nx_board_log("WLAN start requires BCM4318 D11 rev 9\r\n");
        return false;
    }

    if (!nx_bcm4318_access_open(access, &card, 1)) {
        nx_board_log("WLAN D11 window failed\r\n");
        return false;
    }
    return true;
}

static struct nx_d11_io d11_io(struct nx_bcm4318_access *access)
{
    return (struct nx_d11_io){
        .context = access, .read16 = nx_bcm4318_read16, .read32 = nx_bcm4318_read32,
        .write16 = nx_bcm4318_write16, .write32 = nx_bcm4318_write32, .delay_us = wait_us,
    };
}

void nx_board_wlan_start_test(void)
{
    struct nx_bcm4318_access access;
    if (wlan_link_leased || !open_d11(&access, NULL)) return;
    const struct nx_d11_io io = d11_io(&access);
    struct nx_d11_pio_rx rx;
    bool enabled = nx_bcm4318_d11_enable(&access, wait_us);
    if (!enabled) nx_board_log("WLAN D11 clock or reset failed\r\n");
    bool ready = enabled && start_openfwwf(&io, nx_wlan_ucode_start, ASSET_SIZE(ucode), &rx);
    /* A diagnostic stop leaves the MAC suspended and powers down the core. */
    if (enabled) nx_bcm4318_write32(&access, 0x120, 0);
    bool stopped = nx_bcm4318_d11_disable(&access, wait_us);
    bool closed = nx_bcm4318_access_close(&access);
    if (!stopped || !closed) nx_board_log("WLAN D11 cleanup failed\r\n");
    else if (ready) nx_board_log("WLAN PSM and PIO verified with MAC suspended\r\n");
    else nx_board_log("WLAN PSM/PIO bring-up incomplete\r\n");
}

enum {
    MACCTL = 0x120, MAC_COMMAND = 0x124, IRQ_REASON = 0x128, IRQ_MASK = 0x12c,
    TEMPLATE_ADDRESS = 0x130, TEMPLATE_DATA = 0x134, MAC_BSSID_TEMPLATE = 0x20,
    MAC_ENABLED = 1u << 0, MAC_SUSPENDED = 1u << 0,
    MAC_AP = 1u << 18, MAC_BEACON_PROMISC = 1u << 20, MAC_KEEP_BAD = 1u << 23,
    MAC_PROMISC = 1u << 24, MAC_HWPS = 1u << 25, MAC_AWAKE = 1u << 26, MAC_DISCARD_PMQ = 1u << 30,
    MAC_DISCARD_TX_STATUS = 1u << 29,
    SHM_CONTROL = 0x160, SHM_DATA = 0x164, SHM_SHARED = 1u << 16,
    SHM_CHANNEL = 0xa0, SHM_RF_ATTENUATION = 0x64,
    ANALOG_CONTROL = 0x3e6, RF_ADDRESS = 0x3f6, RF_HIGH = 0x3f8, RF_LOW = 0x3fa,
    PHY_ADDRESS = 0x3fc, PHY_DATA = 0x3fe,
    MAC_FILTER = 0x420, MAC_FILTER_DATA = 0x422, MAC_FILTER_WRITE = 0x20,
    RX_DWELL_MS = 140, RX_PINNED_DWELL_MS = 750, RX_BATCH = 8, WAKE_CHANNEL = 6,
    LAST_CHANNEL = NX_WLAN_SCAN_CHANNELS,
    UCODE_52_SIZE = 9528,
};

/* The matching GPL OpenFWWF 5.2 ucode5.asm was reassembled with one
 * unconditional branch at each autonomous response, transmit and beacon
 * entry. The three instructions retain their original sizes and addresses.
 * The Z diagnostic still loads the original file with MAC disabled. */
static bool prepare_passive_ucode(uint8_t *ucode)
{
    static const struct {
        unsigned offset;
        uint8_t original[8], passive[8];
    } changes[] = {
        /* prepare_beacon_tx -> inhibit_sleep_call (also acknowledges TBTT) */
        {0x0298, {0xe3,0x84,0x80,0x24,0,0,0x04,0x1c}, {0xc0,0xbc,0,0x55,0,0,0x77,0xfb}},
        /* tx_frame_now -> state_machine_start */
        {0x05e8, {0,0xc0,0x48,0x04,0,0,0x37,0x8c}, {0xc0,0xbc,0,0x29,0,0,0x77,0xfb}},
        /* send_response -> rx_complete */
        {0x0fb0, {0x0e,0xc0,0x0b,0xe0,0,0,0x16,0x0c}, {0xc0,0xbc,0x02,0x8b,0,0,0x77,0xfb}},
    };
    if (ASSET_SIZE(ucode) != UCODE_52_SIZE) return false;
    for (unsigned i = 0; i < sizeof changes / sizeof *changes; ++i)
        if (memcmp(nx_wlan_ucode_start + changes[i].offset, changes[i].original, 8)) return false;
    memcpy(ucode, nx_wlan_ucode_start, UCODE_52_SIZE);
    for (unsigned i = 0; i < sizeof changes / sizeof *changes; ++i)
        memcpy(ucode + changes[i].offset, changes[i].passive, 8);
    return true;
}

static bool phy_write(const struct nx_d11_io *io, unsigned reg, uint16_t value)
{
    return io->write16(io->context, PHY_ADDRESS, (uint16_t)reg) &&
           io->write16(io->context, PHY_DATA, value);
}

static bool radio_wake(const struct nx_d11_io *io)
{
    /* b43 analog enable and G-PHY software RF-kill release. A freshly
     * reset core has no saved RF override context. */
    uint16_t phy, low, high;
    if (!io->write16(io->context, ANALOG_CONTROL, 0) ||
        !phy_write(io, 0x15, 0x8000) || !phy_write(io, 0x15, 0xcc00) ||
        !phy_write(io, 0x15, 0x00c0) || !io->read16(io->context, PHY_DATA, &phy)) {
        nx_board_log("WLAN analog or RF wake failed\r\n");
        return false;
    }
    log_word("WLAN RF wake PHY15 ", phy);
    if (!io->write16(io->context, RF_ADDRESS, 1) || !io->read16(io->context, RF_LOW, &low) ||
        !io->write16(io->context, RF_ADDRESS, 1) || !io->read16(io->context, RF_HIGH, &high)) {
        nx_board_log("WLAN RF ID read failed\r\n");
        return false;
    }
    log_word("WLAN RF ID ", ((uint32_t)high << 16) | low);
    return nx_d11_gphy_set_channel(io, WAKE_CHANNEL);
}

static bool rf_write(const struct nx_d11_io *io, unsigned reg, uint16_t value)
{
    return io->write16(io->context, RF_ADDRESS, (uint16_t)reg) &&
           io->write16(io->context, RF_LOW, value);
}

static bool rf_set(const struct nx_d11_io *io, unsigned reg, uint16_t bits)
{
    uint16_t value;
    return io->write16(io->context, RF_ADDRESS, (uint16_t)(reg | 0x80)) &&
           io->read16(io->context, RF_LOW, &value) && value != UINT16_MAX &&
           rf_write(io, reg, (uint16_t)(value | bits));
}

static bool phy_set(const struct nx_d11_io *io, unsigned reg, uint16_t bits)
{
    uint16_t value;
    return io->write16(io->context, PHY_ADDRESS, (uint16_t)reg) &&
           io->read16(io->context, PHY_DATA, &value) && value != UINT16_MAX &&
           io->write16(io->context, PHY_DATA, (uint16_t)(value | bits));
}

static bool oem_rx_prefix_end(const struct nx_d11_io *io)
{
    return rf_set(io, 0x7a, 0x20) && rf_set(io, 0x51, 4) &&
           phy_set(io, 0x802, 0x0100) && phy_set(io, 0x42b, 0x2000) &&
           phy_write(io, 0x5b, 0) && phy_write(io, 0x5c, 0);
}

static bool oem_rx_setup(const struct nx_d11_io *io, uint16_t boardflags, bool ofdm, bool rf_init)
{
    /* Rev8 RF and CCK/G-PHY register prefix in TerraTec 6921
     * 0x6023cd08–0x6023cefc, also in Linux b43_phy_initb6(). The RF values
     * at 0x5d/0x5e depend on the verified SPROM ALTIQ board flag. */
    static const uint8_t radio_init[][2] = {
        {0x51, 0x00}, {0x52, 0x40}, {0x53, 0xb7}, {0x54, 0x98},
        {0x5a, 0x88}, {0x5b, 0x6b}, {0x5c, 0x0f},
    };
    if (!phy_write(io, 0x3e, 0x817a) || !rf_set(io, 0x7a, 0x58)) return false;
    for (unsigned i = 0; i < sizeof radio_init / sizeof *radio_init; ++i)
        if (!rf_write(io, radio_init[i][0], radio_init[i][1])) return false;
    bool altiq = (boardflags & 0x8000) != 0;
    if (!rf_write(io, 0x5d, altiq ? 0xfa : 0xf5) || !rf_write(io, 0x5e, altiq ? 0xd8 : 0xb8) ||
        !rf_write(io, 0x73, 3) || !rf_write(io, 0x7d, 0xa8) ||
        !rf_write(io, 0x7c, 1) || !rf_write(io, 0x7e, 8)) return false;

    for (unsigned i = 0; i < 16; ++i)
        if (!phy_write(io, 0x88 + i, (uint16_t)(0x1e1f - 0x0202 * i))) return false;
    for (unsigned i = 0; i < 16; ++i)
        if (!phy_write(io, 0x98 + i, (uint16_t)(0x3e3f - 0x0202 * i))) return false;
    for (unsigned i = 0; i < 32; ++i)
        if (!phy_write(io, 0xa8 + i, (uint16_t)((0x2120 + 0x0202 * i) & 0x3f3f))) return false;

    if (rf_init) {
        /* 6921 completes B6 before configuring the OFDM tables. */
        nx_board_log("WLAN OEM B6 RX profile\r\n");
        if (!oem_rx_prefix_end(io) || !nx_d11_gphy_finish_rx_b6(io, WAKE_CHANNEL)) {
            nx_board_log("WLAN OEM B6 analog setup failed\r\n");
            return false;
        }
    }
    if (ofdm && !nx_d11_gphy_init_ofdm(io, boardflags)) {
        nx_board_log("WLAN G-PHY OFDM setup failed\r\n");
        return false;
    }

    /* Rev7/8 receiver controls in 6921 0x60245914–0x602459e6 precede
     * loopback and TX calibration. PHY 0x805 is a static Rev8 setting
     * written separately at 0x60245b20. */
    return (rf_init || oem_rx_prefix_end(io)) &&
           phy_write(io, 0x814, 0) && phy_write(io, 0x815, 0) &&
           phy_write(io, 0x811, 0x0400) && phy_write(io, 0x15, 0x00c0) &&
           phy_set(io, 0x801, 0x0080) && phy_set(io, 0x43e, 4) &&
           (!rf_init || phy_write(io, 0x805, 0x3230));
}

static bool write_filter(const struct nx_d11_io *io, unsigned filter, const uint8_t mac[6])
{
    if (!io->write16(io->context, MAC_FILTER, (uint16_t)(MAC_FILTER_WRITE | filter))) return false;
    for (unsigned i = 0; i < 6; i += 2)
        if (!io->write16(io->context, MAC_FILTER_DATA, (uint16_t)(mac[i] | mac[i + 1] << 8))) return false;
    return true;
}

static bool configure_beacon_rx(const struct nx_d11_io *io, uint32_t *mac)
{
    static const uint8_t zero_mac[6] = {0};
    if (!io->read32(io->context, MACCTL, mac) || *mac == UINT32_MAX || (*mac & MAC_ENABLED)) return false;
    *mac = (*mac & ~(uint32_t)(MAC_AP | MAC_HWPS)) |
           MAC_AWAKE | MAC_BEACON_PROMISC | MAC_DISCARD_PMQ;
    return io->write32(io->context, IRQ_MASK, 0) && io->write32(io->context, MAC_COMMAND, 0) &&
           write_filter(io, 0, zero_mac) && write_filter(io, 3, zero_mac) && io->write32(io->context, MACCTL, *mac);
}

static bool enable_mac(const struct nx_d11_io *io, uint32_t mac)
{
    uint32_t readback, irq;
    return io->write32(io->context, MACCTL, mac | MAC_ENABLED) &&
           io->write32(io->context, IRQ_REASON, MAC_SUSPENDED) &&
           io->read32(io->context, MACCTL, &readback) && readback == (mac | MAC_ENABLED) &&
           io->read32(io->context, IRQ_REASON, &irq) && irq != UINT32_MAX;
}

static bool suspend_mac(const struct nx_d11_io *io, uint32_t mac)
{
    uint32_t readback;
    if (!io->write32(io->context, MACCTL, mac) || !io->read32(io->context, MACCTL, &readback) ||
        readback != mac) return false;
    for (unsigned i = 0; i < 80; ++i) {
        uint32_t irq;
        if (!io->read32(io->context, IRQ_REASON, &irq) || irq == UINT32_MAX) return false;
        if (irq & MAC_SUSPENDED) return true;
        wait_us(NULL, i < 35 ? 10 : 1000);
    }
    return false;
}

struct scan_counts {
    unsigned channels, received, dropped, timeouts, accepted;
};

struct scan_target {
    bool (*accept)(void *, const uint8_t *, size_t, unsigned);
    void (*visit)(void *, const uint8_t *, size_t, unsigned);
    void *context;
    unsigned channel;
    bool found;
};

static bool tune_radio(const struct nx_d11_io *io, unsigned channel)
{
    return nx_d11_gphy_set_channel(io, channel) &&
           io->write32(io->context, SHM_CONTROL, SHM_SHARED | (SHM_CHANNEL >> 2)) &&
           io->write16(io->context, SHM_DATA, (uint16_t)channel);
}

static bool configure_rx_antenna(const struct nx_d11_io *io)
{
    return station_antenna == NX_WLAN_ANTENNA_LEGACY ||
           nx_d11_gphy_set_rx_antenna(io, station_antenna - NX_WLAN_ANTENNA_MAIN);
}

static bool scan_channel(const struct nx_d11_io *io, struct nx_d11_pio_rx *rx, uint32_t mac,
                         unsigned channel, struct nx_wlan_scan *scan, struct scan_counts *counts,
                         struct scan_target *target)
{
    uint8_t wire[NX_D11_PIO_MAX_WIRE];
    if (!tune_radio(io, channel) || !enable_mac(io, mac)) return false;
    const uint32_t start = *ahb_counter;
    unsigned dwell = target && target->channel ? RX_PINNED_DWELL_MS : RX_DWELL_MS;
    for (unsigned slice = 0; slice < dwell; ++slice) {
        for (unsigned i = 0; i < RX_BATCH; ++i) {
            struct nx_d11_pio_frame frame;
            enum nx_d11_pio_result result = nx_d11_pio_receive(rx, io, wire, sizeof wire, &frame);
            if (result == NX_D11_PIO_IDLE) break;
            if (result == NX_D11_PIO_IO_ERROR) return false;
            if (result == NX_D11_PIO_TIMEOUT) {
                ++counts->timeouts;
                break;
            }
            if (result == NX_D11_PIO_DROPPED) {
                ++counts->dropped;
                continue;
            }
            ++counts->received;
            unsigned rx_channel = frame.channel ? frame.channel : channel;
            if (nx_wlan_scan_feed(scan, frame.mpdu, frame.length, rx_channel, 0))
                ++counts->accepted;
            if (target && (!target->channel || target->channel == rx_channel)) {
                if (target->visit)
                    target->visit(target->context, frame.mpdu, frame.length, rx_channel);
                else if (target->accept(target->context, frame.mpdu, frame.length, rx_channel)) {
                    target->found = true;
                    break;
                }
            }
        }
        if (target && target->found) break;
        if ((uint32_t)(*ahb_counter - start) >= dwell * 74957u) break;
        wait_us(NULL, 1000);
    }
    if (!suspend_mac(io, mac)) {
        nx_board_log("WLAN MAC suspend failed\r\n");
        return false;
    }
    if (rx->awaiting_data) {
        /* Discard an acknowledged frame that never completed before retuning. */
        if (!io->write32(io->context, 0x308, 2)) return false;
        rx->awaiting_data = false;
    }
    ++counts->channels;
    return true;
}

static bool scan_pass(const struct nx_d11_io *io, struct nx_d11_pio_rx *rx, uint32_t mac,
                      struct nx_wlan_scan *scan, struct scan_counts *counts, struct scan_target *target)
{
    unsigned pinned = target ? target->channel : 0;
    const unsigned last = pinned ? pinned : LAST_CHANNEL;
    for (unsigned channel = pinned ? pinned : 1; channel <= last; ++channel) {
        if (!scan_channel(io, rx, mac, channel, scan, counts, target)) {
            log_word("WLAN RX channel failed ", channel);
            return false;
        }
        if (target && target->found) break;
    }
    return true;
}

static bool close_radio(struct nx_bcm4318_access *access, bool enabled)
{
    bool orderly = true;
    if (enabled) {
        orderly = nx_bcm4318_write32(access, MACCTL, 0);
        orderly = nx_bcm4318_write16(access, ANALOG_CONTROL, 0xf4) && orderly;
    }
    bool stopped = nx_bcm4318_d11_disable(access, wait_us);
    bool closed = nx_bcm4318_access_close(access);
    if (!stopped || !closed) {
        nx_board_log("WLAN D11 cleanup failed\r\n");
        gpio[GPIO_HIGH] = WLAN_RESET;
        drain_writes();
        return false;
    }
    return orderly;
}

enum {
    D11_RNG = 0x65a, /* Linux b43 B43_MMIO_RNG, read as a halfword. */
    ENTROPY_WORDS = NX_WLAN_ENTROPY_RAW_BYTES / 2,
    ENTROPY_SAMPLE_TICKS = 74957, /* One millisecond at 74.9568 MHz. */
    ENTROPY_REPEAT_LIMIT = 4,
    ENTROPY_MIN_DISTINCT = ENTROPY_WORDS / 2,
    ENTROPY_CLOCK_STALL_LIMIT = 1024,
};

static struct {
    struct nx_bcm4318_access access;
    uint16_t words[ENTROPY_WORDS];
    uint16_t varied_bits;
    uint32_t last_sample, last_clock;
    unsigned collected, distinct, repeats, stalled_polls;
    bool terminal, borrowed, enabled, station;
} wlan_entropy;

static void entropy_wipe_samples(void)
{
    volatile uint16_t *words = wlan_entropy.words;
    for (unsigned i = 0; i < ENTROPY_WORDS; ++i) words[i] = 0;
    wlan_entropy.collected = 0;
    wlan_entropy.distinct = 0;
    wlan_entropy.repeats = 0;
    wlan_entropy.stalled_polls = 0;
    wlan_entropy.varied_bits = 0;
}

static bool entropy_close(void)
{
    if (!wlan_entropy.borrowed) return true;
    wlan_entropy.borrowed = false;
    return close_radio(&wlan_entropy.access, wlan_entropy.enabled);
}

void nx_board_wlan_entropy_cancel(void)
{
    if (!entropy_close()) wlan_entropy.terminal = true;
    entropy_wipe_samples();
}

static void entropy_yield_card(void)
{
    if (wlan_entropy.borrowed) nx_board_wlan_entropy_cancel();
}

static bool entropy_open(void)
{
    if (!open_d11(&wlan_entropy.access, NULL)) return false;
    wlan_entropy.borrowed = true;
    wlan_entropy.enabled = nx_bcm4318_d11_enable(&wlan_entropy.access, wait_us);
    if (!wlan_entropy.enabled) return false;

    /* Boot the proven PSM image and wake the PHY as b43 does before use.
     * The MAC stays suspended. No scan, association, or TX engine is started. */
    const struct nx_d11_io io = d11_io(&wlan_entropy.access);
    struct nx_d11_pio_rx rx;
    return start_openfwwf(&io, nx_wlan_ucode_start, ASSET_SIZE(ucode), &rx) &&
           radio_wake(&io);
}

static bool entropy_sample(struct nx_bcm4318_access *access)
{
    uint16_t word;
    if (!nx_bcm4318_read16(access, D11_RNG, &word)) return false;
    unsigned count = wlan_entropy.collected;
    if (count && word == wlan_entropy.words[count - 1]) {
        if (++wlan_entropy.repeats >= ENTROPY_REPEAT_LIMIT) return false;
    } else wlan_entropy.repeats = 0;

    unsigned i = 0;
    while (i < count && word != wlan_entropy.words[i]) ++i;
    if (i == count) ++wlan_entropy.distinct;
    wlan_entropy.words[count] = word;
    wlan_entropy.varied_bits |= word ^ wlan_entropy.words[0];
    ++wlan_entropy.collected;
    return true;
}

static enum nx_wlan_entropy_status entropy_finish(uint8_t *out, bool valid)
{
    bool closed = entropy_close();
    wlan_entropy.terminal = true;
    /* These checks reject failed buses, fixed bits and stuck/repetitive
     * output. They do not estimate the entropy of passing hardware. */
    valid = valid && closed && wlan_entropy.varied_bits == UINT16_MAX &&
            wlan_entropy.distinct >= ENTROPY_MIN_DISTINCT;
    if (valid) {
        for (unsigned i = 0; i < ENTROPY_WORDS; ++i) {
            uint16_t word = wlan_entropy.words[i];
            out[2 * i] = (uint8_t)word;
            out[2 * i + 1] = (uint8_t)(word >> 8);
        }
    }
    entropy_wipe_samples();
    return valid ? NX_WLAN_ENTROPY_READY : NX_WLAN_ENTROPY_UNAVAILABLE;
}

static bool run_scan(unsigned request, struct scan_target *target)
{
    static uint8_t ucode[UCODE_52_SIZE];
    struct nx_bcm4318_access access;
    struct nx_bcm4318_sprom sprom;
    struct nx_wlan_scan scan;
    struct scan_counts counts = {0};
    nx_wlan_scan_reset(&scan);
    if (wlan_link_leased) {
        if (request) nx_wlan_scan_result(request, 0, NULL, 0);
        return false;
    }
    nx_board_log("WLAN passive scan\r\n");
    bool rf_init = target && station_rf_init;
    bool ready = false;
    if (!prepare_passive_ucode(ucode)) nx_board_log("WLAN passive ucode mismatch\r\n");
    else if (open_d11(&access, rf_init ? &sprom : NULL)) {
        const struct nx_d11_io io = d11_io(&access);
        struct nx_d11_pio_rx rx;
        uint32_t mac;
        bool enabled = nx_bcm4318_d11_enable(&access, wait_us);
        if (!enabled) nx_board_log("WLAN passive D11 clock or reset failed\r\n");
        else if (!start_openfwwf(&io, ucode, sizeof ucode, &rx))
            nx_board_log("WLAN passive PSM or PIO init failed\r\n");
        else if (!configure_beacon_rx(&io, &mac)) nx_board_log("WLAN beacon RX setup failed\r\n");
        else if (!radio_wake(&io)) nx_board_log("WLAN initial RF tune failed\r\n");
        else if (rf_init && !oem_rx_setup(&io, sprom.words[0x72 / 2], station_ofdm, true))
            nx_board_log("WLAN candidate OEM RF setup failed\r\n");
        else if (!configure_rx_antenna(&io)) nx_board_log("WLAN RX antenna setup failed\r\n");
        else ready = scan_pass(&io, &rx, mac, &scan, &counts, target);
        if (ready && !rf_init && (target && target->accept ? !target->found : !scan.count)) {
            if (nx_bcm4318_read_sprom(&card, wait_us, &sprom)) {
                uint16_t boardflags = sprom.words[0x72 / 2];
                nx_board_log("WLAN OEM RX fallback\r\n");
                log_word("WLAN SPROM revision ", sprom.revision);
                log_word("WLAN SPROM board flags ", boardflags);
                ready = oem_rx_setup(&io, boardflags, target && station_ofdm, false) && configure_rx_antenna(&io) &&
                        scan_pass(&io, &rx, mac, &scan, &counts, target);
                if (!ready) nx_board_log("WLAN OEM RX fallback failed\r\n");
            } else nx_board_log("WLAN OEM RX skipped: SPROM unavailable\r\n");
        }
        ready = close_radio(&access, enabled) && ready;
    }
    log_word("WLAN channels ", counts.channels);
    log_word("WLAN RX frames ", counts.received);
    log_word("WLAN RX dropped ", counts.dropped);
    log_word("WLAN RX timeouts ", counts.timeouts);
    log_word("WLAN RX accepted ", counts.accepted);
    log_word("WLAN networks ", scan.count);
    nx_board_log(ready ? "WLAN passive scan complete\r\n" : "WLAN passive scan failed\r\n");
    if (request) nx_wlan_scan_result(request, ready, scan.networks, ready ? scan.count : 0);
    else if (!target && ready) {
        for (unsigned i = 0; i < scan.count; ++i) {
            nx_board_log(scan.networks[i].secured ? "WLAN secured: " : "WLAN open: ");
            nx_board_log(scan.networks[i].ssid);
            nx_board_log("\r\n");
        }
    }
    return ready;
}

void nx_board_wlan_scan(unsigned request)
{
    run_scan(request, NULL);
}

bool nx_board_wlan_find(bool (*accept)(void *, const uint8_t *, size_t, unsigned), void *context)
{
    if (!accept) return false;
    struct scan_target target = {.accept = accept, .context = context, .channel = station_channel};
    if (!run_scan(0, &target)) return false;
    /* A preferred boot channel must not prevent a switch to an AP on
     * another channel. Explicit UART channel selections remain strict. */
    if (target.found || !target.channel || station_channel_override) return target.found;
    nx_board_log("WLAN: Suche auf allen Kanaelen\r\n");
    target.channel = 0;
    return run_scan(0, &target) && target.found;
}

bool nx_board_wlan_visit_access_points(void (*visit)(void *, const uint8_t *, size_t, unsigned),
                                       void *context)
{
    struct scan_target target = {.visit = visit, .context = context};
    return visit && run_scan(0, &target);
}

enum nx_board_wlan_find_result nx_board_wlan_find_on_channel(
    unsigned channel, bool (*accept)(void *, const uint8_t *, size_t, unsigned), void *context)
{
    if (!accept || channel > LAST_CHANNEL) return NX_BOARD_WLAN_FIND_ERROR;
    struct scan_target target = {.accept = accept, .context = context, .channel = channel};
    if (!run_scan(0, &target)) return NX_BOARD_WLAN_FIND_ERROR;
    return target.found ? NX_BOARD_WLAN_FOUND : NX_BOARD_WLAN_NOT_FOUND;
}

static struct {
    struct nx_bcm4318_access access;
    struct nx_d11_pio_rx rx;
    struct nx_d11_pio_tx tx;
    bool enabled;
    uint8_t station[6], bssid[6];
    unsigned channel;
    uint16_t antenna;
    uint8_t wire[NX_D11_PIO_MAX_WIRE];
} link;

enum nx_wlan_entropy_status nx_board_wlan_entropy_poll(uint8_t out[NX_WLAN_ENTROPY_RAW_BYTES])
{
    if (!out || wlan_entropy.terminal) return NX_WLAN_ENTROPY_UNAVAILABLE;
    if (wlan_entropy.station != wlan_link_leased) {
        entropy_wipe_samples();
        wlan_entropy.station = wlan_link_leased;
    }
    if (!wlan_link_leased && !wlan_entropy.borrowed && !entropy_open())
        return entropy_finish(out, false);

    uint32_t now = *ahb_counter;
    if (wlan_entropy.collected && now - wlan_entropy.last_sample < ENTROPY_SAMPLE_TICKS) {
        if (now == wlan_entropy.last_clock) {
            if (++wlan_entropy.stalled_polls >= ENTROPY_CLOCK_STALL_LIMIT)
                return entropy_finish(out, false);
        } else wlan_entropy.stalled_polls = 0;
        wlan_entropy.last_clock = now;
        return NX_WLAN_ENTROPY_PENDING;
    }

    wlan_entropy.last_clock = wlan_entropy.last_sample = now;
    struct nx_bcm4318_access *access = wlan_link_leased ? &link.access : &wlan_entropy.access;
    if (!entropy_sample(access)) return entropy_finish(out, false);
    if (wlan_entropy.collected == ENTROPY_WORDS) return entropy_finish(out, true);
    return NX_WLAN_ENTROPY_PENDING;
}

static bool station_promiscuous;
static struct nx_board_wlan_rx_stats station_rx;

bool nx_board_wlan_set_rx_promiscuous(bool enabled)
{
    if (wlan_link_leased) return false;
    station_promiscuous = enabled;
    return true;
}

bool nx_board_wlan_set_ofdm(bool enabled)
{
    if (wlan_link_leased) return false;
    station_ofdm = enabled;
    return true;
}

bool nx_board_wlan_set_rf_init(bool enabled)
{
    if (wlan_link_leased) return false;
    station_rf_init = enabled;
    return true;
}

bool nx_board_wlan_set_cck_tx(bool enabled)
{
    if (wlan_link_leased) return false;
    station_cck = enabled;
    return true;
}

bool nx_board_wlan_set_station_channel(unsigned channel)
{
    if (wlan_link_leased || channel > LAST_CHANNEL) return false;
    station_channel = channel;
    station_channel_override = channel != 0;
    return true;
}

bool nx_board_wlan_set_rx_antenna(enum nx_board_wlan_antenna antenna)
{
    if (wlan_link_leased || (unsigned)antenna > NX_WLAN_ANTENNA_AUX) return false;
    station_antenna = antenna;
    return true;
}

struct nx_board_wlan_rx_stats nx_board_wlan_rx_stats(void)
{
    struct nx_board_wlan_rx_stats result;
    memcpy(&result, &station_rx, sizeof result);
    result.active = wlan_link_leased;
    result.selected_promiscuous = station_promiscuous;
    result.selected_ofdm = station_ofdm;
    result.selected_rf_init = station_rf_init;
    result.selected_channel = station_channel;
    result.selected_antenna = station_antenna;
    if (wlan_link_leased) memcpy(&result.pio, &link.rx.stats, sizeof result.pio);
    return result;
}

static bool is_unicast(const uint8_t mac[6])
{
    static const uint8_t zero[6] = {0};
    return mac && !(mac[0] & 1) && memcmp(mac, zero, 6);
}

static bool wlan_sprom_mac(const struct nx_bcm4318_sprom *sprom, uint8_t mac[6])
{
    /* Rev3 moves IL0MAC by one word. MAC octets are big-endian per word. */
    unsigned offset = sprom->revision == 3 ? 0x4a : 0x48;
    for (unsigned i = 0; i < 6; i += 2) {
        uint16_t w = sprom->words[(offset + i) / 2];
        mac[i] = (uint8_t)(w >> 8);
        mac[i + 1] = (uint8_t)w;
    }
    return is_unicast(mac);
}

static bool set_station_filter(const struct nx_d11_io *io, const uint8_t station[6], const uint8_t bssid[6])
{
    if (!write_filter(io, 0, station) || !write_filter(io, 3, bssid)) return false;
    uint8_t template[12];
    memcpy(template, station, 6);
    memcpy(template + 6, bssid, 6);
    for (unsigned i = 0; i < sizeof template; i += 4) {
        uint32_t word = (uint32_t)template[i] | (uint32_t)template[i + 1] << 8 |
                        (uint32_t)template[i + 2] << 16 | (uint32_t)template[i + 3] << 24;
        if (!io->write32(io->context, TEMPLATE_ADDRESS, MAC_BSSID_TEMPLATE + i) ||
            !io->write32(io->context, TEMPLATE_DATA, word)) return false;
    }
    return true;
}

int nx_board_wlan_scan_slice(unsigned request, unsigned channel)
{
    static struct nx_wlan_scan scan;
    static unsigned token, next;
    if (!wlan_link_leased || !request || !channel || channel > LAST_CHANNEL) return 0;
    if (link.tx.pending_cookie || link.rx.awaiting_data) return -1;
    if (channel == 1) {
        nx_wlan_scan_reset(&scan);
        token = request;
        next = 1;
    }
    if (token != request || channel != next) return 0;

    /* Keep the station's PSM and pairwise session alive. No TX can be
     * submitted during the synchronous dwell. Neither address filter
     * matches the station while listening away from the AP. */
    const struct nx_d11_io io = d11_io(&link.access);
    uint32_t original, listen;
    if (!io.read32(io.context, MACCTL, &original) || original == UINT32_MAX ||
        !(original & MAC_ENABLED)) return 0;
    original &= ~(uint32_t)MAC_ENABLED;
    struct scan_counts counts = {0};
    if (!suspend_mac(&io, original) || !configure_beacon_rx(&io, &listen) ||
        !scan_channel(&io, &link.rx, listen, channel, &scan, &counts, NULL) ||
        !io.write32(io.context, MACCTL, original) ||
        !set_station_filter(&io, link.station, link.bssid) ||
        !tune_radio(&io, link.channel) || !enable_mac(&io, original)) return 0;
    ++next;
    if (channel == LAST_CHANNEL) {
        if (!scan.count) return 0;
        log_word("WLAN networks ", scan.count);
        nx_wlan_scan_result(request, 1, scan.networks, scan.count);
    }
    return 1;
}

static bool configure_station_power(const struct nx_d11_io *io, uint16_t antenna)
{
    /* G-PHY analog rev3, RF2050 rev8. Use the high-attenuation end of the
     * b43 baseband and radio tables (8/14) with the rev8 mixer selection.
     * Keep the OEM RF52 value. Output power and LO/TSSI calibration are
     * unverified for this fixed near-field commissioning setting. */
    uint16_t dac, flags;
    return io->write16(io->context, PHY_ADDRESS, 0x60) &&
           io->read16(io->context, PHY_DATA, &dac) && dac != UINT16_MAX &&
           io->write16(io->context, PHY_DATA, (uint16_t)((dac & 0xffc3u) | (8u << 2))) &&
           rf_write(io, 0x43, 0x1e) &&
           io->write32(io->context, SHM_CONTROL, SHM_SHARED | (0x60u >> 2)) &&
           io->read16(io->context, SHM_DATA, &flags) && flags != UINT16_MAX &&
           io->write16(io->context, SHM_DATA, (uint16_t)(flags & ~0x80u)) &&
           io->write32(io->context, SHM_CONTROL, SHM_SHARED | (SHM_RF_ATTENUATION >> 2)) &&
           io->write16(io->context, SHM_DATA, 14) &&
           io->write32(io->context, SHM_CONTROL, SHM_SHARED | (0x22u >> 2)) &&
           io->write16(io->context, SHM_DATA + 2, (uint16_t)(0xfc00 | antenna));
}

static bool station_macctl(const struct nx_d11_io *io, uint32_t *mac)
{
    if (!io->read32(io->context, MACCTL, mac) || *mac == UINT32_MAX || (*mac & MAC_ENABLED)) return false;
    *mac &= ~(uint32_t)(MAC_AP | MAC_HWPS | MAC_PROMISC | MAC_BEACON_PROMISC |
                        MAC_KEEP_BAD | MAC_DISCARD_TX_STATUS);
    *mac |= MAC_AWAKE | MAC_DISCARD_PMQ;
    /* Load failed-FCS frames into the FIFO for diagnostics. The PIO parser
     * still discards them, and board-level address filtering stays active. */
    if (station_promiscuous) *mac |= MAC_PROMISC | MAC_KEEP_BAD;
    return io->write32(io->context, IRQ_MASK, 0) && io->write32(io->context, MAC_COMMAND, 0) &&
           io->write32(io->context, MACCTL, *mac);
}

bool nx_board_wlan_link_start(unsigned channel, const uint8_t bssid[6], uint8_t station_mac[6])
{
    if (wlan_link_leased || !is_unicast(bssid) || !station_mac || !channel || channel > LAST_CHANNEL)
        return false;
    struct nx_bcm4318_sprom sprom;
    if (!open_d11(&link.access, &sprom)) return false;
    wlan_link_leased = true;
    station_rx = (struct nx_board_wlan_rx_stats){0};
    memcpy(link.bssid, bssid, sizeof link.bssid);
    unsigned ant = (sprom.words[0x5c / 2] >> 12) & 3;
    link.antenna = ant == 1 ? 0 : ant == 2 ? 0x40 : 0xc0;
    link.channel = channel;
    const struct nx_d11_io io = d11_io(&link.access);
    uint32_t mac;
    if (!wlan_sprom_mac(&sprom, link.station)) nx_board_log("WLAN station SPROM MAC invalid\r\n");
    else if (!(link.enabled = nx_bcm4318_d11_enable(&link.access, wait_us)))
        nx_board_log("WLAN station D11 clock or reset failed\r\n");
    else if (!start_openfwwf(&io, nx_wlan_ucode_start, ASSET_SIZE(ucode), &link.rx))
        nx_board_log("WLAN station PSM or PIO init failed\r\n");
    else if (!radio_wake(&io) || !oem_rx_setup(&io, sprom.words[0x72 / 2], station_ofdm, station_rf_init) ||
             !configure_rx_antenna(&io) || !tune_radio(&io, channel))
        nx_board_log("WLAN station OEM RF setup failed\r\n");
    else if (!configure_station_power(&io, link.antenna))
        nx_board_log("WLAN station attenuation setup failed\r\n");
    else if (!station_macctl(&io, &mac) || !set_station_filter(&io, link.station, link.bssid))
        nx_board_log("WLAN station MAC filter setup failed\r\n");
    else if (!nx_d11_pio_tx_enable(&link.tx, &io) || !enable_mac(&io, mac))
        nx_board_log("WLAN station TX queue or MAC start failed\r\n");
    else {
        link.tx.cck = station_rx.cck_tx = station_cck;
        station_rx.promiscuous = station_promiscuous;
        station_rx.ofdm = station_ofdm;
        station_rx.rf_init = station_rf_init;
        station_rx.channel = channel;
        station_rx.antenna = station_antenna;
        link.rx.capture_bad_fcs = station_promiscuous;
#ifdef NX_BOARD_KEYS
        link.rx.service = nx_keys_sample;
#endif
        memcpy(station_mac, link.station, 6);
        log_word("WLAN station channel ", channel);
        return true;
    }
    nx_board_wlan_link_stop();
    return false;
}

void nx_board_wlan_link_stop(void)
{
    if (!wlan_link_leased) return;
    close_radio(&link.access, link.enabled);
    memcpy(&station_rx.pio, &link.rx.stats, sizeof station_rx.pio);
    memset(&link, 0, sizeof link);
    wlan_link_leased = false;
}

enum nx_d11_tx_result nx_board_wlan_link_send(const uint8_t *mpdu, size_t length)
{
    if (!wlan_link_leased) return NX_D11_TX_IO_ERROR;
    if (!mpdu || length < 24 || (mpdu[0] & 3) || (mpdu[1] & 0x84) ||
        memcmp(mpdu + 4, link.bssid, 6) || memcmp(mpdu + 10, link.station, 6))
        return NX_D11_TX_INVALID;
    unsigned type = mpdu[0] & 0x0c;
    if (type == 0) {
        unsigned subtype = mpdu[0] >> 4;
        if ((mpdu[1] & 0x43) || memcmp(mpdu + 16, link.bssid, 6) ||
            (subtype != 0 && subtype != 2 && subtype != 10 && subtype != 11 && subtype != 12))
            return NX_D11_TX_INVALID;
    } else if (mpdu[0] != 8 || (mpdu[1] & 3) != 1) return NX_D11_TX_INVALID;

    const struct nx_d11_io io = d11_io(&link.access);
    enum nx_d11_tx_result result = nx_d11_pio_tx_send(&link.tx, &io, link.channel, link.antenna, mpdu, length);
    if (result == NX_D11_TX_IO_ERROR) nx_board_wlan_link_stop();
    return result;
}

enum nx_d11_tx_result nx_board_wlan_link_tx_poll(struct nx_d11_tx_status *status)
{
    if (!wlan_link_leased || !status) return NX_D11_TX_IO_ERROR;
    const struct nx_d11_io io = d11_io(&link.access);
    return nx_d11_pio_tx_poll(&link.tx, &io, status);
}

enum nx_d11_pio_result nx_board_wlan_link_receive(struct nx_d11_pio_frame *frame)
{
    if (!frame) return NX_D11_PIO_IO_ERROR;
    *frame = (struct nx_d11_pio_frame){0};
    if (!wlan_link_leased) return NX_D11_PIO_IO_ERROR;
    const struct nx_d11_io io = d11_io(&link.access);
#ifdef NX_BOARD_IR_DIAG
    enum nx_keys_ir_phase phase = nx_keys_ir_phase_set(NX_KEYS_IR_WLAN_RX);
#endif
    enum nx_d11_pio_result result = nx_d11_pio_receive(&link.rx, &io, link.wire, sizeof link.wire, frame);
#ifdef NX_BOARD_IR_DIAG
    nx_keys_ir_phase_set(phase);
#endif
    if (result == NX_D11_PIO_IO_ERROR) nx_board_wlan_link_stop();
    if (result != NX_D11_PIO_FRAME && !frame->bad_fcs) return result;

    const uint8_t *mpdu = frame->mpdu;
    if (frame->length >= 24 && (!frame->channel || frame->channel == link.channel) &&
        !memcmp(mpdu + 10, link.bssid, 6) && ((mpdu[4] & 1) || !memcmp(mpdu + 4, link.station, 6))) {
        unsigned type = mpdu[0] & 0x0f, ds = mpdu[1] & 3;
        if (frame->bad_fcs) {
            /* A damaged header is only a candidate, never delivered or decrypted. */
            if (type == 8 && ds == 2) {
                ++station_rx.bad_ap_data;
                station_rx.bad_ap_protected += (mpdu[1] & 0x40) != 0;
            }
        } else if (type == 0 && ds == 0 && !memcmp(mpdu + 16, link.bssid, 6)) {
            ++station_rx.accepted_management;
            return NX_D11_PIO_FRAME;
        } else if (type == 8 && ds == 2) {
            ++station_rx.accepted_data;
            station_rx.ofdm_data += frame->ofdm;
            station_rx.retries += (mpdu[1] & 8) != 0;
            if (!frame->ofdm) ++station_rx.cck_data;
            else if (frame->rate == 8 || frame->rate == 12 || frame->rate == 13)
                ++station_rx.high_ofdm; /* 48, 54 or 36 Mbit/s */
            else ++station_rx.low_ofdm;
            if (mpdu[1] & 0x40) {
                if (mpdu[4] & 1) ++station_rx.protected_group;
                else {
                    ++station_rx.protected_unicast;
                    struct nx_board_wlan_jssi *jssi = frame->ofdm ? &station_rx.jssi_ofdm : &station_rx.jssi_cck;
                    ++jssi->samples;
                    jssi->last = frame->jssi;
                }
            }
            return NX_D11_PIO_FRAME;
        }
    }
    ++station_rx.filtered;
    *frame = (struct nx_d11_pio_frame){0};
    return NX_D11_PIO_DROPPED;
}
#endif
