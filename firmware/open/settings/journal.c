#include "journal.h"

enum { DATA = 12, CRC = DATA + NX_JOURNAL_PAYLOAD };
static const uint8_t format[4] = {'N', 'X', 'J', '1'};
static const uint8_t commit[4] = {0x4f, 0x4b, 0x21, 0x00};

static uint32_t read_le32(const uint8_t *p) {
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void write_le32(uint8_t *p, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) {
        p[i] = (uint8_t)value;
        value >>= 8;
    }
}

static uint32_t crc32(const uint8_t *data, size_t size) {
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1u) ? UINT32_C(0xedb88320) : 0u);
    }
    return ~crc;
}

void nx_journal_prepare(uint8_t slot[NX_JOURNAL_SIZE], uint32_t generation,
                        const uint8_t payload[NX_JOURNAL_PAYLOAD]) {
    for (unsigned i = 0; i < NX_JOURNAL_SIZE; ++i) slot[i] = 0xff;
    for (unsigned i = 0; i < 4; ++i) {
        slot[i] = format[i];
        slot[NX_JOURNAL_COMMIT + i] = commit[i];
    }
    write_le32(slot + 4, generation);
    write_le32(slot + 8, NX_JOURNAL_PAYLOAD);
    for (unsigned i = 0; i < NX_JOURNAL_PAYLOAD; ++i) slot[DATA + i] = payload[i];
    write_le32(slot + CRC, crc32(slot, CRC));
}

static int valid(const uint8_t *slot) {
    for (unsigned i = 0; i < 4; ++i)
        if (slot[i] != format[i] || slot[NX_JOURNAL_COMMIT + i] != commit[i])
            return 0;
    return read_le32(slot + 8) == NX_JOURNAL_PAYLOAD &&
           read_le32(slot + CRC) == crc32(slot, CRC);
}

int nx_journal_select(const uint8_t a[NX_JOURNAL_SIZE], const uint8_t b[NX_JOURNAL_SIZE],
                      uint32_t *generation, uint8_t payload[NX_JOURNAL_PAYLOAD]) {
    int a_valid = valid(a), b_valid = valid(b);
    if (!a_valid && !b_valid) return -1;
    uint32_t delta = read_le32(b + 4) - read_le32(a + 4);
    int newest = b_valid && (!a_valid || (delta && delta < UINT32_C(0x80000000)));
    const uint8_t *slot = newest ? b : a;
    *generation = read_le32(slot + 4);
    for (unsigned i = 0; i < NX_JOURNAL_PAYLOAD; ++i) payload[i] = slot[DATA + i];
    return newest;
}
