#include "bcm4318_gphy.h"

#include <assert.h>
#include <stdio.h>

enum {
    MACCTL = 0x120, IRQ = 0x128,
    SHM_CONTROL = 0x160, SHM_FLAGS = 0x166,
    PHY_VERSION = 0x3e0, CHANNEL = 0x3f0, CHANNEL_EXT = 0x3f4,
    RF_SELECT = 0x3f6, RF_HIGH = 0x3f8, RF_LOW = 0x3fa,
    PHY_ADDRESS = 0x3fc, PHY_DATA = 0x3fe,
    OFDM_TABLE_ADDRESS = 0x472, OFDM_TABLE_DATA = 0x473,
    G_TABLE_ADDRESS = 0x803, G_TABLE_DATA = 0x804,
    PHY_G = 0x3207, RADIO_ORIGINAL = 0xa39e,
};

struct event {
    enum { READ16, READ32, WRITE16, WRITE32, DELAY } kind;
    unsigned offset;
    uint32_t value;
};

struct radio {
    uint16_t phy, selector, synth, host_flags, ext;
    uint16_t phy_address, table_address, phy_registers[0x816], ofdm[21][64];
    uint16_t original_tr, fem_tr;
    uint32_t mac, irq, radio_id, shm;
    unsigned event_count, fail_at;
    struct event events[512];
};

static struct radio fixture(void)
{
    return (struct radio){
        .phy = PHY_G, .radio_id = UINT32_C(0x8205017f), .synth = RADIO_ORIGINAL,
        .mac = 0x80020502, .irq = 1, .host_flags = 0x4200, .ext = 0x89d7,
    };
}

static bool record(struct radio *r, struct event event)
{
    assert(r->event_count < sizeof r->events / sizeof *r->events);
    r->events[r->event_count++] = event;
    return r->event_count != r->fail_at;
}

static bool read16(void *context, unsigned offset, uint16_t *value)
{
    struct radio *r = context;
    switch (offset) {
    case PHY_VERSION: *value = r->phy; break;
    case PHY_DATA: *value = r->phy_registers[r->phy_address]; break;
    case RF_HIGH:
        assert(r->selector == 1);
        *value = (uint16_t)(r->radio_id >> 16);
        break;
    case RF_LOW:
        assert(r->selector == 1 || r->selector == 0xdc);
        *value = r->selector == 1 ? (uint16_t)r->radio_id : r->synth;
        break;
    case SHM_FLAGS:
        assert(r->shm == 0x10017);
        *value = r->host_flags;
        break;
    case CHANNEL_EXT: *value = r->ext; break;
    default: assert(false); return false;
    }
    return record(r, (struct event){READ16, offset, *value});
}

static bool read32(void *context, unsigned offset, uint32_t *value)
{
    struct radio *r = context;
    assert(offset == MACCTL || offset == IRQ);
    *value = offset == MACCTL ? r->mac : r->irq;
    return record(r, (struct event){READ32, offset, *value});
}

static bool write16(void *context, unsigned offset, uint16_t value)
{
    struct radio *r = context;
    switch (offset) {
    case PHY_ADDRESS:
        assert(value < sizeof r->phy_registers / sizeof *r->phy_registers);
        r->phy_address = value;
        break;
    case PHY_DATA:
        switch (r->phy_address) {
        case OFDM_TABLE_ADDRESS: r->table_address = value; break;
        case OFDM_TABLE_DATA: {
            unsigned number = r->table_address >> 10, index = r->table_address & 0x3ff;
            assert(number < 21 && index < 64);
            r->ofdm[number][index] = value;
            ++r->table_address;
            break;
        }
        case G_TABLE_DATA:
            assert(r->phy_registers[G_TABLE_ADDRESS] == 0xba98 || r->phy_registers[G_TABLE_ADDRESS] == 0x3120);
            if (r->phy_registers[G_TABLE_ADDRESS] == 0xba98) r->original_tr = value;
            else r->fem_tr = value;
            break;
        default: break;
        }
        r->phy_registers[r->phy_address] = value;
        break;
    case RF_SELECT:
        assert(value == 1 || value == 0x5c || value == 0xdc);
        r->selector = value;
        break;
    case RF_LOW:
        assert(r->selector == 0x5c);
        r->synth = value;
        break;
    case CHANNEL:
        assert(value >= 12 && value <= 72);
        break;
    case SHM_FLAGS:
        assert(r->shm == 0x10017);
        r->host_flags = value;
        break;
    case CHANNEL_EXT: r->ext = value; break;
    default: assert(false); return false;
    }
    /* A failed write can still change a register before I/O reports failure. */
    return record(r, (struct event){WRITE16, offset, value});
}

