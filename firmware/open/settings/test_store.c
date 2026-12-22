#include "store.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { HEADER = 32, LEGACY = 2048, SLOT = 2080, SLOTS = 31 };

struct model {
    uint8_t bytes[2][NX_STORE_SECTOR_SIZE];
    size_t mutation_limit;
    size_t mutations;
    unsigned programs;
    unsigned erases[2];
    bool read_error;
    size_t ignore_program_at, fail_payload_read_at;
};

static bool read_bytes(void *context, unsigned bank, size_t offset, void *bytes, size_t size)
{
    struct model *flash = context;
    assert(bank < 2 && offset <= NX_STORE_SECTOR_SIZE && size <= NX_STORE_SECTOR_SIZE - offset);
    if (flash->read_error || (size == LEGACY && offset == flash->fail_payload_read_at)) return false;
    memcpy(bytes, flash->bytes[bank] + offset, size);
    return true;
}

static bool program(void *context, unsigned bank, size_t offset, const void *bytes, size_t size)
{
    struct model *flash = context;
    const uint8_t *input = bytes;
    assert(bank < 2 && offset < NX_STORE_SECTOR_SIZE && size <= NX_STORE_SECTOR_SIZE - offset);
    assert(!(offset & 1u) && !(size & 1u) && size);
    ++flash->programs;
    if (offset && flash->ignore_program_at == offset) return true;
    for (size_t i = 0; i < size; ++i) {
        uint8_t *target = &flash->bytes[bank][offset + i];
        assert((*target & input[i]) == input[i]);
        if (flash->mutations == flash->mutation_limit) return false;
        *target &= input[i];
        ++flash->mutations;
    }
    return true;
}

static bool erase(void *context, unsigned bank)
{
    struct model *flash = context;
    assert(bank < 2);
    ++flash->erases[bank];
    for (size_t i = 0; i < NX_STORE_SECTOR_SIZE; ++i) {
        if (flash->mutations == flash->mutation_limit) return false;
        flash->bytes[bank][i] = UINT8_MAX;
        ++flash->mutations;
    }
    return true;
}

static void check(const struct nx_store_io *io, const void *expected, size_t size)
{
    uint8_t output[NX_STORE_PAYLOAD_MAX];
    size_t stored = 0;
    assert(nx_store_load(io, output, sizeof output, &stored) == NX_STORE_OK);
    assert(stored == size && !memcmp(output, expected, size));
}

static void check_blank(const uint8_t *bytes, size_t count)
{
    for (size_t i = 0; i < count; ++i) assert(bytes[i] == UINT8_MAX);
}

