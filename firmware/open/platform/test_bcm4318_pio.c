#include "bcm4318_pio.h"
#include "../network/wlan_scan.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

enum {
    MACCTL = 0x120, SHM_CONTROL = 0x160, SHM_DATA = 0x164,
    ENGINE = 0x210, RXCTL = 0x308, RXDATA = 0x30c, TMSHIGH = 0xf9c,
    FRAME_READY = 1, DATA_READY = 2,
};

struct model {
    uint32_t core, mac, engine, shm_control;
    unsigned config_writes, starts, drops, delays, wait_reads, stall_reads;
    bool queued, requested, refuse_drop;
    size_t cursor, fifo_length, fail_at;
    uint8_t fifo[256];
};

static unsigned samples;

static void sample(void)
{
    ++samples;
}

static bool read32(void *context, unsigned offset, uint32_t *value)
{
    struct model *m = context;
    switch (offset) {
    case TMSHIGH: *value = m->core; return true;
    case MACCTL: *value = m->mac; return true;
    case ENGINE: *value = m->engine; return true;
    case RXCTL:
        *value = m->queued ? FRAME_READY : 0;
        if (m->requested) *value = ++m->wait_reads > m->stall_reads ? DATA_READY : 0;
        return true;
    case RXDATA:
        assert(m->requested && m->wait_reads > m->stall_reads);
        assert(m->cursor + 4 <= m->fifo_length);
        if (m->cursor == m->fail_at) return false;
        *value = (uint32_t)m->fifo[m->cursor] | (uint32_t)m->fifo[m->cursor + 1] << 8 |
                 (uint32_t)m->fifo[m->cursor + 2] << 16 | (uint32_t)m->fifo[m->cursor + 3] << 24;
        m->cursor += 4;
        if (m->cursor == m->fifo_length) m->queued = m->requested = false;
        return true;
    default: assert(false); return false;
    }
}

static bool write32(void *context, unsigned offset, uint32_t value)
{
    struct model *m = context;
    if (offset != RXCTL) ++m->config_writes;
    switch (offset) {
    case MACCTL: m->mac = value; return true;
    case ENGINE: m->engine = value; return true;
    case SHM_CONTROL: m->shm_control = value; return true;
    case RXCTL:
        if (value == FRAME_READY) {
            assert(m->queued && !m->requested);
            ++m->starts;
            m->requested = true;
        } else {
            assert(value == DATA_READY && m->requested);
            if (m->refuse_drop) return false;
            ++m->drops;
            m->queued = m->requested = false;
        }
        return true;
    default: assert(false); return false;
    }
}

static bool write16(void *context, unsigned offset, uint16_t value)
{
    struct model *m = context;
    assert(offset == SHM_DATA && m->shm_control == 0x1000d && value == 0);
    ++m->config_writes;
    return true;
}

static void delay_us(void *context, unsigned delay)
{
    struct model *m = context;
    assert(delay == 10);
    m->delays += delay;
}

static struct nx_d11_io model_io(struct model *m)
{
    return (struct nx_d11_io){
        .context = m, .read32 = read32, .write32 = write32,
        .write16 = write16, .delay_us = delay_us,
    };
}

