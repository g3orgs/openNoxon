#include "bcm4318_pio.h"

/* Rev9 queue 0 and b43 firmware ABI 410. References are Linux v6.12 b43
 * pio.c, dma.c and xmit.h, plus the OpenFWWF 5.2 RX header in shm.inc. */
enum {
    MACCTL = 0x120, MAC_ENABLED = 1u << 0, PSM_RUN = 1u << 1,
    MAC_SHM = 1u << 8, MAC_BE = 1u << 16, MAC_INFRA = 1u << 17, MAC_AP = 1u << 18,
    MAC_DISCARD_TX_STATUS = 1u << 29,
    SHM_CONTROL = 0x160, SHM_DATA = 0x164, SHM_SHARED = 1, SHM_RXPADOFF = 0x34,
    DMA32_RXCTL = 0x210, DMA_RX_ENABLED = 1u << 0, DMA_DIRECT_FIFO = 1u << 8,
    SSB_TMSHIGH = 0xf9c, TMSHIGH_PHY_2GHZ = 1u << 16, TMSHIGH_DMA64 = 1u << 28,
    RXCTL = 0x308, RXDATA = 0x30c, FRAME_READY = 1u << 0, DATA_READY = 1u << 1,
    RX_HEADER = 20, PLCP_BYTES = 6, FCS_BYTES = 4, MIN_MAC_HEADER = 10,
    RX_SLICE = 64, /* Whole 32-bit FIFO words, including during IR sampling. */
    PHY_STATUS = 4, PHY_JSSI = 6, MAC_STATUS = 12, RX_CHANNEL = 18,
    PHY_ENCODING = 0x0003, PHY_OFDM = 0x0001, PHY_ANTENNA_AUX = 0x0020, PHY_PLCP_ERROR = 0x0300,
    MAC_FCS_ERROR = 0x0001, MAC_DECRYPT_ATTEMPT = 0x0008, MAC_DECRYPT_ERROR = 0x0010,
    CHAN_PHY_TYPE = 0x0007, CHAN_PHY_G = 0x0002, CHAN_ID = 0x07f8,
    CHAN_5GHZ = 0x0800, CHAN_40MHZ = 0x1000,
};

bool nx_d11_pio_enable(struct nx_d11_pio_rx *rx, const struct nx_d11_io *io,
                       unsigned core_revision)
{
    if (!rx) return false;
    *rx = (struct nx_d11_pio_rx){0};
    if (core_revision != 9 || !io || !io->read32 || !io->write32 || !io->write16 ||
        !io->delay_us) return false;

    uint32_t core_status, mac, engine;
    if (!io->read32(io->context, SSB_TMSHIGH, &core_status) ||
        (core_status & (TMSHIGH_PHY_2GHZ | TMSHIGH_DMA64)) != TMSHIGH_PHY_2GHZ ||
        !io->read32(io->context, MACCTL, &mac) ||
        (mac & (MAC_ENABLED | MAC_SHM)) != MAC_SHM ||
        !io->read32(io->context, DMA32_RXCTL, &engine) ||
        (engine & DMA_RX_ENABLED)) return false;

    if (!io->write32(io->context, MACCTL, mac & ~(uint32_t)MAC_BE) ||
        !io->write32(io->context, SHM_CONTROL, (SHM_SHARED << 16) | (SHM_RXPADOFF >> 2)) ||
        !io->write16(io->context, SHM_DATA, 0) ||
        !io->write32(io->context, DMA32_RXCTL, engine | DMA_DIRECT_FIFO) ||
        !io->read32(io->context, DMA32_RXCTL, &engine) ||
        (engine & (DMA_RX_ENABLED | DMA_DIRECT_FIFO)) != DMA_DIRECT_FIFO) return false;

    rx->enabled = true;
    return true;
}

static uint32_t little_endian(const uint8_t *bytes, unsigned count)
{
    uint32_t value = 0;
    for (unsigned i = 0; i < count; ++i) value |= (uint32_t)bytes[i] << (8 * i);
    return value;
}

static bool read_fifo(const struct nx_d11_io *io, uint8_t *bytes, size_t length)
{
    for (size_t offset = 0; offset < length; offset += 4) {
        uint32_t word;
        if (!io->read32(io->context, RXDATA, &word)) return false;
        for (unsigned i = 0; i < 4 && offset + i < length; ++i) {
            bytes[offset + i] = (uint8_t)word;
            word >>= 8;
        }
    }
    return true;
}

