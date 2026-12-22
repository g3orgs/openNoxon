#include "store.h"

#include <string.h>

enum {
    HEADER_SIZE = 32,
    CRC_OFFSET = 12,
    COMMIT_OFFSET = 28,
    SLOT_PAYLOAD = 2048,
    SLOT_SIZE = HEADER_SIZE + SLOT_PAYLOAD,
    SLOTS_PER_BANK = NX_STORE_SECTOR_SIZE / SLOT_SIZE,
    CHUNK_SIZE = 64,
};

static const uint8_t format[] = {'N', 'X', 'S', '1'};
static const uint8_t commit[] = {'D', 'O', 'N', 'E'};

struct record {
    uint32_t generation;
    unsigned bank;
    unsigned slot;
    size_t size;
};

static void clear_private(void *bytes, size_t size)
{
    volatile uint8_t *p = bytes;
    while (size--) *p++ = 0;
}

static uint32_t read_le32(const uint8_t *bytes)
{
    return bytes[0] | (uint32_t)bytes[1] << 8 | (uint32_t)bytes[2] << 16 |
           (uint32_t)bytes[3] << 24;
}

static void write_le32(uint8_t *bytes, uint32_t number)
{
    for (unsigned i = 0; i < 4; ++i) {
        bytes[i] = (uint8_t)number;
        number >>= 8;
    }
}

static uint32_t add_crc(uint32_t crc, const uint8_t *bytes, size_t size)
{
    for (size_t i = 0; i < size; ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1u) ? UINT32_C(0xedb88320) : 0u);
    }
    return crc;
}

static bool all_erased(const uint8_t *bytes, size_t size)
{
    for (size_t i = 0; i < size; ++i)
        if (bytes[i] != UINT8_MAX) return false;
    return true;
}

/* Keep the NXS1 layout at every legacy slot boundary. Each continuation
 * leaves its 32-byte header erased so user bytes can never look like a
 * second committed record. The first header covers the logical payload. */
static unsigned slots_for(size_t size)
{
    return (unsigned)((size + SLOT_PAYLOAD - 1) / SLOT_PAYLOAD);
}

static size_t record_offset(const struct record *record)
{
    return record->slot * SLOT_SIZE;
}

static size_t payload_offset(const struct record *record, size_t position)
{
    return record_offset(record) + HEADER_SIZE + position + (position / SLOT_PAYLOAD) * HEADER_SIZE;
}

static size_t payload_part(const struct record *record, size_t position)
{
    size_t available = SLOT_PAYLOAD - position % SLOT_PAYLOAD;
    size_t remaining = record->size - position;
    return remaining < available ? remaining : available;
}

static enum nx_store_result check_payload(const struct nx_store_io *io,
        const struct record *record, const uint8_t *header)
{
    uint32_t crc = add_crc(UINT32_MAX, header, CRC_OFFSET);
    uint8_t scratch[CHUNK_SIZE];
    enum nx_store_result result = NX_STORE_OK;
    for (size_t position = 0; position < record->size; ) {
        size_t count = payload_part(record, position);
        if (count > sizeof scratch) count = sizeof scratch;
        if (!io->read(io->context, record->bank, payload_offset(record, position), scratch, count)) {
            result = NX_STORE_IO_ERROR;
            break;
        }
        crc = add_crc(crc, scratch, count);
        position += count;
    }
    clear_private(scratch, sizeof scratch);
    if (result != NX_STORE_OK) return result;
    return ~crc == read_le32(header + CRC_OFFSET) ? NX_STORE_OK : NX_STORE_EMPTY;
}