static bool write32(void *context, unsigned offset, uint32_t value)
{
    struct radio *r = context;
    assert(offset == SHM_CONTROL && value == 0x10017);
    r->shm = value;
    return record(r, (struct event){WRITE32, offset, value});
}

static void delay_us(void *context, unsigned delay)
{
    assert(delay == 2000);
    (void)record(context, (struct event){DELAY, 0, delay});
}

static bool tune(struct radio *r, unsigned channel)
{
    const struct nx_d11_io io = {
        .context = r, .read16 = read16, .read32 = read32,
        .write16 = write16, .write32 = write32, .delay_us = delay_us,
    };
    return nx_d11_gphy_set_channel(&io, channel);
}

static bool init_ofdm(struct radio *r, uint16_t flags)
{
    const struct nx_d11_io io = {
        .context = r, .read16 = read16, .read32 = read32, .write16 = write16,
    };
    return nx_d11_gphy_init_ofdm(&io, flags);
}

static bool rx_antenna(struct radio *r, unsigned antenna)
{
    const struct nx_d11_io io = {
        .context = r, .read16 = read16, .read32 = read32, .write16 = write16, .write32 = write32,
    };
    return nx_d11_gphy_set_rx_antenna(&io, antenna);
}

static void expect(struct event seen, struct event expected)
{
    assert(seen.kind == expected.kind && seen.offset == expected.offset && seen.value == expected.value);
}

static void channels(void)
{
    static const unsigned channel_codes[] = {12, 17, 22, 27, 32, 37, 42, 47, 52, 57, 62, 67, 72};
    for (unsigned i = 0; i < sizeof channel_codes / sizeof *channel_codes; ++i) {
        struct radio r = fixture();
        assert(tune(&r, i + 1));
        const struct event expected[] = {
            {READ32, MACCTL, 0x80020502}, {READ32, IRQ, 1}, {READ16, PHY_VERSION, PHY_G},
            {WRITE16, RF_SELECT, 1}, {READ16, RF_LOW, 0x017f},
            {WRITE16, RF_SELECT, 1}, {READ16, RF_HIGH, 0x8205},
            {WRITE16, RF_SELECT, 0xdc}, {READ16, RF_LOW, RADIO_ORIGINAL},
            {WRITE16, RF_SELECT, 0x5c}, {WRITE16, RF_LOW, 0x95},
            {WRITE16, CHANNEL, channel_codes[i]},
            {WRITE32, SHM_CONTROL, 0x10017}, {READ16, SHM_FLAGS, 0x4200},
            {WRITE16, SHM_FLAGS, 0x4280}, {READ16, CHANNEL_EXT, 0x89d7},
            {WRITE16, CHANNEL_EXT, 0x8197}, {DELAY, 0, 2000},
            {WRITE16, RF_SELECT, 0x5c}, {WRITE16, RF_LOW, RADIO_ORIGINAL},
        };
        assert(r.event_count == sizeof expected / sizeof *expected);
        for (unsigned j = 0; j < r.event_count; ++j) expect(r.events[j], expected[j]);
        assert(r.host_flags == 0x4280 && r.ext == 0x8197 && r.synth == RADIO_ORIGINAL);
    }
}