static bool read_payload(const struct nx_d11_io *io, uint8_t *bytes, size_t length,
                         void (*service)(void))
{
    /* Only the last FIFO word may contain padding. Never yield between
     * the two PC Card halfword cycles of a D11 read. */
    while (service && length > RX_SLICE) {
        if (!read_fifo(io, bytes, RX_SLICE)) return false;
        bytes += RX_SLICE;
        length -= RX_SLICE;
        service();
    }
    return read_fifo(io, bytes, length);
}

static bool valid_rate(unsigned encoding, uint8_t signal)
{
    switch (encoding) {
    case 0:
        return signal == 0x0a || signal == 0x14 || signal == 0x37 || signal == 0x6e;
    case PHY_OFDM:
        return (signal & 0x08) != 0; /* Legacy OFDM rate codes 8 through 15. */
    default:
        return false;
    }
}

static unsigned channel_number(unsigned status)
{
    /* OpenFWWF 410 reports frequency minus 2400 MHz in the G-PHY header. */
    unsigned offset = (status & CHAN_ID) >> 3;
    if (offset == 84) return 14;
    if (offset < 12 || offset > 72 || (offset - 12) % 5) return 0;
    return 1 + (offset - 12) / 5;
}

/* Never offer a failed frame to the data path. The board may count an AP
 * address match using just the fixed, three-address portion of the header. */
static void bad_fcs_header(struct nx_d11_pio_frame *frame, const uint8_t *wire,
                           size_t length, unsigned channel, bool ofdm)
{
    if (length < PLCP_BYTES + 24 + FCS_BYTES) return;
    *frame = (struct nx_d11_pio_frame){
        .mpdu = wire + PLCP_BYTES, .length = 24,
        .channel = (uint8_t)channel_number(channel), .ofdm = ofdm, .bad_fcs = true,
    };
}

static uint32_t frame_crc(const uint8_t *bytes, size_t length, void (*service)(void))
{
    /* Reflected IEEE CRC-32, one nibble at a time. */
    static const uint32_t table[16] = {
        0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac,
        0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
        0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c,
    };
    uint32_t crc = UINT32_MAX;
    while (length) {
        size_t count = service && length > RX_SLICE ? RX_SLICE : length;
        if (service) service();
        for (size_t i = 0; i < count; ++i) {
            crc ^= bytes[i];
            crc = (crc >> 4) ^ table[crc & 0x0f];
            crc = (crc >> 4) ^ table[crc & 0x0f];
        }
        bytes += count;
        length -= count;
    }
    return ~crc;
}

enum nx_d11_pio_result nx_d11_pio_receive(struct nx_d11_pio_rx *rx,
                                       const struct nx_d11_io *io,
                                       uint8_t *wire, size_t capacity,
                                       struct nx_d11_pio_frame *frame)
{
    if (!frame) return NX_D11_PIO_IO_ERROR;
    *frame = (struct nx_d11_pio_frame){0};
    if (!rx || !rx->enabled || !io || !io->read32 || !io->write32 ||
        !io->delay_us || !wire) return NX_D11_PIO_IO_ERROR;

    uint32_t control;
    if (!rx->awaiting_data) {
        if (!io->read32(io->context, RXCTL, &control) || control == UINT32_MAX) goto io_error;
        rx->stats.ctl_last = control;
        if (!(control & FRAME_READY)) return NX_D11_PIO_IDLE;
        ++rx->stats.frame_ready;
        if (!io->write32(io->context, RXCTL, FRAME_READY)) goto io_error;
        rx->awaiting_data = true;
    }

    for (unsigned attempt = 0; attempt < 10; ++attempt) {
        if (!io->read32(io->context, RXCTL, &control) || control == UINT32_MAX) goto io_error;
        rx->stats.ctl_last = control;
        if (control & DATA_READY) break;
        io->delay_us(io->context, 10);
    }
    if (!(control & DATA_READY)) {
        ++rx->stats.timeouts;
        return NX_D11_PIO_TIMEOUT;
    }
    ++rx->stats.data_ready;