static enum nx_store_result latest_in_bank(const struct nx_store_io *io, unsigned bank,
                                          struct record *found, unsigned *next)
{
    *next = 0;
    /* Each append has a higher generation within its bank. The first valid
     * record found backwards also handles torn program or erase operations. */
    for (unsigned end = SLOTS_PER_BANK; end > 0; --end) {
        struct record record = {.bank = bank, .slot = end - 1};
        uint8_t header[HEADER_SIZE];
        if (!io->read(io->context, bank, record_offset(&record), header, sizeof header))
            return NX_STORE_IO_ERROR;
        if (!*next && !all_erased(header, sizeof header)) *next = end;
        if (memcmp(header, format, sizeof format)) continue;
        record.size = read_le32(header + 8);
        if (!record.size || record.size > NX_STORE_PAYLOAD_MAX) continue;
        unsigned after = record.slot + slots_for(record.size);
        if (after > SLOTS_PER_BANK) continue;
        /* Reserve continuations even for a torn write or an all-FF tail. */
        if (*next < after) *next = after;
        if (memcmp(header + COMMIT_OFFSET, commit, sizeof commit)) continue;
        enum nx_store_result result = check_payload(io, &record, header);
        if (result == NX_STORE_IO_ERROR) return result;
        if (result == NX_STORE_OK) {
            record.generation = read_le32(header + 4);
            *found = record;
            return NX_STORE_OK;
        }
    }
    return NX_STORE_EMPTY;
}

static enum nx_store_result scan(const struct nx_store_io *io, struct record *record,
                                 unsigned next[2])
{
    struct record candidates[2] = {0};
    enum nx_store_result a = latest_in_bank(io, 0, &candidates[0], &next[0]);
    enum nx_store_result b = latest_in_bank(io, 1, &candidates[1], &next[1]);
    if (a == NX_STORE_IO_ERROR || b == NX_STORE_IO_ERROR) return NX_STORE_IO_ERROR;
    if (a == NX_STORE_EMPTY && b == NX_STORE_EMPTY) return NX_STORE_EMPTY;
    uint32_t delta = candidates[1].generation - candidates[0].generation;
    unsigned bank = b == NX_STORE_OK &&
        (a != NX_STORE_OK || (delta && delta < UINT32_C(0x80000000)));
    *record = candidates[bank];
    return NX_STORE_OK;
}

static enum nx_store_result match(const struct nx_store_io *io, unsigned bank,
        size_t offset, const uint8_t *bytes, size_t size, bool *same)
{
    uint8_t scratch[CHUNK_SIZE];
    *same = true;
    enum nx_store_result result = NX_STORE_OK;
    for (size_t position = 0; position < size; ) {
        size_t count = size - position;
        if (count > sizeof scratch) count = sizeof scratch;
        if (!io->read(io->context, bank, offset + position, scratch, count)) {
            result = NX_STORE_IO_ERROR;
            break;
        }
        *same = bytes ? !memcmp(scratch, bytes + position, count) : all_erased(scratch, count);
        if (!*same) break;
        position += count;
    }
    clear_private(scratch, sizeof scratch);
    return result;
}

static enum nx_store_result match_payload(const struct nx_store_io *io,
        const struct record *record, const uint8_t *bytes, bool *same)
{
    for (size_t position = 0; position < record->size; ) {
        size_t count = payload_part(record, position);
        enum nx_store_result result = match(io, record->bank, payload_offset(record, position),
                                            bytes + position, count, same);
        if (result != NX_STORE_OK || !*same) return result;
        position += count;
    }
    return NX_STORE_OK;
}