static void guards(void)
{
    struct radio r = fixture();
    assert(!tune(&r, 0) && !tune(&r, 14) && !tune(&r, 255) && !r.event_count);
    r.mac |= 1;
    assert(!tune(&r, 6) && r.event_count == 1); /* Active MAC. */
    r = fixture();
    r.irq = 0;
    assert(!tune(&r, 6) && r.event_count == 2); /* PSM has not acknowledged suspension. */
    r = fixture();
    r.irq = UINT32_MAX;
    assert(!tune(&r, 6) && r.event_count == 2);
    r = fixture();
    r.phy = 0x3307;
    assert(!tune(&r, 6) && r.event_count == 3);
    r = fixture();
    r.radio_id = 0x7205017f;
    assert(!tune(&r, 6) && r.event_count == 7 && r.synth == RADIO_ORIGINAL);
    r = fixture();
    r.radio_id = 0x8206017f;
    assert(!tune(&r, 6) && r.event_count == 7 && r.synth == RADIO_ORIGINAL);
    r = fixture();
    r.host_flags = 0x4280;
    assert(tune(&r, 6) && r.event_count == 19);
    expect(r.events[14], (struct event){READ16, CHANNEL_EXT, 0x89d7});
}

static void failures(void)
{
    struct radio r = fixture();
    r.fail_at = 9;
    assert(!tune(&r, 6) && r.event_count == 9 && r.synth == RADIO_ORIGINAL);
    for (unsigned fail_at = 10; fail_at <= 17; ++fail_at) {
        r = fixture();
        r.fail_at = fail_at;
        assert(!tune(&r, 6) && r.synth == RADIO_ORIGINAL);
        expect(r.events[r.event_count - 3], (struct event){DELAY, 0, 2000});
        expect(r.events[r.event_count - 1], (struct event){WRITE16, RF_LOW, RADIO_ORIGINAL});
    }
    r = fixture();
    r.fail_at = 20;
    assert(!tune(&r, 6)); /* Even a failed restoration must be reported. */
}

static void ofdm_on_board(void)
{
    struct radio r = fixture();
    r.phy_registers[0x400] = 4;
    r.phy_registers[0x449] = 0x1014;
    r.phy_registers[0x42b] = 0x2001;
    r.phy_registers[0x420] = 0xfc9e;
    r.phy_registers[0x4a0] = 0x2a5a;
    r.phy_registers[0x426] = 0x13f3;
    for (unsigned i = 0; i < 21; ++i)
        for (unsigned j = 0; j < 64; ++j) r.ofdm[i][j] = 0xffff;

    assert(init_ofdm(&r, 0x6a49)); /* CRC-verified board flags from the iRadio. */
    assert(r.mac == 0x80020502 && r.irq == 1 && r.synth == RADIO_ORIGINAL);
    for (unsigned i = 0; i < r.event_count; ++i) {
        struct event e = r.events[i];
        assert(e.kind != WRITE32 && e.kind != DELAY);
        if (e.kind == WRITE16) assert(e.offset == PHY_ADDRESS || e.offset == PHY_DATA ||
                                     (e.offset == RF_SELECT && e.value == 1));
    }
    assert(r.original_tr == 0xc480 && r.fem_tr == 0xc480);
    assert(r.phy_registers[0x449] == 4 && r.phy_registers[0x403] == 0x1000);
    assert(r.phy_registers[0x4c0] == 0x0098 && r.phy_registers[0x4c1] == 0x0070);
    assert(r.phy_registers[0x4c2] == 0 && r.phy_registers[0x4c3] == 0 && r.phy_registers[0x4cc] == 0);
    assert(r.phy_registers[0x42b] == 0x2801 && r.phy_registers[0x426] == 0x03f0);
    assert(r.phy_registers[0x420] == 0x3c94 && r.phy_registers[0x4a0] == 0x2158);
    assert(r.phy_registers[0x47e] == 0x0078 && r.phy_address == 0x400);
    for (unsigned i = 0; i < 64; ++i) assert(r.ofdm[0x10][i] == i);
    assert(r.ofdm[6][0] == 0x5484 && r.ofdm[6][1] == 0x3c40);
    for (unsigned i = 2; i < 8; ++i) assert(r.ofdm[6][i] == 0);
    assert(r.ofdm[6][8] == 0xffff);
    assert(r.ofdm[5][0] == 0xd8dd && r.ofdm[5][13] == 0x8a00 && r.ofdm[5][26] == 0x00dd);
    assert(r.ofdm[5][27] == 0xffff);
    for (unsigned i = 0; i < 26; ++i) assert(r.ofdm[0x14][i] == r.ofdm[0x14][52 - i]);
    assert(r.ofdm[0x14][0] == 0xde && r.ofdm[0x14][12] == 0xc1 && r.ofdm[0x14][13] == 0xbe);
    assert(r.ofdm[0x14][26] == 0 && r.ofdm[0x14][53] == 0xffff);
    for (unsigned i = 0; i < 32; ++i) assert(r.ofdm[4][i] == 0x0820);
    assert(r.ofdm[4][32] == 0xffff);
    assert(r.ofdm[0][0] == 254 && r.ofdm[0][3] == 25 && r.ofdm[2][1] == 7 && r.ofdm[2][3] == 28);
    assert(r.ofdm[1][1] == 2 && r.ofdm[1][2] == 1 && r.ofdm[1][0x20] == 0xffff);
    assert(r.ofdm[0x0f][2] == 15 && r.ofdm[0x0f][3] == 20);
    assert(r.ofdm[0x11][4] == 0 && r.ofdm[0x11][5] == 0 && r.ofdm[0x11][6] == 0xffff);
}

