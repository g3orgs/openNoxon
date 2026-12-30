#include "bcm4318_pio.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { TXCTL = 0x310, TXDATA = 0x314, TXSTAT0 = 0x170, TXSTAT1 = 0x174, MACCTL = 0x120 };
struct model {
    uint32_t mac, ctl, status[8][2], ctl_writes[12];
    unsigned n_status, popped, control_count, data_count, fail_after;
    bool reading_status;
    uint8_t bytes[2048];
    size_t written;
};

static bool read32(void *context, unsigned offset, uint32_t *value)
{
    struct model *m = context;
    switch (offset) {
    case MACCTL: *value = m->mac; return true;
    case TXCTL: *value = m->ctl; return true;
    case TXSTAT0:
        assert(!m->reading_status);
        m->reading_status = m->popped < m->n_status;
        *value = m->reading_status ? m->status[m->popped][0] : 0;
        return true;
    case TXSTAT1:
        assert(m->reading_status);
        m->reading_status = false;
        *value = m->status[m->popped++][1];
        return true;
    default: assert(false); return false;
    }
}

static bool write32(void *context, unsigned offset, uint32_t value)
{
    struct model *m = context;
    assert(m->mac & 1);
    if (offset == TXCTL) {
        assert(m->control_count < sizeof m->ctl_writes / sizeof m->ctl_writes[0]);
        m->ctl = value;
        m->ctl_writes[m->control_count++] = value;
        return true;
    }
    assert(offset == TXDATA && (m->ctl & 0x80) && !(m->ctl & 0x10));
    if (m->fail_after && m->data_count == m->fail_after) return false;
    ++m->data_count;
    for (unsigned lane = 0; lane < 4; ++lane) {
        if (m->ctl & (1u << lane)) {
            assert(m->written < sizeof m->bytes);
            m->bytes[m->written++] = (uint8_t)(value >> (8 * lane));
        } else assert((uint8_t)(value >> (8 * lane)) == 0);
    }
    return true;
}

static void check_packet(const struct model *m, const uint8_t *mpdu, size_t size, unsigned cookie)
{
    uint8_t expected[110] = {0};
    unsigned symbol = 0x0b | ((unsigned)(size + 4) << 5);
    expected[0] = mpdu[1] & 8 ? 1 : 9;
    expected[4] = mpdu[0]; expected[5] = mpdu[1];
    expected[8] = 0x41;
    expected[0x12] = 0x0b;
    expected[0x14] = 1; expected[0x15] = 11;
    memcpy(expected + 0x26, mpdu + 4, 6);
    expected[0x36] = expected[0x68] = (uint8_t)symbol;
    expected[0x37] = expected[0x69] = (uint8_t)(symbol >> 8);
    expected[0x3c] = mpdu[2]; expected[0x3d] = mpdu[3];
    expected[0x4c] = (uint8_t)cookie; expected[0x4d] = (uint8_t)(cookie >> 8);
    assert(m->written == sizeof expected + size);
    assert(!memcmp(m->bytes, expected, sizeof expected));
    assert(!memcmp(m->bytes + sizeof expected, mpdu, size));
    unsigned tail = (unsigned)size & 3;
    assert(m->ctl_writes[0] == 0x8f && m->ctl_writes[1] == 0x83);
    assert(m->ctl_writes[2] == 0x8f);
    assert(m->control_count == (tail ? 5 : 4));
    assert(m->ctl_writes[m->control_count - 1] == (0x90 | (tail ? (1u << tail) - 1 : 0x0f)));
}