    uint8_t header[RX_HEADER];
    if (!read_fifo(io, header, sizeof header)) goto io_error;
    size_t length = little_endian(header, 2);
    unsigned phy = little_endian(header + PHY_STATUS, 2);
    unsigned mac = little_endian(header + MAC_STATUS, 2);
    unsigned channel = little_endian(header + RX_CHANNEL, 2);
    bool ofdm = (phy & PHY_ENCODING) == PHY_OFDM;
    bool aux = (phy & PHY_ANTENNA_AUX) != 0;
    bool bad_length = length < PLCP_BYTES + MIN_MAC_HEADER + FCS_BYTES ||
                      length > NX_D11_PIO_MAX_WIRE || length > capacity;
    bool bad_phy = (phy & PHY_PLCP_ERROR) != 0;
    bool bad_fcs = (mac & MAC_FCS_ERROR) != 0;
    bool bad_channel = (channel & (CHAN_PHY_TYPE | CHAN_5GHZ | CHAN_40MHZ)) != CHAN_PHY_G;
    rx->stats.ofdm_headers += ofdm;
    rx->stats.aux_headers += aux;
    rx->stats.decrypt_attempted += (mac & MAC_DECRYPT_ATTEMPT) != 0;
    if (bad_length || bad_fcs || (mac & MAC_DECRYPT_ERROR) || bad_phy || bad_channel) {
        rx->stats.length_error += bad_length;
        rx->stats.fcs_flag += bad_fcs;
        rx->stats.decrypt_error += (mac & MAC_DECRYPT_ERROR) != 0;
        rx->stats.phy_error += bad_phy;
        rx->stats.phy_status_error += bad_phy;
        rx->stats.channel_error += bad_channel;
        if (rx->capture_bad_fcs && bad_fcs && !bad_length && !bad_channel) {
            if (!read_payload(io, wire, length, rx->service)) goto io_error;
            bad_fcs_header(frame, wire, length, channel, ofdm);
        } else {
            /* Discard an unread or partial payload via the queue's W1C bit. */
            if (!io->write32(io->context, RXCTL, DATA_READY)) goto io_error;
        }
        rx->awaiting_data = false;
        return NX_D11_PIO_DROPPED;
    }

    /* With SHM_RXPADOFF=0 the FIFO bytes start at PLCP even when MAC status
     * requests host buffer alignment. A final short read consumes one word. */
    if (!read_payload(io, wire, length, rx->service)) goto io_error;
    rx->awaiting_data = false;
    const uint8_t *mpdu = wire + PLCP_BYTES;
    size_t mpdu_length = length - PLCP_BYTES - FCS_BYTES;
    if (!valid_rate(phy & PHY_ENCODING, wire[0])) {
        ++rx->stats.phy_error;
        ++rx->stats.plcp_rate_error;
        /* Verify how often a rate rejection has a valid MAC checksum.
         * Never forward a frame rejected by the PHY or PLCP checks. */
        rx->stats.plcp_crc_ok += frame_crc(mpdu, mpdu_length, rx->service) ==
                                 little_endian(mpdu + mpdu_length, FCS_BYTES);
        rx->stats.plcp_bit1 += (phy & 2) != 0;
        rx->stats.plcp_last_phy = phy;
        rx->stats.plcp_last_signal = wire[0];
        rx->stats.plcp_last_length = (uint32_t)length;
        return NX_D11_PIO_DROPPED;
    }
    if (frame_crc(mpdu, mpdu_length, rx->service) != little_endian(mpdu + mpdu_length, FCS_BYTES)) {
        ++rx->stats.fcs_mismatch;
        if (rx->capture_bad_fcs) bad_fcs_header(frame, wire, length, channel, ofdm);
        return NX_D11_PIO_DROPPED;
    }

    ++rx->stats.frames;
    rx->stats.ofdm_frames += ofdm;
    rx->stats.aux_frames += aux;
    *frame = (struct nx_d11_pio_frame){
        .mpdu = mpdu, .length = mpdu_length,
        .channel = (uint8_t)channel_number(channel), .jssi = header[PHY_JSSI],
        .rate = ofdm ? (wire[0] & 15u) : wire[0],
        .ofdm = ofdm,
    };
    return NX_D11_PIO_FRAME;

io_error:
    ++rx->stats.io_errors;
    rx->enabled = rx->awaiting_data = false;
    return NX_D11_PIO_IO_ERROR;
}

/* Rev9 uses 32-bit queue lanes in the pre-rev11 MMIO aperture. Queue 1
 * is the normal infrastructure/best-effort queue. The PC Card adapter
 * performs each FIFO write low halfword first, then high halfword. */