static void ofdm_variants(void)
{
    struct radio r = fixture();
    r.phy_registers[0x400] = 0x0305;
    r.phy_registers[0x449] = 0x0202;
    r.phy_registers[0x4cc] = 0x34a7;
    r.phy_registers[0x811] = 0x0c15;
    assert(init_ofdm(&r, 0x1000));
    assert(r.phy_registers[0x449] == 0x0212 && r.ofdm[5][0] == 0xa4a4);
    assert(r.ofdm[5][13] == 0xa400 && r.ofdm[5][26] == 0x00a4);
    assert(r.phy_registers[0x4c2] == 0x1816 && r.phy_registers[0x4c3] == 0x8006);
    assert(r.phy_registers[0x4cc] == 0x1fa7 && r.phy_registers[0x811] == 0x0415);
    assert(r.fem_tr == 0 && r.ofdm[1][0x20] == 1 && r.ofdm[1][0x22] == 1 && r.ofdm[1][0x23] == 0);
    assert(r.ofdm[1][3] == 2);

    r = fixture();
    r.phy_registers[0x400] = 2;
    assert(init_ofdm(&r, 0));
    assert(r.phy_registers[0x403] == 0);
    assert(r.ofdm[0xc][3] == 0x1044 && r.ofdm[0xc][4] == 0x7201 && r.ofdm[0xc][6] == 0x0040);
}

static void ofdm_guards_and_failures(void)
{
    struct radio r = fixture();
    assert(!init_ofdm(&r, UINT16_MAX) && r.event_count == 0);
    r.mac |= 1;
    assert(!init_ofdm(&r, 0) && r.event_count == 1);
    r = fixture();
    r.mac &= 0x7fffffffu;
    assert(!init_ofdm(&r, 0) && r.event_count == 1);
    r = fixture();
    r.irq = 0;
    assert(!init_ofdm(&r, 0) && r.event_count == 2);
    r = fixture();
    r.phy = 0x3206;
    assert(!init_ofdm(&r, 0) && r.event_count == 3);
    r = fixture();
    r.radio_id = 0x7205017f;
    assert(!init_ofdm(&r, 0) && r.event_count == 7);
    r = fixture();
    r.phy_registers[0x400] = UINT16_MAX;
    assert(!init_ofdm(&r, 0) && r.event_count == 9);

    r = fixture();
    assert(init_ofdm(&r, 0x6a49));
    unsigned operations = r.event_count;
    for (unsigned fail_at = 1; fail_at <= operations; ++fail_at) {
        r = fixture();
        r.fail_at = fail_at;
        assert(!init_ofdm(&r, 0x6a49) && r.event_count == fail_at);
        assert(r.mac == 0x80020502 && r.irq == 1 && r.synth == RADIO_ORIGINAL);
    }
}