static void check_word_alignment(void)
{
    _Alignas(4) uint8_t storage[NX_D11_TX_MAX_MPDU + 3];
    const size_t sizes[] = {28, 29, 30, 31, NX_D11_TX_MAX_MPDU};
    enum { HEADER_BYTES = 110, HEADER_WORDS = (HEADER_BYTES + 3) / 4 };
    for (unsigned offset = 0; offset < 4; ++offset) {
        uint8_t *mpdu = storage + offset;
        for (size_t i = 0; i < NX_D11_TX_MAX_MPDU; ++i)
            mpdu[i] = (uint8_t)(i * 13 + 7);
        mpdu[0] = 8;
        mpdu[1] = 0x41;
        mpdu[4] &= 0xfe;
        mpdu[22] &= 0xf0;
        struct model m;
        const struct nx_d11_io io = {.context = &m, .read32 = read32, .write32 = write32};
        struct nx_d11_pio_tx tx;
        for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; ++i) {
            m = (struct model){.mac = 0x80020502};
            assert(nx_d11_pio_tx_enable(&tx, &io));
            m.mac |= 1;
            size_t size = sizes[i];
            assert(nx_d11_pio_tx_send(&tx, &io, 11, 0x40, mpdu, size) == NX_D11_TX_QUEUED);
            check_packet(&m, mpdu, size, 0x2001);
            assert(m.data_count == HEADER_WORDS + (size + 3) / 4);
        }

        /* Fail inside a full payload word and on the terminal partial word. */
        const unsigned fail_words[] = {3, 7};
        for (unsigned i = 0; i < sizeof fail_words / sizeof fail_words[0]; ++i) {
            unsigned sent = fail_words[i];
            m = (struct model){.mac = 0x80020502, .fail_after = HEADER_WORDS + sent};
            assert(nx_d11_pio_tx_enable(&tx, &io));
            m.mac |= 1;
            assert(nx_d11_pio_tx_send(&tx, &io, 11, 0x40, mpdu, 31) == NX_D11_TX_IO_ERROR);
            assert(!tx.enabled && !tx.pending_cookie && !tx.next_cookie);
            assert(m.data_count == HEADER_WORDS + sent && m.written == HEADER_BYTES + sent * 4);
            assert(!memcmp(m.bytes + HEADER_BYTES, mpdu, sent * 4));
            assert(m.control_count == 3 + i && m.ctl == (i ? 0x87 : 0x8f));
            assert(nx_d11_pio_tx_send(&tx, &io, 11, 0x40, mpdu, 31) == NX_D11_TX_IO_ERROR);
            assert(m.control_count == 3 + i && m.data_count == HEADER_WORDS + sent);
        }
    }
}

/* OpenFWWF 5.2 load_tx_header_into_shm and tx_data. The chip copies
 * bytes 0..79 only. Sequence state at 0x52 survives host submissions. */
static unsigned psm_sequence(const struct model *m, uint8_t shm[84], unsigned *counter)
{
    memcpy(shm, m->bytes, 80);
    assert(!shm[0x4e] && !shm[0x4f]);
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        if (!(shm[0x4f] & 0xf0) && (shm[0] & 8)) {
            unsigned seq = ++*counter & 0xfff;
            shm[0x52] = (uint8_t)seq;
            shm[0x53] = (uint8_t)(seq >> 8);
        }
        shm[0x4f] += 0x10;
    }
    return shm[0x52] | (unsigned)shm[0x53] << 8;
}

static void check_cck(void)
{
    struct model m = {.mac = 0x80020502};
    const struct nx_d11_io io = {.context = &m, .read32 = read32, .write32 = write32};
    struct nx_d11_pio_tx tx;
    assert(nx_d11_pio_tx_enable(&tx, &io) && !tx.cck);
    tx.cck = true;
    m.mac |= 1;

    uint8_t mpdu[NX_D11_TX_MAX_MPDU] = {0xb0, 0, 0x37, 0, 0x02, 1, 2, 3, 4, 5};
    const size_t sizes[] = {30, sizeof mpdu};
    const uint8_t plcp[][6] = {{0x0a, 0x04, 0x10, 0x01, 0, 0}, {0x0a, 0x04, 0x40, 0x35, 0, 0}};
    for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; ++i) {
        if (i) {
            mpdu[0] = 8;
            mpdu[1] = 0x41;
        }
        m.written = m.control_count = 0;
        assert(nx_d11_pio_tx_send(&tx, &io, 1, 0x40, mpdu, sizes[i]) == NX_D11_TX_QUEUED);
        assert(m.written == 110 + sizes[i]);
        assert(m.bytes[0] == 9 && m.bytes[8] == 0x40 && !m.bytes[9]);
        assert(m.bytes[0x12] == 0x0a && !m.bytes[0x14] && m.bytes[0x15] == 1);
        assert(!memcmp(m.bytes + 0x36, plcp[i], sizeof plcp[i]));
        assert(!memcmp(m.bytes + 0x68, plcp[i], sizeof plcp[i]));
        assert(m.bytes[0x3c] == 0x3a && m.bytes[0x3d] == 0x01); /* 314 us */
        assert(!memcmp(m.bytes + 110, mpdu, 2));
        assert(m.bytes[112] == 0x3a && m.bytes[113] == 0x01);
        assert(!memcmp(m.bytes + 114, mpdu + 4, sizes[i] - 4));
        assert(mpdu[2] == 0x37 && !mpdu[3]);
        assert(m.ctl_writes[m.control_count - 1] == (i ? 0x9f : 0x93));
        struct nx_d11_tx_status status;
        unsigned cookie = 0x2001 + i;
        m.status[i][0] = (cookie << 16) | 0x1003;
        m.n_status = i + 1;
        assert(nx_d11_pio_tx_poll(&tx, &io, &status) == NX_D11_TX_COMPLETE);
        assert(status.acked && status.attempts == 1 && status.cookie == cookie);
    }
}

