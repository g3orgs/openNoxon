#include "nor.h"

/* S29GL064N datasheet 8.8, 9 and 10 (x16). Input offsets are CPU bytes.
 * A21..A11 are don't-care on unlock cycles, so every write stays within
 * the two sectors that are reserved for this standalone application. */
enum {
    UNLOCK1 = 2 * 0x555,
    UNLOCK2 = 2 * 0x2aa,
    STATUS_DATA = 0x80,
    STATUS_TOGGLE = 0x40,
    STATUS_TIMEOUT = 0x20,
    /* Host watchdog, including millisecond granularity and service time.
     * The chip's own DQ5 failure and word verification still take precedence. */
    PROGRAM_MS = 12,
    ERASE_MS = 16384,
    POLL_LIMIT = 8000000,
};

static void reset(const struct nx_store_nor_bus *bus, unsigned base)
{
    bus->write(bus->context, base, 0x00f0);
}

static void unlock(const struct nx_store_nor_bus *bus, unsigned base)
{
    bus->write(bus->context, base + UNLOCK1, 0x00aa);
    bus->write(bus->context, base + UNLOCK2, 0x0055);
}

static uint16_t word(const struct nx_store_nor_bus *bus, unsigned x16_offset)
{
    return bus->read(bus->context, NX_STORE_NOR_BANK0 + 2 * x16_offset);
}

static enum nx_store_nor_protection protection(uint8_t status)
{
    switch (status) {
    case 0: return NX_STORE_NOR_UNPROTECTED;
    case 1: return NX_STORE_NOR_PROTECTED;
    default: return NX_STORE_NOR_PROTECTION_UNKNOWN;
    }
}

static enum nx_store_nor_probe probe(struct nx_store_nor *nor, const struct nx_store_nor_bus *bus)
{
    reset(bus, NX_STORE_NOR_BANK0);
    unlock(bus, NX_STORE_NOR_BANK0);
    bus->write(bus->context, NX_STORE_NOR_BANK0 + UNLOCK1, 0x0090);
    bool match = (uint8_t)word(bus, 0) == 1 && word(bus, 1) == 0x227e &&
                 word(bus, 0xe) == 0x2213 && word(bus, 0xf) == 0x2201;
    if (match) {
        nor->protection[0] = protection((uint8_t)word(bus, 2));
        nor->protection[1] = protection((uint8_t)bus->read(bus->context, NX_STORE_NOR_BANK1 + 4));
    }
    reset(bus, NX_STORE_NOR_BANK0);
    if (!match) return NX_STORE_NOR_PROBE_CHIP_ID;
    if (nor->protection[0] != NX_STORE_NOR_UNPROTECTED ||
        nor->protection[1] != NX_STORE_NOR_UNPROTECTED) return NX_STORE_NOR_PROBE_PROTECTION;

    bus->write(bus->context, NX_STORE_NOR_BANK0 + 2 * 0x55, 0x0098);
    match = word(bus, 0x10) == 'Q' && word(bus, 0x11) == 'R' && word(bus, 0x12) == 'Y' &&
            word(bus, 0x13) == 2 && !word(bus, 0x14) && word(bus, 0x27) == 0x17 &&
            word(bus, 0x28) == 1 && !word(bus, 0x29) && word(bus, 0x2c) == 1 &&
            word(bus, 0x2d) == 0x7f && !word(bus, 0x2e) && !word(bus, 0x2f) &&
            word(bus, 0x30) == 1 && word(bus, 0x4f) == 4;
    reset(bus, NX_STORE_NOR_BANK0);
    return match ? NX_STORE_NOR_PROBE_OK : NX_STORE_NOR_PROBE_CFI;
}

static bool bank_offset(const struct nx_store_nor *nor, unsigned bank,
                        size_t position, size_t size, unsigned *offset)
{
    if (!nor->available || bank > 1 || position > NX_STORE_SECTOR_SIZE ||
        size > NX_STORE_SECTOR_SIZE - position) return false;
    *offset = (bank == 0 ? NX_STORE_NOR_BANK0 : NX_STORE_NOR_BANK1) + (unsigned)position;
    return true;
}

static bool read_bytes(void *context, unsigned bank, size_t position, void *bytes, size_t size)
{
    const struct nx_store_nor *nor = context;
    unsigned offset;
    if (!bank_offset(nor, bank, position, size, &offset) || (!bytes && size)) return false;
    const struct nx_store_nor_bus *bus = &nor->bus;
    uint8_t *output = bytes;
    for (size_t i = 0; i < size; ) {
        uint16_t value = bus->read(bus->context, offset & ~1u);
        if (!(offset & 1u)) {
            output[i++] = (uint8_t)value;
            ++offset;
        }
        if (i < size) {
            output[i++] = (uint8_t)(value >> 8);
            ++offset;
        }
    }
    return true;
}

static bool record_fault(struct nx_store_nor *nor, enum nx_store_nor_operation operation,
                         enum nx_store_nor_fault fault, unsigned offset)
{
    nor->operation = operation;
    nor->fault = fault;
    nor->fault_offset = offset;
    return false;
}

