#include "bcm4318_gphy.h"

#define MAC_GMODE UINT32_C(0x80000000)

enum {
    MACCTL = 0x120, IRQ_REASON = 0x128,
    MAC_ENABLED = 1u << 0, PSM_RUN = 1u << 1, MAC_SUSPENDED = 1u << 0,
    MAC_SHM = 1u << 8, MAC_IHR = 1u << 10,
    SHM_CONTROL = 0x160, SHM_DATA_HIGH = 0x166, HOST_FLAGS = 0x5e,
    SHM_SHARED = 1u << 16, HOST_FLAG_ACPR = 0x0080,
    PHY_VERSION = 0x3e0, PHY_TYPE_MASK = 0x0f00, PHY_G = 0x0200,
    PHY_G_REV7_ANALOG3 = 0x3207, PHY_ADDRESS = 0x3fc, PHY_DATA = 0x3fe,
    ANALOG_CONTROL = 0x3e6,
    CHANNEL = 0x3f0, CHANNEL_EXT = 0x3f4, CHANNEL_EXT_CLEAR = 0x0840,
    RF_SELECT = 0x3f6, RF_DATA_HIGH = 0x3f8, RF_DATA_LOW = 0x3fa,
    RF_ID = 1, RF_READ = 0x80, RF_SYNTH = 0x5c,
    SYNTH_SETTLE_US = 2000,
    OFDM_VERSION = 0x400, OFDM_ENCORE = 0x449, OFDM_ENCORE_ENABLE = 0x0200,
    OFDM_TABLE_ADDRESS = 0x472, OFDM_TABLE_DATA = 0x473, OFDM_TABLE_SHIFT = 10,
    G_TABLE_ADDRESS = 0x803, G_TABLE_DATA = 0x804,
    SPROM_FEM = 0x0800, SPROM_EXT_LNA = 0x1000,
    HOST_FLAG_ANTENNA_DIVERSITY = 1u << 0,
    OFDM_BASEBAND = 0x401, OFDM_RX_ANTENNA = 0x0180, OFDM_RX_ANTENNA_SHIFT = 7,
    OFDM_ANTENNA_SETTLE = 0x48c, OFDM_AUTO_RX_DIVERSITY = 0x2000,
};

static bool mac_suspended(const struct nx_d11_io *io, uint32_t required)
{
    uint32_t mac, irq;
    required |= MAC_SHM | MAC_IHR;
    return io->read32(io->context, MACCTL, &mac) &&
           (mac & (MAC_ENABLED | required)) == required &&
           (!(mac & PSM_RUN) || (io->read32(io->context, IRQ_REASON, &irq) &&
                                 irq != UINT32_MAX && (irq & MAC_SUSPENDED)));
}

static bool matching_radio(const struct nx_d11_io *io, uint16_t mask, uint16_t expected)
{
    uint16_t phy, low, high;
    return io->read16(io->context, PHY_VERSION, &phy) &&
           (phy & mask) == expected &&
           io->write16(io->context, RF_SELECT, RF_ID) &&
           io->read16(io->context, RF_DATA_LOW, &low) &&
           io->write16(io->context, RF_SELECT, RF_ID) &&
           io->read16(io->context, RF_DATA_HIGH, &high) &&
           ((uint32_t)high << 16 | low) == UINT32_C(0x8205017f);
}

static bool phy_read(const struct nx_d11_io *io, uint16_t address, uint16_t *value)
{
    return io->write16(io->context, PHY_ADDRESS, address) &&
           io->read16(io->context, PHY_DATA, value) && *value != UINT16_MAX;
}

static bool phy_write(const struct nx_d11_io *io, uint16_t address, uint16_t value)
{
    return io->write16(io->context, PHY_ADDRESS, address) &&
           io->write16(io->context, PHY_DATA, value);
}

static bool phy_update(const struct nx_d11_io *io, uint16_t address, uint16_t keep, uint16_t set)
{
    uint16_t current;
    return phy_read(io, address, &current) && phy_write(io, address, (uint16_t)((current & keep) | set));
}

static bool rf_write(const struct nx_d11_io *io, uint16_t address, uint16_t value)
{
    return io->write16(io->context, RF_SELECT, address) &&
           io->write16(io->context, RF_DATA_LOW, value);
}

static bool rf_set(const struct nx_d11_io *io, uint16_t address, uint16_t bits)
{
    uint16_t current;
    return io->write16(io->context, RF_SELECT, address | RF_READ) &&
           io->read16(io->context, RF_DATA_LOW, &current) && current != UINT16_MAX &&
           rf_write(io, address, (uint16_t)(current | bits));
}