static void test_upgrade(const struct nx_store_io *io, const struct model *baseline,
                         const uint8_t *old, uint8_t *newer)
{
    struct model *flash = io->context;
    const size_t second = 2 * SLOT + HEADER;
    const size_t full = NX_STORE_PAYLOAD_MAX;
    size_t size;
    assert(full == 4096);
    assert(nx_store_save(io, newer, full + 1) == NX_STORE_INVALID);

    /* A lost program in the second slot must be caught before the commit. */
    flash->ignore_program_at = second;
    assert(nx_store_save(io, newer, full) == NX_STORE_IO_ERROR);
    check_blank(flash->bytes[0] + SLOT + 28, 4);
    check(io, old, LEGACY);

    /* Exercise every interrupted byte of both slots in a legacy bank. */
    for (size_t cut = 0; cut < 16 + full + 4; ++cut) {
        *flash = *baseline;
        flash->mutation_limit = flash->mutations + cut;
        assert(nx_store_save(io, newer, full) == NX_STORE_IO_ERROR);
        check(io, old, LEGACY);
        flash->mutation_limit = SIZE_MAX;
        assert(nx_store_save(io, newer, full) == NX_STORE_OK);
        check(io, newer, full);
    }

    *flash = *baseline;
    assert(nx_store_save(io, newer, full) == NX_STORE_OK);
    assert(!memcmp(flash->bytes[0] + SLOT, "NXS1", 4));
    check_blank(flash->bytes[0] + 2 * SLOT, HEADER);
    assert(!memcmp(flash->bytes[0] + second, newer + LEGACY, LEGACY));
    assert(nx_store_load(io, NULL, 0, &size) == NX_STORE_TOO_SMALL && size == full);
    unsigned programs = flash->programs;
    assert(nx_store_save(io, newer, full) == NX_STORE_OK && programs == flash->programs);
    uint8_t output[NX_STORE_PAYLOAD_MAX];
    memset(output, 0x7e, sizeof output);
    flash->fail_payload_read_at = second;
    assert(nx_store_load(io, output, sizeof output, &size) == NX_STORE_IO_ERROR && !size);
    for (size_t i = 0; i < full; ++i) assert(!output[i]);
    flash->fail_payload_read_at = 0;
    flash->bytes[0][second + LEGACY - 1] ^= 1;
    check(io, old, LEGACY);

    /* Even an entirely erased continuation belongs to its first slot.
     * A change in the second half alone must trigger the next append. */
    *flash = *baseline;
    memset(newer + LEGACY, UINT8_MAX, LEGACY);
    assert(nx_store_save(io, newer, full) == NX_STORE_OK);
    newer[full - 1] = 0;
    assert(nx_store_save(io, newer, full) == NX_STORE_OK);
    check_blank(flash->bytes[0] + 2 * SLOT, SLOT);
    assert(!memcmp(flash->bytes[0] + 3 * SLOT, "NXS1", 4));
    check(io, newer, full);
    flash->bytes[0][3 * SLOT + 28] ^= 1;
    newer[full - 1] = UINT8_MAX;
    check(io, newer, full);

    /* A clear header alone is insufficient to reuse a slot. */
    *flash = *baseline;
    flash->bytes[0][second + 97] = 0;
    newer[LEGACY] = 0x42;
    assert(nx_store_save(io, newer, LEGACY + 1) == NX_STORE_OK);
    check_blank(flash->bytes[0] + SLOT, SLOT);
    assert(!memcmp(flash->bytes[0] + 3 * SLOT, "NXS1", 4));
    assert(flash->bytes[0][4 * SLOT + HEADER + 1] == UINT8_MAX);
    check(io, newer, LEGACY + 1);
    memset(newer + LEGACY, 0x76, LEGACY);

    /* Starting with one legacy entry puts each new header on an odd slot.
     * The last payload ends exactly at the end of the final usable slot. */
    *flash = *baseline;
    for (unsigned i = 0; i < SLOTS - 1; ++i) {
        newer[0] = (uint8_t)i;
        assert(nx_store_save(io, newer, full) == NX_STORE_OK);
        check(io, newer, full);
    }
    assert(!flash->erases[0] && !flash->erases[1]);
    newer[0] = 0x76;
    assert(nx_store_save(io, newer, full) == NX_STORE_OK);
    assert(flash->erases[0] == 1 && !flash->erases[1]);
    check(io, newer, full);
}