static bool verify_word(struct nx_store_nor *nor, enum nx_store_nor_operation operation,
                        unsigned offset, uint16_t expected)
{
    const struct nx_store_nor_bus *bus = &nor->bus;
    if (bus->read(bus->context, offset) != expected)
        return record_fault(nor, operation, NX_STORE_NOR_FAULT_VERIFY, offset);
    return true;
}

static bool poll_complete(const struct nx_store_nor_bus *bus, enum nx_store_nor_operation operation,
                          unsigned offset, uint16_t expected, uint16_t *status)
{
    uint16_t first = bus->read(bus->context, offset);
    if (operation == NX_STORE_NOR_PROGRAM) {
        /* S29GL064N section 10.11: DQ7 reads as the complement of the
         * programmed bit until completion, at the exact program address.
         * An independent read must verify all 16 bits once DQ7 matches. */
        *status = first;
        return !((first ^ expected) & STATUS_DATA);
    }
    *status = bus->read(bus->context, offset);
    return !((first ^ *status) & STATUS_TOGGLE);
}

static bool wait_ready(struct nx_store_nor *nor, enum nx_store_nor_operation operation,
                       unsigned offset, uint16_t expected, uint32_t timeout)
{
    const struct nx_store_nor_bus *bus = &nor->bus;
    uint32_t start = bus->millis(bus->context);
    enum nx_store_nor_fault fault = NX_STORE_NOR_FAULT_POLL_LIMIT;
    for (unsigned poll = 0; poll < POLL_LIMIT; ++poll) {
        uint16_t status;
        if (poll_complete(bus, operation, offset, expected, &status))
            return verify_word(nor, operation, offset, expected);
        if (status & STATUS_TIMEOUT) {
            /* DQ5 can assert as the operation completes. Confirm status
             * before classifying it as a failure. */
            if (poll_complete(bus, operation, offset, expected, &status))
                return verify_word(nor, operation, offset, expected);
            fault = NX_STORE_NOR_FAULT_DQ5;
            break;
        }
        if (bus->millis(bus->context) - start >= timeout) {
            /* The operation can finish between status and clock reads. */
            if (poll_complete(bus, operation, offset, expected, &status))
                return verify_word(nor, operation, offset, expected);
            fault = NX_STORE_NOR_FAULT_DEADLINE;
            break;
        }
        if (bus->service) bus->service(bus->context);
    }
    /* F0 can clear a completed failure. A still-busy chip may ignore it,
     * so retire the backend for the rest of this boot either way. */
    reset(bus, offset);
    nor->available = false;
    return record_fault(nor, operation, fault, offset);
}

static uint16_t data_word(const uint8_t *bytes)
{
    return bytes[0] | (uint16_t)bytes[1] << 8;
}

static bool program(void *context, unsigned bank, size_t position, const void *bytes, size_t size)
{
    struct nx_store_nor *nor = context;
    unsigned start;
    if (!bytes || !size || ((position | size) & 1u) ||
        !bank_offset(nor, bank, position, size, &start)) return false;
    const struct nx_store_nor_bus *bus = &nor->bus;
    const uint8_t *input = bytes;
    const unsigned base = start - (unsigned)position;
    for (unsigned i = 0; i < size; i += 2) {
        uint16_t value = data_word(input + i);
        if ((bus->read(bus->context, start + i) & value) != value)
            return record_fault(nor, NX_STORE_NOR_PROGRAM, NX_STORE_NOR_FAULT_BITS, start + i);
    }
    for (unsigned i = 0; i < size; i += 2) {
        uint16_t value = data_word(input + i);
        if (bus->read(bus->context, start + i) == value) continue;
        unlock(bus, base);
        bus->write(bus->context, base + UNLOCK1, 0x00a0);
        bus->write(bus->context, start + i, value);
        if (!wait_ready(nor, NX_STORE_NOR_PROGRAM, start + i, value, PROGRAM_MS)) return false;
        if (bus->service) bus->service(bus->context);
    }
    return true;
}

static bool erase(void *context, unsigned bank)
{
    struct nx_store_nor *nor = context;
    unsigned base;
    if (!bank_offset(nor, bank, 0, NX_STORE_SECTOR_SIZE, &base)) return false;
    const struct nx_store_nor_bus *bus = &nor->bus;
    unlock(bus, base);
    bus->write(bus->context, base + UNLOCK1, 0x0080);
    unlock(bus, base);
    bus->write(bus->context, base, 0x0030);
    return wait_ready(nor, NX_STORE_NOR_ERASE, base, UINT16_MAX, ERASE_MS);
}

bool nx_store_nor_open(struct nx_store_nor *nor, const struct nx_store_nor_bus *bus,
                       struct nx_store_io *io)
{
    if (!nor) return false;
    nor->available = false;
    nor->fault = NX_STORE_NOR_FAULT_NONE;
    nor->probe = NX_STORE_NOR_PROBE_BAD_BUS;
    nor->protection[0] = nor->protection[1] = NX_STORE_NOR_PROTECTION_UNKNOWN;
    if (!bus || !bus->read || !bus->write || !bus->millis || !io) return false;
    nor->probe = probe(nor, bus);
    if (nor->probe != NX_STORE_NOR_PROBE_OK) return false;
    nor->bus = *bus;
    nor->available = true;
    *io = (struct nx_store_io){nor, read_bytes, program, erase};
    return true;
}