bool nx_d11_gphy_finish_rx_b6(const struct nx_d11_io *io, unsigned channel)
{
    if (channel < 1 || channel > 13 || !io || !io->read16 || !io->read32 ||
        !io->write16 || !io->write32 || !io->delay_us || !mac_suspended(io, MAC_GMODE) ||
        !matching_radio(io, UINT16_MAX, PHY_G_REV7_ANALOG3)) return false;

    /* TerraTec 6921 0x6023cf2c..0x6023cfea and 0x6023d044..0x6023d078,
     * corresponding to the BCM2050 rev8 branch of b43_phy_initb6().
     * The MAC stays suspended across both temporary channel changes. */
    bool tuned = nx_d11_gphy_set_channel(io, channel < 8 ? 13 : 1);
    bool programmed = tuned && rf_write(io, 0x50, 0x20) && rf_write(io, 0x50, 0x23);
    if (programmed) {
        io->delay_us(io->context, 40);
        programmed = rf_set(io, 0x7c, 2);
        bool released = rf_write(io, 0x50, 0x20);
        programmed = programmed && released && rf_set(io, 0x7a, 7);
    }
    bool restored = nx_d11_gphy_set_channel(io, channel);
    return programmed && restored && phy_write(io, 0x14, 0x0200) &&
           phy_write(io, 0x2a, 0x88c2) && phy_write(io, 0x38, 0x0668) &&
           phy_update(io, 0x02, 0xffc0, 0x0004) && io->write16(io->context, ANALOG_CONTROL, 0);
}

static bool ofdm_table_write(const struct nx_d11_io *io, unsigned table, unsigned offset,
                             const uint16_t *entries, unsigned count)
{
    if (!phy_write(io, OFDM_TABLE_ADDRESS, (uint16_t)((table << OFDM_TABLE_SHIFT) | offset)) ||
        !io->write16(io->context, PHY_ADDRESS, OFDM_TABLE_DATA)) return false;
    /* Each I-port write advances the 16-bit table cursor. */
    for (unsigned i = 0; i < count; ++i)
        if (!io->write16(io->context, PHY_DATA, entries[i])) return false;
    return true;
}

static bool ofdm_receive_tables(const struct nx_d11_io *io, bool encore)
{
    /* Receiver tables from Linux b43 tables.c. The minimum-sigma curve
     * mirrors its leading edge about the DC subcarrier. */
    static const uint16_t noise_figure[8] = {0x5484, 0x3c40};
    static const uint16_t noise_scale[27] = {
        0xd8dd, 0xcbd4, 0xbcc0, 0xb6b7, 0xb2b0, 0xadad, 0xa7a9, 0x9fa1,
        0x969b, 0x9195, 0x8f8f, 0x8a8a, 0x8a8a, 0x8a00, 0x8a8a, 0x8f8a,
        0x918f, 0x9695, 0x9f9b, 0xa7a1, 0xada9, 0xb2ad, 0xb6b0, 0xbcb7,
        0xcbc0, 0xd8d4, 0x00dd,
    };
    static const uint16_t sigma_edge[] = {
        0xde, 0xdc, 0xda, 0xd8, 0xd6, 0xd4, 0xd2, 0xcf, 0xcd, 0xca, 0xc7, 0xc4, 0xc1,
    };
    uint16_t rssi[64], sigma[53], scale_encore[27], rssi_offset[32];
    for (unsigned i = 0; i < 64; ++i) rssi[i] = (uint16_t)i;
    for (unsigned i = 0; i < 53; ++i) sigma[i] = 0xbe;
    for (unsigned i = 0; i < sizeof sigma_edge / sizeof *sigma_edge; ++i)
        sigma[i] = sigma[52 - i] = sigma_edge[i];
    sigma[26] = 0;
    for (unsigned i = 0; i < 27; ++i) scale_encore[i] = 0xa4a4;
    scale_encore[13] = 0xa400;
    scale_encore[26] = 0x00a4;
    for (unsigned i = 0; i < 32; ++i) rssi_offset[i] = 0x0820;
    return ofdm_table_write(io, 0x10, 0, rssi, 64) &&
           ofdm_table_write(io, 0x06, 0, noise_figure, 8) &&
           ofdm_table_write(io, 0x05, 0, encore ? scale_encore : noise_scale, 27) &&
           ofdm_table_write(io, 0x14, 0, sigma, 53) &&
           ofdm_table_write(io, 0x04, 0, rssi_offset, 32);
}