enum {
    TXSTAT0 = 0x170, TXSTAT1 = 0x174, TXSTAT_VALID = 1, TXSTAT_ACKED = 2,
    TXSTAT_INTERMEDIATE = 0x40, TXSTAT_AMPDU = 0x20,
    TXCTL = 0x310, TXDATA = 0x314, TX_EOF = 0x10, TX_FRAME_READY = 0x80,
    TX_BLOCKED = 0x0f00, TX_LANES = 0x0f, TX_COOKIE_QUEUE = 0x2000, TX_COOKIE_MASK = 0x0fff,
    TX_HEADER = 110, TX_HEADER_FC = 4, TX_HEADER_PHY = 8, TX_HEADER_RATE = 0x12,
    TX_HEADER_TYPE_CHANNEL = 0x14, TX_HEADER_RA = 0x26, TX_HEADER_PLCP_FB = 0x36,
    TX_HEADER_DURATION_FB = 0x3c, TX_HEADER_COOKIE = 0x4c,
    TX_HEADER_PLCP = 0x68, TX_ACK = 1, TX_START_MSDU = 8, FC_RETRY = 8,
    TX_CCK_1 = 0x0a, TX_CCK_SERVICE = 0x04, TX_ENCODING_CCK = 0,
    TX_OFDM_6 = 0x0b, TX_ENCODING_OFDM = 1,
    CCK_ACK_DURATION_US = 10 + 192 + (10 + FCS_BYTES) * 8,
};

static bool read_status(const struct nx_d11_io *io, uint32_t *low, uint32_t *high)
{
    return io->read32(io->context, TXSTAT0, low) && *low != UINT32_MAX &&
           (!(*low & TXSTAT_VALID) || io->read32(io->context, TXSTAT1, high));
}

bool nx_d11_pio_tx_enable(struct nx_d11_pio_tx *tx, const struct nx_d11_io *io)
{
    if (!tx) return false;
    *tx = (struct nx_d11_pio_tx){0};
    if (!io || !io->read32 || !io->write32) return false;

    uint32_t mac, ctl;
    const uint32_t required = PSM_RUN | MAC_SHM | MAC_INFRA;
    const uint32_t mode = required | MAC_ENABLED | MAC_BE | MAC_AP | MAC_DISCARD_TX_STATUS;
    if (!io->read32(io->context, MACCTL, &mac) || (mac & mode) != required ||
        !io->read32(io->context, TXCTL, &ctl) || ctl == UINT32_MAX || (ctl & TX_BLOCKED))
        return false;

    for (unsigned i = 0; i < 16; ++i) {
        uint32_t low, high;
        if (!read_status(io, &low, &high)) return false;
        if (!(low & TXSTAT_VALID)) {
            tx->enabled = true;
            return true;
        }
    }
    return false;
}

static void put_little(uint8_t *p, uint32_t word, unsigned length)
{
    for (unsigned i = 0; i < length; ++i) {
        p[i] = (uint8_t)word;
        word >>= 8;
    }
}

static void fill_tx_header(uint8_t header[TX_HEADER], unsigned channel, uint16_t antenna,
                           uint16_t cookie, const uint8_t *mpdu, size_t length,
                           bool cck, uint16_t duration)
{
    /* OpenFWWF 5.2 loads only 0x50 bytes into SHM. 0x4e is status and
     * 0x52 is PSM scratch, not a host sequence field. In tx_data, bit 3
     * advances the PSM counter once, except on hardware retries. A host
     * retry immediately follows the same MPDU on this single-slot queue. */
    unsigned control = TX_ACK;
    if (!(mpdu[1] & FC_RETRY)) control |= TX_START_MSDU;
    uint32_t octets = (uint32_t)(length + FCS_BYTES);
    uint8_t rate = cck ? TX_CCK_1 : TX_OFDM_6;
    uint8_t encoding = cck ? TX_ENCODING_CCK : TX_ENCODING_OFDM;
    /* b43_generate_plcp_hdr uses 500 kb/s rate units. At 1 Mb/s the CCK
     * payload time is exactly eight microseconds per octet including FCS. */
    uint32_t plcp = cck ? rate | (TX_CCK_SERVICE << 8) | ((octets * 8) << 16)
                        : rate | (octets << 5);
    put_little(header, control, 4);
    put_little(header + TX_HEADER_FC, little_endian(mpdu, 2), 2);
    put_little(header + TX_HEADER_PHY, antenna | encoding, 2);
    header[TX_HEADER_RATE] = rate;
    header[TX_HEADER_TYPE_CHANNEL] = encoding;
    header[TX_HEADER_TYPE_CHANNEL + 1] = (uint8_t)channel;
    for (unsigned i = 0; i < 6; ++i) header[TX_HEADER_RA + i] = mpdu[4 + i];
    put_little(header + TX_HEADER_PLCP_FB, plcp, 4);
    put_little(header + TX_HEADER_DURATION_FB, duration, 2);
    put_little(header + TX_HEADER_COOKIE, cookie, 2);
    put_little(header + TX_HEADER_PLCP, plcp, 4);
}