static void fixed_rx_antenna(void)
{
    for (unsigned antenna = 0; antenna < 2; ++antenna) {
        struct radio r = fixture();
        r.host_flags = 0x4281;
        r.phy_registers[0x401] = 0xa5ef;
        r.phy_registers[0x48c] = 0xa38c;
        r.phy_registers[0x461] = 0x5a60;
        r.phy_registers[0x4ad] = 0xa57e;
        r.phy_registers[0x427] = 0x4abe;
        uint16_t selection = antenna == 0 ? 0xa46f : 0xa4ef;
        const struct event expected[] = {
            {READ32, MACCTL, 0x80020502}, {READ32, IRQ, 1}, {READ16, PHY_VERSION, PHY_G},
            {WRITE16, RF_SELECT, 1}, {READ16, RF_LOW, 0x017f},
            {WRITE16, RF_SELECT, 1}, {READ16, RF_HIGH, 0x8205},
            {WRITE32, SHM_CONTROL, 0x10017}, {READ16, SHM_FLAGS, 0x4281},
            {WRITE16, SHM_FLAGS, 0x4280},
            {WRITE16, PHY_ADDRESS, 0x401}, {READ16, PHY_DATA, 0xa5ef},
            {WRITE16, PHY_ADDRESS, 0x401}, {WRITE16, PHY_DATA, selection},
            {WRITE16, PHY_ADDRESS, 0x48c}, {READ16, PHY_DATA, 0xa38c},
            {WRITE16, PHY_ADDRESS, 0x48c}, {WRITE16, PHY_DATA, 0x838c},
            {WRITE16, PHY_ADDRESS, 0x461}, {READ16, PHY_DATA, 0x5a60},
            {WRITE16, PHY_ADDRESS, 0x461}, {WRITE16, PHY_DATA, 0x5a70},
            {WRITE16, PHY_ADDRESS, 0x4ad}, {READ16, PHY_DATA, 0xa57e},
            {WRITE16, PHY_ADDRESS, 0x4ad}, {WRITE16, PHY_DATA, 0xa515},
            {WRITE16, PHY_ADDRESS, 0x427}, {READ16, PHY_DATA, 0x4abe},
            {WRITE16, PHY_ADDRESS, 0x427}, {WRITE16, PHY_DATA, 0x4a08},
            {WRITE16, PHY_ADDRESS, 0x49b}, {WRITE16, PHY_DATA, 0x00dc},
        };
        assert(rx_antenna(&r, antenna) && r.event_count == sizeof expected / sizeof *expected);
        for (unsigned i = 0; i < r.event_count; ++i) expect(r.events[i], expected[i]);
        assert(r.host_flags == 0x4280 && r.phy_registers[0x401] == selection);
        assert(r.mac == 0x80020502 && r.irq == 1 && r.synth == RADIO_ORIGINAL);
    }
}

static void antenna_guards_and_failures(void)
{
    struct radio r = fixture();
    assert(!rx_antenna(&r, 2) && !rx_antenna(&r, 3) && r.event_count == 0);
    r.mac |= 1;
    assert(!rx_antenna(&r, 0) && r.event_count == 1);
    r = fixture();
    r.irq = 0;
    assert(!rx_antenna(&r, 0) && r.event_count == 2);
    r = fixture();
    r.phy = 0x3208;
    assert(!rx_antenna(&r, 0) && r.event_count == 3);
    r = fixture();
    r.radio_id = 0x7205017f;
    assert(!rx_antenna(&r, 1) && r.event_count == 7);
    r = fixture();
    r.host_flags = UINT16_MAX;
    assert(!rx_antenna(&r, 1) && r.event_count == 9);
    r = fixture();
    r.phy_registers[0x401] = UINT16_MAX;
    assert(!rx_antenna(&r, 1) && r.event_count == 12);

    r = fixture();
    assert(rx_antenna(&r, 1));
    unsigned operations = r.event_count;
    for (unsigned fail_at = 1; fail_at <= operations; ++fail_at) {
        r = fixture();
        r.fail_at = fail_at;
        assert(!rx_antenna(&r, 1) && r.event_count == fail_at);
        assert(r.mac == 0x80020502 && r.irq == 1 && r.synth == RADIO_ORIGINAL);
    }
}

int main(void)
{
    channels();
    guards();
    failures();
    ofdm_on_board();
    ofdm_variants();
    ofdm_guards_and_failures();
    fixed_rx_antenna();
    antenna_guards_and_failures();
    puts("BCM4318 G-PHY channels, OFDM tables, fixed RX antennas and I/O failures passed");
    return 0;
}