int main(void)
{
    struct model m = {.mac = 0x80020502};
    const struct nx_d11_io io = {.context = &m, .read32 = read32, .write32 = write32};
    struct nx_d11_pio_tx tx;
    struct nx_d11_tx_status status;
    uint8_t mpdu[32] = {8, 0x41, 0x37, 0, 0x02, 1, 2, 3, 4, 5,
                        0x02, 6, 7, 8, 9, 10, 0x02, 11, 12, 13, 14, 15, 0x30, 0x12,
                        1, 0xca, 3, 4, 5, 6, 7, 8};
    m.mac |= 1;
    assert(!nx_d11_pio_tx_enable(&tx, &io));
    m.mac &= ~1u;
    m.ctl = 0x100;
    assert(!nx_d11_pio_tx_enable(&tx, &io));
    m.ctl = 0;
    assert(nx_d11_pio_tx_enable(&tx, &io));
    m.mac |= 1;
    assert(nx_d11_pio_tx_poll(&tx, &io, &status) == NX_D11_TX_IDLE);
    assert(nx_d11_pio_tx_send(&tx, &io, 14, 0x40, mpdu, sizeof mpdu) == NX_D11_TX_INVALID);
    assert(!m.data_count && !m.control_count);

    uint8_t shm[84] = {0};
    unsigned counter = 0xffd;
    const unsigned sizes[] = {28, 29, 29, 30, 31, 32};
    const unsigned sequences[] = {0xffe, 0xfff, 0xfff, 0, 1, 2};
    for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; ++i) {
        size_t size = sizes[i];
        mpdu[1] = i == 2 ? 0x49 : 0x41; /* immediate retry after missing ACK */
        m.written = m.control_count = 0;
        m.n_status = m.popped = 0;
        unsigned cookie = 0x2001 + i;
        assert(nx_d11_pio_tx_send(&tx, &io, 11, 0x40, mpdu, size) == NX_D11_TX_QUEUED);
        check_packet(&m, mpdu, size, cookie);
        assert(nx_d11_pio_tx_send(&tx, &io, 11, 0x40, mpdu, size) == NX_D11_TX_BUSY);
        assert(nx_d11_pio_tx_poll(&tx, &io, &status) == NX_D11_TX_BUSY);
        m.status[0][0] = ((cookie - 1) << 16) | 3;
        m.status[1][0] = (cookie << 16) | 0x41;
        m.status[2][0] = (cookie << 16) | (size == 32 ? 0x3011u : i == 1 ? 0x3001u : 0x3003u);
        unsigned sequence = psm_sequence(&m, shm, &counter);
        assert(sequence == sequences[i]);
        m.status[2][1] = 0x00550000 | sequence;
        m.n_status = 3;
        assert(nx_d11_pio_tx_poll(&tx, &io, &status) == NX_D11_TX_COMPLETE);
        assert(m.popped == 3 && status.cookie == cookie && status.sequence == sequence);
        assert(status.attempts == 3 && status.phy_status == 0x55);
        assert(status.acked == (i != 1 && size != 32) && status.suppression == (size == 32 ? 4 : 0));
        assert(nx_d11_pio_tx_poll(&tx, &io, &status) == NX_D11_TX_IDLE);
    }
    m.ctl = 0x800;
    m.control_count = 0;
    assert(nx_d11_pio_tx_send(&tx, &io, 11, 0x40, mpdu, 32) == NX_D11_TX_BUSY);
    assert(!m.control_count);
    m.ctl = 0;
    m.fail_after = m.data_count + 5;
    assert(nx_d11_pio_tx_send(&tx, &io, 11, 0x40, mpdu, 32) == NX_D11_TX_IO_ERROR);
    assert(!tx.enabled && !(m.ctl & 0x10));
    assert(nx_d11_pio_tx_send(&tx, &io, 11, 0x40, mpdu, 32) == NX_D11_TX_IO_ERROR);
    check_word_alignment();
    check_cck();
    puts("BCM4318 rev9 TX ABI410, OFDM/CCK PLCP, FIFO byte lanes, cookies, final ACK and I/O faults passed");
    return 0;
}