static bool ofdm_receive_gain(const struct nx_d11_io *io)
{
    static const uint16_t agc1[] = {254, 13, 19, 25};
    static const uint16_t agc3[] = {0, 7, 16, 28};
    static const struct { uint16_t address, keep, value; } gain_fields[] = {
        {0x4a5, 0x00ff, 0x5700}, /* CCK shift workaround */
        {0x41a, 0xc000, 0x2b8f},
        {0x48c, 0xf0ff, 0x0300}, /* Antenna switch settling */
        {0x4a0, 0xf0f0, 0x0108},
        {0x4a1, 0xf0ff, 0x0600},
        {0x4a2, 0xf0ff, 0x0700},
        {0x488, 0xc000, 0x021c},
        {0x496, 0x0000, 0x1a1c},
        {0x489, 0xc000, 0x0220},
        {0x482, 0xff00, 0x002e},
        {0x481, 0x0000, 0x2c28},
        {0x41b, 0xffe1, 0x0000},
        {0x41f, 0x0000, 0x287a},
        {0x420, 0x0ff0, 0x3004}, /* LPF gain, preserve middle bits */
        {0x422, 0x0000, 0x287a},
        {0x4a8, 0x8080, 0x7874}, /* Diversity search gain/index */
        {0x48e, 0x0000, 0x1c00},
    };
    if (!ofdm_table_write(io, 0, 0, agc1, 4)) return false;
    /* The required RF 0x7a bit 3 is already set by base PHY setup. */
    for (unsigned i = 0; i < sizeof gain_fields / sizeof *gain_fields; ++i) {
        uint16_t address = gain_fields[i].address, value = gain_fields[i].value;
        if (gain_fields[i].keep) {
            if (!phy_update(io, address, gain_fields[i].keep, value)) return false;
        } else if (!phy_write(io, address, value)) return false;
    }
    uint16_t readback;
    return ofdm_table_write(io, 2, 0, agc3, 4) && phy_update(io, 0x426, 0xeffc, 0) &&
           phy_read(io, OFDM_VERSION, &readback);
}

static bool ofdm_board_gain(const struct nx_d11_io *io, uint16_t boardflags)
{
    static const uint16_t gain[] = {2, 1};
    static const uint16_t external_gain[] = {1, 1, 1, 0};
    static const uint16_t zero[] = {0, 0};
    if (!ofdm_table_write(io, 1, 1, gain, 2)) return false;
    if ((boardflags & SPROM_EXT_LNA) &&
        (!phy_update(io, 0x811, 0xf7ff, 0) || !ofdm_table_write(io, 1, 0x20, external_gain, 4) ||
         !ofdm_table_write(io, 1, 0, zero, 1) || !ofdm_table_write(io, 1, 3, gain, 1))) return false;
    if ((boardflags & SPROM_FEM) &&
        (!phy_write(io, G_TABLE_ADDRESS, 0x3120) || !phy_write(io, G_TABLE_DATA, 0xc480))) return false;
    return ofdm_table_write(io, 0x11, 4, zero, 2);
}

bool nx_d11_gphy_init_ofdm(const struct nx_d11_io *io, uint16_t boardflags_lo)
{
    /* Static receive path from Linux b43 wa.c, tables.c and phy_g.c.
     * TerraTec 6921 calls the corresponding OFDM setup from 0x60245902,
     * followed by the rev7 workarounds at 0x602395a6. No loopback, LO,
     * transmit gain or TSSI calibration is performed here. */
    uint16_t encore, version;
    if (boardflags_lo == UINT16_MAX || !io || !io->read16 || !io->read32 || !io->write16 ||
        !mac_suspended(io, MAC_GMODE) || !matching_radio(io, UINT16_MAX, PHY_G_REV7_ANALOG3) ||
        !phy_read(io, OFDM_VERSION, &version) || !phy_read(io, OFDM_ENCORE, &encore)) return false;

    bool encore_enabled = (encore & OFDM_ENCORE_ENABLE) != 0;
    if (!phy_write(io, OFDM_ENCORE, encore_enabled ? (uint16_t)(encore | 0x0010) :
                   (uint16_t)(encore & 0xefef)) ||
        !phy_write(io, G_TABLE_ADDRESS, 0xba98) || !phy_write(io, G_TABLE_DATA, 0xc480) ||
        !phy_write(io, 0x4c0, 0x0098) || !phy_write(io, 0x4c1, 0x0070) ||
        !phy_write(io, 0x4c9, 0x0080) || !phy_update(io, 0x42b, UINT16_MAX, 0x0800) ||
        !ofdm_receive_tables(io, encore_enabled) || !ofdm_receive_gain(io)) return false;

    unsigned revision = version & 0xff;
    if (revision > 2) {
        if (!phy_write(io, 0x403, 0x1000)) return false;
    } else {
        static const uint16_t dac[] = {0x1044, 0x7201}, dac6[] = {0x0040};
        if (!ofdm_table_write(io, 0x0c, 3, dac, 2) || !ofdm_table_write(io, 0x0c, 6, dac6, 1))
            return false;
    }
    static const uint16_t tr_power[] = {15, 20};
    if (!ofdm_table_write(io, 0x0f, 2, tr_power, 2) || !ofdm_board_gain(io, boardflags_lo)) return false;
    if ((revision == 3 || revision == 5) &&
        (!phy_write(io, 0x4c2, 0x1816) || !phy_write(io, 0x4c3, 0x8006))) return false;
    if (revision == 5 && !phy_update(io, 0x4cc, 0x00ff, 0x1f00)) return false;
    return phy_write(io, 0x47e, 0x0078) && phy_read(io, OFDM_VERSION, &version);
}