static bool write_tx(const struct nx_d11_io *io, uint32_t *ctl, const uint8_t *bytes, size_t length,
                     uint32_t first_word)
{
    *ctl |= TX_LANES;
    if (!io->write32(io->context, TXCTL, *ctl) ||
        !io->write32(io->context, TXDATA, first_word)) return false;
    size_t i = 4;
    for (; i + 4 <= length; i += 4)
        if (!io->write32(io->context, TXDATA, little_endian(bytes + i, 4))) return false;
    unsigned tail = (unsigned)(length - i);
    if (!tail) return true;
    *ctl = (*ctl & ~(uint32_t)TX_LANES) | ((1u << tail) - 1);
    return io->write32(io->context, TXCTL, *ctl) &&
           io->write32(io->context, TXDATA, little_endian(bytes + i, tail));
}

enum nx_d11_tx_result nx_d11_pio_tx_send(struct nx_d11_pio_tx *tx, const struct nx_d11_io *io,
                                       unsigned channel, uint16_t antenna, const uint8_t *mpdu, size_t length)
{
    if (!tx || !tx->enabled || !io || !io->read32 || !io->write32) return NX_D11_TX_IO_ERROR;
    if (!mpdu || length < 24 || length > NX_D11_TX_MAX_MPDU || channel < 1 || channel > 13 ||
        (antenna != 0 && antenna != 0x40 && antenna != 0xc0) || (mpdu[4] & 1) || (mpdu[22] & 0x0f))
        return NX_D11_TX_INVALID;
    if (tx->pending_cookie) return NX_D11_TX_BUSY;

    uint32_t ctl;
    if (!io->read32(io->context, TXCTL, &ctl) || ctl == UINT32_MAX) goto io_error;
    if (ctl & TX_BLOCKED) return NX_D11_TX_BUSY;
    ctl = (ctl & ~(uint32_t)(TX_EOF | TX_LANES)) | TX_FRAME_READY;
    uint16_t cookie = (uint16_t)(TX_COOKIE_QUEUE | ((tx->next_cookie + 1u) & TX_COOKIE_MASK));
    /* Reserve SIFS and the long-preamble 1 Mb/s ACK in the outgoing frame.
     * OpenFWWF substitutes the matching fallback duration on fallback TX. */
    uint16_t duration = tx->cck ? CCK_ACK_DURATION_US : (uint16_t)little_endian(mpdu + 2, 2);
    uint32_t mpdu_prefix = little_endian(mpdu, 2) | ((uint32_t)duration << 16);
    _Alignas(4) uint8_t header[TX_HEADER] = {0};
    fill_tx_header(header, channel, antenna, cookie, mpdu, length, tx->cck, duration);
    if (!write_tx(io, &ctl, header, sizeof header, little_endian(header, 4)) ||
        !write_tx(io, &ctl, mpdu, length, mpdu_prefix) ||
        !io->write32(io->context, TXCTL, ctl | TX_EOF)) goto io_error;
    tx->next_cookie = tx->pending_cookie = cookie;
    return NX_D11_TX_QUEUED;

io_error:
    tx->enabled = false;
    return NX_D11_TX_IO_ERROR;
}

enum nx_d11_tx_result nx_d11_pio_tx_poll(struct nx_d11_pio_tx *tx, const struct nx_d11_io *io,
                                       struct nx_d11_tx_status *status)
{
    if (!tx || !tx->enabled || !io || !io->read32 || !status) return NX_D11_TX_IO_ERROR;
    *status = (struct nx_d11_tx_status){0};
    if (!tx->pending_cookie) return NX_D11_TX_IDLE;
    for (unsigned i = 0; i < 8; ++i) {
        uint32_t low, high = 0;
        if (!read_status(io, &low, &high)) {
            tx->enabled = false;
            return NX_D11_TX_IO_ERROR;
        }
        if (!(low & TXSTAT_VALID)) break;
        if ((low >> 16) != tx->pending_cookie || (low & (TXSTAT_INTERMEDIATE | TXSTAT_AMPDU))) continue;
        *status = (struct nx_d11_tx_status){
            .cookie = tx->pending_cookie, .sequence = (uint16_t)high,
            .attempts = (uint8_t)((low >> 12) & 15u), .suppression = (uint8_t)((low >> 2) & 7u),
            .phy_status = (uint8_t)(high >> 16), .acked = (low & TXSTAT_ACKED) != 0,
        };
        tx->pending_cookie = 0;
        return NX_D11_TX_COMPLETE;
    }
    return NX_D11_TX_BUSY;
}