int main(void)
{
    static struct model flash, baseline;
    struct nx_store_io io = {&flash, read_bytes, program, erase};
    memset(flash.bytes, UINT8_MAX, sizeof flash.bytes);
    flash.mutation_limit = SIZE_MAX;

    size_t size = 1;
    assert(nx_store_load(&io, NULL, 0, &size) == NX_STORE_EMPTY && !size);
    assert(nx_store_save(&io, "", 0) == NX_STORE_INVALID);

    static uint8_t old[LEGACY], newer[NX_STORE_PAYLOAD_MAX];
    memset(old, 0xfc, sizeof old);
    memset(newer, 0x76, sizeof newer);
    assert(nx_store_save(&io, old, sizeof old) == NX_STORE_OK);
    /* Original single-slot header, including the CRC of 2048 bytes of FC. */
    static const uint8_t legacy_header[] = {
        'N','X','S','1', 1,0,0,0, 0,8,0,0, 0x10,0x2d,0x76,0xe1
    };
    assert(!memcmp(flash.bytes[0], legacy_header, sizeof legacy_header));
    check_blank(flash.bytes[0] + 16, 12);
    assert(!memcmp(flash.bytes[0] + 28, "DONE", 4));
    check(&io, old, sizeof old);
    assert(nx_store_load(&io, NULL, 0, &size) == NX_STORE_TOO_SMALL && size == sizeof old);
    unsigned programs = flash.programs;
    assert(nx_store_save(&io, old, sizeof old) == NX_STORE_OK);
    assert(flash.programs == programs);
    flash.read_error = true;
    assert(nx_store_save(&io, newer, sizeof newer) == NX_STORE_IO_ERROR);
    assert(flash.programs == programs);
    flash.read_error = false;

    baseline = flash;
    test_upgrade(&io, &baseline, old, newer);
    /* Power loss in each programmed byte, including the final marker. */
    for (size_t cut = 0; cut < 16 + 32 + 4; ++cut) {
        flash = baseline;
        flash.mutation_limit = flash.mutations + cut;
        assert(nx_store_save(&io, newer, 31) == NX_STORE_IO_ERROR);
        check(&io, old, sizeof old);
        flash.mutation_limit = SIZE_MAX;
        assert(nx_store_save(&io, newer, 31) == NX_STORE_OK);
        check(&io, newer, 31);
    }
    /* A committed but damaged payload falls back to the previous pass. */
    flash = baseline;
    assert(nx_store_save(&io, newer, 31) == NX_STORE_OK);
    flash.bytes[0][SLOT + HEADER] ^= 1;
    check(&io, old, sizeof old);

    flash = baseline;
    for (unsigned i = 1; i < SLOTS * 2; ++i) {
        old[0] = (uint8_t)i;
        assert(nx_store_save(&io, old, sizeof old) == NX_STORE_OK);
        assert(!memcmp(flash.bytes[i / SLOTS] + (i % SLOTS) * SLOT, "NXS1", 4));
        check(&io, old, sizeof old);
        if (i == SLOTS - 2) {
            /* A lone remaining slot cannot hold an extended record. */
            baseline = flash;
            assert(nx_store_save(&io, newer, sizeof newer) == NX_STORE_OK);
            check(&io, newer, sizeof newer);
            check_blank(flash.bytes[0] + (SLOTS - 1) * SLOT, SLOT);
            assert(!memcmp(flash.bytes[1], "NXS1", 4));
            /* A forged length in the last slot must not cross a bank. */
            memcpy(flash.bytes[0] + (SLOTS - 1) * SLOT, flash.bytes[1], HEADER);
            memset(flash.bytes[1], UINT8_MAX, NX_STORE_SECTOR_SIZE);
            check(&io, old, sizeof old);
            flash = baseline;
        }
    }
    assert(!flash.erases[0] && !flash.erases[1]);
    check(&io, old, sizeof old);

    /* Fill both banks, then interrupt erase and every stage of rollover. */
    baseline = flash;
    static const size_t cuts[] = {
        0, 1, 200, 65535, 65536, 65548, 65590,
        65536 + 16 + LEGACY, 65536 + 16 + LEGACY + 1,
        65536 + 16 + 4095, 65536 + 16 + 4096 + 3,
    };
    for (size_t i = 0; i < sizeof cuts / sizeof cuts[0]; ++i) {
        flash = baseline;
        flash.mutation_limit = flash.mutations + cuts[i];
        assert(nx_store_save(&io, newer, sizeof newer) == NX_STORE_IO_ERROR);
        check(&io, old, sizeof old);
        assert(flash.erases[0] == 1 && !flash.erases[1]);
        flash.mutation_limit = SIZE_MAX;
        assert(nx_store_save(&io, newer, sizeof newer) == NX_STORE_OK);
        check(&io, newer, sizeof newer);
        assert(!flash.erases[1]);
    }

    /* Initial OEM bytes are neither valid records nor writable NOR data. */
    memset(flash.bytes, 0x11, sizeof flash.bytes);
    flash.mutation_limit = SIZE_MAX;
    assert(nx_store_load(&io, NULL, 0, &size) == NX_STORE_EMPTY);
    assert(nx_store_save(&io, newer, sizeof newer) == NX_STORE_OK);
    check(&io, newer, sizeof newer);
    for (size_t i = 0; i < NX_STORE_SECTOR_SIZE; ++i)
        assert(flash.bytes[0][i] == 0x11);
    puts("settings journal: legacy and extended records, verification, power loss and rollover passed");
    return 0;
}