static void queue_beacon(struct model *m, unsigned variant)
{
    static const uint8_t fixed[] = {
        0x80, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0x02, 0x11, 0x22, 0x33, 0x44, 0x55, 0x02, 0x11, 0x22, 0x33, 0x44, 0x55,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 100, 0, 1, 0,
    };
    /* FCS values computed independently from the MAC bytes with zlib. */
    static const uint32_t fcs[] = {0x58dbbbd7, 0x09c0c825, 0x0c6727ad, 0x000cc77c};
    assert(variant < 4);
    unsigned ssid_length = 4 + variant;
    memset(m->fifo, 0, sizeof m->fifo);
    m->fifo[0] = 51 + ssid_length;
    m->fifo[4] = (variant & 1) | (variant & 2 ? 0x20 : 0);
    m->fifo[6] = 0x87;
    m->fifo[12] = variant & 2 ? 4 : 0; /* Host alignment flag, no physical pad. */
    m->fifo[18] = 0x2a; /* G-PHY, 2437 MHz, channel 6. */
    m->fifo[19] = 0x01;
    m->fifo[20] = variant & 1 ? 0x0b : 0x0a;
    size_t cursor = 26;
    memcpy(m->fifo + cursor, fixed, sizeof fixed);
    cursor += sizeof fixed;
    m->fifo[cursor++] = 0;
    m->fifo[cursor++] = ssid_length;
    memcpy(m->fifo + cursor, "LabHome", ssid_length);
    cursor += ssid_length;
    m->fifo[cursor++] = 3;
    m->fifo[cursor++] = 1;
    m->fifo[cursor++] = 6;
    for (unsigned i = 0; i < 4; ++i) m->fifo[cursor++] = (uint8_t)(fcs[variant] >> (8 * i));
    assert(cursor == 20u + m->fifo[0]);
    m->fifo_length = (cursor + 3) & ~(size_t)3;
    memset(m->fifo + cursor, 0xef, m->fifo_length - cursor);
    m->cursor = m->wait_reads = m->stall_reads = 0;
    m->fail_at = SIZE_MAX;
    m->queued = true;
    m->requested = false;
}

static void setup(struct model *m, struct nx_d11_pio_rx *rx, const struct nx_d11_io *io)
{
    assert(!nx_d11_pio_enable(rx, io, 10) && !m->config_writes);
    assert(!nx_d11_pio_enable(rx, io, 9) && !m->config_writes); /* Unknown TMSHIGH. */
    m->core = 0x10010000;
    assert(!nx_d11_pio_enable(rx, io, 9) && !m->config_writes); /* DMA64. */
    m->core = 0x10000;
    m->mac = 0x10501;
    assert(!nx_d11_pio_enable(rx, io, 9) && !m->config_writes); /* Live MAC. */
    m->mac = 0x10500;
    m->engine = 0x81;
    assert(!nx_d11_pio_enable(rx, io, 9) && !m->config_writes); /* Live DMA. */
    m->engine = 0x80;
    assert(nx_d11_pio_enable(rx, io, 9));
    assert(m->config_writes == 4 && m->mac == 0x500 && m->engine == 0x180);
}