static enum nx_store_result append(const struct nx_store_io *io, const struct record *record,
                                   const uint8_t *bytes)
{
    uint8_t header[CRC_OFFSET + 4];
    memcpy(header, format, sizeof format);
    write_le32(header + 4, record->generation);
    write_le32(header + 8, (uint32_t)record->size);
    uint32_t crc = add_crc(UINT32_MAX, header, CRC_OFFSET);
    write_le32(header + CRC_OFFSET, ~add_crc(crc, bytes, record->size));

    size_t offset = record_offset(record);
    if (!io->program(io->context, record->bank, offset, header, sizeof header))
        return NX_STORE_IO_ERROR;
    size_t position = 0;
    while (position + 1 < record->size) {
        size_t count = payload_part(record, position) & ~(size_t)1;
        if (!io->program(io->context, record->bank, payload_offset(record, position),
                         bytes + position, count)) return NX_STORE_IO_ERROR;
        position += count;
    }
    if (position < record->size) {
        uint8_t tail[2] = {bytes[position], UINT8_MAX};
        bool written = io->program(io->context, record->bank, payload_offset(record, position),
                                   tail, sizeof tail);
        clear_private(tail, sizeof tail);
        if (!written) return NX_STORE_IO_ERROR;
    }

    bool same;
    if (match(io, record->bank, offset, header, sizeof header, &same) != NX_STORE_OK || !same ||
        match_payload(io, record, bytes, &same) != NX_STORE_OK || !same)
        return NX_STORE_IO_ERROR;
    offset += COMMIT_OFFSET;
    if (!io->program(io->context, record->bank, offset, commit, sizeof commit) ||
        match(io, record->bank, offset, commit, sizeof commit, &same) != NX_STORE_OK || !same)
        return NX_STORE_IO_ERROR;
    return NX_STORE_OK;
}

enum nx_store_result nx_store_save(const struct nx_store_io *io, const void *bytes, size_t size)
{
    if (!io || !io->read || !io->program || !io->erase || !bytes ||
        !size || size > NX_STORE_PAYLOAD_MAX) return NX_STORE_INVALID;
    struct record last = {0};
    unsigned next[2];
    enum nx_store_result result = scan(io, &last, next);
    if (result == NX_STORE_IO_ERROR) return result;
    if (result == NX_STORE_OK && last.size == size) {
        bool same;
        enum nx_store_result checked = match_payload(io, &last, bytes, &same);
        if (checked != NX_STORE_OK || same) return checked;
    }
    struct record record = {
        .bank = last.bank,
        .slot = next[last.bank],
        .size = size,
        .generation = last.generation + 1,
    };
    unsigned slots = slots_for(size);
    for (; record.slot + slots <= SLOTS_PER_BANK; ++record.slot) {
        bool empty;
        result = match(io, record.bank, record_offset(&record), NULL, slots * SLOT_SIZE, &empty);
        if (result != NX_STORE_OK) return result;
        if (empty) return append(io, &record, bytes);
    }

    /* Reuse the other bank only. A torn erase or write there leaves the
     * last committed record in the current bank intact. */
    record.bank ^= 1u;
    record.slot = 0;
    bool empty;
    result = match(io, record.bank, 0, NULL, NX_STORE_SECTOR_SIZE, &empty);
    if (result != NX_STORE_OK) return result;
    if (!empty) {
        if (!io->erase(io->context, record.bank)) return NX_STORE_IO_ERROR;
        result = match(io, record.bank, 0, NULL, NX_STORE_SECTOR_SIZE, &empty);
        if (result != NX_STORE_OK || !empty) return NX_STORE_IO_ERROR;
    }
    return append(io, &record, bytes);
}

enum nx_store_result nx_store_load(const struct nx_store_io *io, void *bytes,
                                  size_t capacity, size_t *size)
{
    if (!io || !io->read || (!bytes && capacity) || !size) return NX_STORE_INVALID;
    *size = 0;
    struct record record;
    unsigned next[2];
    enum nx_store_result result = scan(io, &record, next);
    if (result != NX_STORE_OK) return result;
    if (capacity < record.size) {
        *size = record.size;
        return NX_STORE_TOO_SMALL;
    }
    for (size_t position = 0; position < record.size; ) {
        size_t count = payload_part(&record, position);
        if (!io->read(io->context, record.bank, payload_offset(&record, position),
                      (uint8_t *)bytes + position, count)) {
            clear_private(bytes, record.size);
            return NX_STORE_IO_ERROR;
        }
        position += count;
    }
    *size = record.size;
    return NX_STORE_OK;
}