bool nx_d11_gphy_set_rx_antenna(const struct nx_d11_io *io, unsigned antenna)
{
    if (antenna > 1 || !io || !io->read16 || !io->read32 || !io->write16 || !io->write32 ||
        !mac_suspended(io, MAC_GMODE) || !matching_radio(io, UINT16_MAX, PHY_G_REV7_ANALOG3))
        return false;

    /* TerraTec 6921 0x60255d1c (WLC_SET_ANTDIV) disables the microcode
     * helper before setting the PHY antenna and rev7 receive controls.
     * Its fixed antenna path leaves the helper disabled. */
    uint16_t flags;
    return io->write32(io->context, SHM_CONTROL, SHM_SHARED | (HOST_FLAGS >> 2)) &&
           io->read16(io->context, SHM_DATA_HIGH, &flags) && flags != UINT16_MAX &&
           io->write16(io->context, SHM_DATA_HIGH, (uint16_t)(flags & ~HOST_FLAG_ANTENNA_DIVERSITY)) &&
           phy_update(io, OFDM_BASEBAND, (uint16_t)~OFDM_RX_ANTENNA,
                      (uint16_t)(antenna << OFDM_RX_ANTENNA_SHIFT)) &&
           phy_update(io, OFDM_ANTENNA_SETTLE, (uint16_t)~OFDM_AUTO_RX_DIVERSITY, 0) &&
           phy_update(io, 0x461, UINT16_MAX, 0x0010) &&
           phy_update(io, 0x4ad, 0xff00, 0x0015) &&
           phy_update(io, 0x427, 0xff00, 0x0008) &&
           phy_write(io, 0x49b, 0x00dc);
}

static bool set_channel_controls(const struct nx_d11_io *io)
{
    uint16_t host_flags, ext;
    /* 6921 0x6024d76c–0x6024d78a and 0x6024ac50 set the low SHM host
     * flag for G-PHY. The non-14 branch at 0x6024d878 clears two bits. */
    return io->write32(io->context, SHM_CONTROL, SHM_SHARED | (HOST_FLAGS >> 2)) &&
           io->read16(io->context, SHM_DATA_HIGH, &host_flags) && host_flags != UINT16_MAX &&
           ((host_flags & HOST_FLAG_ACPR) ||
            io->write16(io->context, SHM_DATA_HIGH, host_flags | HOST_FLAG_ACPR)) &&
           io->read16(io->context, CHANNEL_EXT, &ext) && ext != UINT16_MAX &&
           io->write16(io->context, CHANNEL_EXT, (uint16_t)(ext & ~CHANNEL_EXT_CLEAR));
}

bool nx_d11_gphy_set_channel(const struct nx_d11_io *io, unsigned channel)
{
    if (channel < 1 || channel > 13 || !io || !io->read16 || !io->read32 ||
        !io->write16 || !io->write32 || !io->delay_us ||
        !mac_suspended(io, 0) || !matching_radio(io, PHY_TYPE_MASK, PHY_G)) return false;

    uint16_t saved;
    if (!io->write16(io->context, RF_SELECT, RF_SYNTH | RF_READ) ||
        !io->read16(io->context, RF_DATA_LOW, &saved) || saved == UINT16_MAX) return false;

    /* 6921 0x6024d73a–0x6024d760 and 0x6024d8c0–0x6024d8e2 bracket the
     * channel code with the rev8 workaround. Channel code is MHz minus 2400. */
    bool tuned = rf_write(io, RF_SYNTH, (uint16_t)((saved & 0x00f0u) | 5u)) &&
                 io->write16(io->context, CHANNEL, (uint16_t)(12 + 5 * (channel - 1))) &&
                 set_channel_controls(io);
    io->delay_us(io->context, SYNTH_SETTLE_US);
    bool restored = rf_write(io, RF_SYNTH, saved);
    return tuned && restored;
}