int main(void)
{
    struct model m = {0};
    struct nx_d11_io io = model_io(&m);
    struct nx_d11_pio_rx rx = {0};
    struct nx_d11_pio_frame frame;
    uint8_t wire[256];
    setup(&m, &rx, &io);
    assert(nx_d11_pio_receive(&rx, &io, wire, sizeof wire, &frame) == NX_D11_PIO_IDLE);

    for (unsigned variant = 0; variant < 4; ++variant) {
        queue_beacon(&m, variant);
        m.stall_reads = 2;
        memset(wire, 0xa5, sizeof wire);
        assert(nx_d11_pio_receive(&rx, &io, wire, sizeof wire, &frame) == NX_D11_PIO_FRAME);
        assert(frame.mpdu == wire + 6 && frame.length == 45 + variant);
        assert(frame.channel == 6 && frame.jssi == 0x87);
        assert(frame.ofdm == ((variant & 1) != 0));
        assert(frame.rate == (frame.ofdm ? 0x0b : 0x0a));
        assert(!memcmp(frame.mpdu, m.fifo + 26, frame.length));
        assert(wire[m.fifo[0]] == 0xa5 && m.cursor == m.fifo_length);
        struct nx_wlan_scan scan;
        nx_wlan_scan_reset(&scan);
        assert(nx_wlan_scan_feed(&scan, frame.mpdu, frame.length, frame.channel, 0));
        assert(scan.count == 1 && scan.bss[0].channel == 6);
        assert(scan.networks[0].ssid[4 + variant] == '\0');
        assert(!memcmp(scan.networks[0].ssid, "LabHome", 4 + variant));
    }
    assert(m.starts == 4 && !m.drops && m.delays == 80);
    assert(rx.stats.ofdm_headers == 2 && rx.stats.ofdm_frames == 2);
    assert(rx.stats.aux_headers == 2 && rx.stats.aux_frames == 2);

    queue_beacon(&m, 0);
    m.stall_reads = 10;
    assert(nx_d11_pio_receive(&rx, &io, wire, sizeof wire, &frame) == NX_D11_PIO_TIMEOUT);
    assert(!frame.mpdu && !m.cursor && m.starts == 5 && m.delays == 180);
    assert(nx_d11_pio_receive(&rx, &io, wire, sizeof wire, &frame) == NX_D11_PIO_FRAME);
    assert(m.starts == 5);

    /* An invalid header must abort the record without consuming its body. */
    static const struct { unsigned offset; uint8_t value; } invalid_headers[] = {
        {0, 0}, {1, 0x07}, {5, 0x01}, {12, 0x01}, {12, 0x10}, {19, 0x09},
    };
    for (unsigned i = 0; i < sizeof invalid_headers / sizeof *invalid_headers; ++i) {
        queue_beacon(&m, 0);
        m.fifo[invalid_headers[i].offset] = invalid_headers[i].value;
        assert(nx_d11_pio_receive(&rx, &io, wire, sizeof wire, &frame) == NX_D11_PIO_DROPPED);
        assert(!frame.mpdu && m.cursor == 20 && !m.queued);
    }
    queue_beacon(&m, 0);
    assert(nx_d11_pio_receive(&rx, &io, wire, 54, &frame) == NX_D11_PIO_DROPPED);
    assert(m.cursor == 20 && m.drops == 7);
    assert(rx.stats.phy_error == 1 && rx.stats.phy_status_error == 1 && !rx.stats.plcp_rate_error);

    queue_beacon(&m, 1);
    rx.capture_bad_fcs = true;
    m.fifo[12] = 1;
    assert(nx_d11_pio_receive(&rx, &io, wire, sizeof wire, &frame) == NX_D11_PIO_DROPPED);
    assert(frame.bad_fcs && frame.ofdm && frame.mpdu == wire + 6 && frame.length == 24);
    assert(frame.channel == 6 && !memcmp(frame.mpdu, m.fifo + 26, 24));
    assert(m.cursor == m.fifo_length && m.drops == 7 && !m.queued);
    rx.capture_bad_fcs = false;

    /* Fully consumed corrupt PLCP / FCS must not discard the following record. */
    for (unsigned i = 0; i < 2; ++i) {
        queue_beacon(&m, 0);
        m.fifo[i ? 33 : 20] ^= 0x01;
        assert(nx_d11_pio_receive(&rx, &io, wire, sizeof wire, &frame) == NX_D11_PIO_DROPPED);
        assert(!frame.mpdu && m.cursor == m.fifo_length && m.drops == 7);
    }
    assert(rx.stats.phy_error == 2 && rx.stats.phy_status_error == 1 && rx.stats.plcp_rate_error == 1);
    assert(rx.stats.fcs_mismatch == 1 && rx.stats.fcs_flag == 2);

    /* A software CRC failure has the same restricted address diagnostics
     * as the hardware FCS flag. It never counts as a valid data frame. */
    rx.capture_bad_fcs = true;
    queue_beacon(&m, 1);
    m.fifo[26] = 0x88;
    m.fifo[27] = 0x42;
    assert(nx_d11_pio_receive(&rx, &io, wire, sizeof wire, &frame) == NX_D11_PIO_DROPPED);
    assert(frame.bad_fcs && frame.ofdm && frame.mpdu == wire + 6 && frame.length == 24);
    assert(frame.channel == 6 && !memcmp(frame.mpdu, m.fifo + 26, 24));
    assert(m.cursor == m.fifo_length && m.drops == 7 && !m.queued);
    assert(rx.stats.fcs_mismatch == 2 && rx.stats.fcs_flag == 2);
    assert(rx.stats.frames == 5 && rx.stats.ofdm_frames == 2);
    assert(rx.stats.plcp_crc_ok == 1 && rx.stats.plcp_last_signal == 11);

    /* The radio reported 0x43/0x4e for an OFDM frame with a valid FCS.
     * Check both modulations with bit 1 set, then damage the MAC and PLCP
     * separately to verify that both checks still apply to this header. */
    for (unsigned i = 0; i < 2; ++i) {
        queue_beacon(&m, i);
        m.fifo[4] |= 2;
        if (i) {
            m.fifo[4] = 0x43;
            m.fifo[20] = 0x4e;
        }
        assert(nx_d11_pio_receive(&rx, &io, wire, sizeof wire, &frame) == NX_D11_PIO_FRAME);
        assert(frame.ofdm == (i != 0) && frame.rate == (i ? 14 : 10));
    }
    assert(rx.stats.frames == 7 && rx.stats.ofdm_frames == 3 && rx.stats.phy_bit1_frames == 2);

    queue_beacon(&m, 1);
    m.fifo[4] = 0x43;
    m.fifo[20] = 0x4e;
    m.fifo[33] ^= 1;
    assert(nx_d11_pio_receive(&rx, &io, wire, sizeof wire, &frame) == NX_D11_PIO_DROPPED);
    assert(frame.bad_fcs && frame.length == 24);
    assert(rx.stats.fcs_mismatch == 3 && rx.stats.phy_bit1_frames == 2);

    /* No diagnostics for truncated address fields or unrecognized PLCP. */
    queue_beacon(&m, 0);
    m.fifo[0] = 6 + 23 + 4;
    m.fifo_length = 56;
    assert(nx_d11_pio_receive(&rx, &io, wire, sizeof wire, &frame) == NX_D11_PIO_DROPPED);
    assert(!frame.mpdu && !frame.bad_fcs && rx.stats.fcs_mismatch == 4);
    queue_beacon(&m, 1);
    m.fifo[4] = 0x43;
    m.fifo[20] = 0;
    assert(nx_d11_pio_receive(&rx, &io, wire, sizeof wire, &frame) == NX_D11_PIO_DROPPED);
    assert(!frame.mpdu && !frame.bad_fcs && rx.stats.fcs_mismatch == 4);
    assert(rx.stats.phy_error == 3 && rx.stats.phy_status_error == 1 && rx.stats.plcp_rate_error == 2);
    assert(rx.stats.plcp_crc_ok == 2 && rx.stats.plcp_bit1 == 1 && rx.stats.phy_bit1_frames == 2);

    /* A 180-byte all-zero MPDU with an independently computed FCS.
     * Exercise the PIO slice, CRC service and padded final FIFO word. */
    queue_beacon(&m, 0);
    m.fifo[0] = 190;
    m.fifo_length = 212;
    memset(m.fifo + 26, 0, 180);
    memcpy(m.fifo + 206, "\xfe\x5b\x49\x35", 4);
    rx.service = sample;
    assert(nx_d11_pio_receive(&rx, &io, wire, sizeof wire, &frame) == NX_D11_PIO_FRAME);
    assert(samples == 3 && m.cursor == m.fifo_length && frame.length == 180);
    assert(nx_d11_pio_receive(&rx, &io, wire, sizeof wire, &frame) == NX_D11_PIO_IDLE);
    assert(samples == 3);

    queue_beacon(&m, 0);
    m.fail_at = 24;
    assert(nx_d11_pio_receive(&rx, &io, wire, sizeof wire, &frame) == NX_D11_PIO_IO_ERROR);
    assert(!frame.mpdu && m.cursor == 24);
    assert(nx_d11_pio_receive(&rx, &io, wire, sizeof wire, &frame) == NX_D11_PIO_IO_ERROR);
    assert(m.cursor == 24); /* The caller must reset the core before retrying. */

    m = (struct model){.core = 0x10000, .mac = 0x500};
    assert(nx_d11_pio_enable(&rx, &io, 9));
    queue_beacon(&m, 0);
    m.fifo[12] = 1;
    m.refuse_drop = true;
    assert(nx_d11_pio_receive(&rx, &io, wire, sizeof wire, &frame) == NX_D11_PIO_IO_ERROR);
    assert(!rx.enabled && m.cursor == 20 && m.requested);

    puts("BCM4318 Rev9 PIO setup, bounded RX, FIFO tails, CRC and WLAN scan handoff passed");
    return 0;
}
