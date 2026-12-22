#include "nor.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { ARRAY, SELECT, CFI, UNLOCK1, UNLOCK2, PROGRAM, ERASE1, ERASE2, ERASE3 };

struct model {
    uint8_t bytes[2][NX_STORE_SECTOR_SIZE];
    unsigned state, tick, commands, programs, erases, busy;
    bool protect_second, wrong_id, wrong_geometry, timed_out, ignore_program, slow_program, stable_dq6;
    unsigned program_busy, status_offset;
    uint16_t status_dq7;
};

static unsigned bank(unsigned offset)
{
    assert(!(offset & 1u) && offset >= NX_STORE_NOR_BANK0 &&
           offset < NX_STORE_NOR_BANK1 + NX_STORE_SECTOR_SIZE);
    return offset >= NX_STORE_NOR_BANK1;
}

static uint16_t read_word(void *context, unsigned offset)
{
    struct model *flash = context;
    unsigned selected_bank = bank(offset);
    unsigned position = offset & (NX_STORE_SECTOR_SIZE - 1);
    if (flash->state == SELECT) {
        switch (position / 2) {
        case 0: return flash->wrong_id ? 0x0004 : 0x0001;
        case 1: return 0x227e;
        case 2: return selected_bank == 1 && flash->protect_second;
        case 0xe: return 0x2213;
        case 0xf: return 0x2201;
        default: assert(false);
        }
    }
    if (flash->state == CFI) {
        static const uint16_t cfi[0x50] = {
            [0x10] = 'Q', [0x11] = 'R', [0x12] = 'Y', [0x13] = 2,
            [0x27] = 0x17, [0x28] = 1, [0x2c] = 1, [0x2d] = 0x7f,
            [0x30] = 1, [0x4f] = 4,
        };
        assert(position / 2 < 0x50);
        if (flash->wrong_geometry && position / 2 == 0x2d) return 0x3f;
        return cfi[position / 2];
    }
    assert(flash->state == ARRAY);
    if (flash->busy) {
        assert(offset == flash->status_offset);
        bool dq6 = flash->busy-- & 1u;
        return flash->status_dq7 | (flash->timed_out ? 0x20 : 0) |
               (!flash->stable_dq6 && dq6 ? 0x40 : 0);
    }
    return flash->bytes[selected_bank][position] |
           (uint16_t)flash->bytes[selected_bank][position + 1] << 8;
}

static void write_word(void *context, unsigned offset, uint16_t value)
{
    struct model *flash = context;
    unsigned selected_bank = bank(offset);
    unsigned position = offset & (NX_STORE_SECTOR_SIZE - 1);
    ++flash->commands;
    if (flash->state != PROGRAM && value == 0x00f0) {
        flash->state = ARRAY;
        flash->busy = 0;
        return;
    }
    switch (flash->state) {
    case ARRAY:
        if (value == 0x0098) {
            assert(position == 0x00aa);
            flash->state = CFI;
            break;
        }
        assert(position == 0x0aaa && value == 0x00aa);
        flash->state = UNLOCK1;
        break;
    case UNLOCK1:
        assert(position == 0x0554 && value == 0x0055);
        flash->state = UNLOCK2;
        break;
    case UNLOCK2:
        assert(position == 0x0aaa);
        switch (value) {
        case 0x0090: flash->state = SELECT; break;
        case 0x00a0: flash->state = PROGRAM; break;
        case 0x0080: flash->state = ERASE1; break;
        default: assert(false);
        }
        break;
    case PROGRAM:
        flash->state = ARRAY;
        if (!flash->ignore_program) {
            flash->bytes[selected_bank][position] &= (uint8_t)value;
            flash->bytes[selected_bank][position + 1] &= (uint8_t)(value >> 8);
        }
        flash->busy = flash->slow_program ? 32 : (flash->program_busy ? flash->program_busy : 4);
        flash->status_offset = offset;
        flash->status_dq7 = (uint16_t)~value & 0x80;
        ++flash->programs;
        break;
    case ERASE1:
        assert(position == 0x0aaa && value == 0x00aa);
        flash->state = ERASE2;
        break;
    case ERASE2:
        assert(position == 0x0554 && value == 0x0055);
        flash->state = ERASE3;
        break;
    case ERASE3:
        assert(!position && value == 0x0030);
        flash->state = ARRAY;
        memset(flash->bytes[selected_bank], UINT8_MAX, NX_STORE_SECTOR_SIZE);
        flash->busy = 4;
        flash->status_offset = offset;
        flash->status_dq7 = 0;
        ++flash->erases;
        break;
    default:
        assert(false);
    }
}

static uint32_t millis(void *context)
{
    return ((struct model *)context)->tick;
}

static void service(void *context)
{
    ++((struct model *)context)->tick;
}

int main(void)
{
    static struct model flash;
    memset(flash.bytes, UINT8_MAX, sizeof flash.bytes);
    struct nx_store_nor nor;
    struct nx_store_io io;
    struct nx_store_nor_bus bus = {&flash, read_word, write_word, millis, service};

    flash.protect_second = true;
    assert(!nx_store_nor_open(&nor, &bus, &io) && flash.state == ARRAY);
    flash.protect_second = false;
    flash.wrong_id = true;
    assert(!nx_store_nor_open(&nor, &bus, &io) && flash.state == ARRAY);
    flash.wrong_id = false;
    flash.wrong_geometry = true;
    assert(!nx_store_nor_open(&nor, &bus, &io) && flash.state == ARRAY);
    flash.wrong_geometry = false;
    assert(nx_store_nor_open(&nor, &bus, &io) && flash.state == ARRAY);
    assert(!flash.programs && !flash.erases);

    const uint8_t data[] = {0xf0, 0x00, 0x54, 0x23};
    unsigned commands = flash.commands;
    assert(!io.program(io.context, 0, 1, data, sizeof data));
    assert(!io.program(io.context, 1, NX_STORE_SECTOR_SIZE - 2, data, sizeof data));
    assert(!io.erase(io.context, 2));
    assert(flash.commands == commands);

    assert(io.program(io.context, 1, 0, data, sizeof data) && flash.programs == 2);
    uint8_t output[sizeof data];
    assert(io.read(io.context, 1, 1, output, sizeof output - 1));
    assert(!memcmp(output, data + 1, sizeof output - 1));
    assert(io.read(io.context, 0, 0, output, sizeof output) && output[0] == UINT8_MAX);
    memset(output, UINT8_MAX, sizeof output);
    assert(!io.program(io.context, 1, 0, output, sizeof output));
    assert(nor.operation == NX_STORE_NOR_PROGRAM && nor.fault == NX_STORE_NOR_FAULT_BITS &&
           nor.fault_offset == NX_STORE_NOR_BANK1);
    assert(flash.programs == 2);
    assert(io.erase(io.context, 1) && flash.erases == 1);
    assert(io.read(io.context, 1, 0, output, sizeof output) && output[0] == UINT8_MAX);

    flash.ignore_program = true;
    assert(!io.program(io.context, 1, 2, data, 2) && nor.available);
    assert(nor.operation == NX_STORE_NOR_PROGRAM && nor.fault == NX_STORE_NOR_FAULT_VERIFY &&
           nor.fault_offset == NX_STORE_NOR_BANK1 + 2);
    flash.ignore_program = false;

    assert(nx_store_save(&io, data, sizeof data - 1) == NX_STORE_OK);
    size_t size;
    assert(nx_store_load(&io, output, sizeof output, &size) == NX_STORE_OK);
    assert(size == sizeof data - 1 && !memcmp(output, data, size));
    flash.timed_out = true;
    assert(!io.erase(io.context, 1) && !nor.available);
    assert(nor.operation == NX_STORE_NOR_ERASE && nor.fault == NX_STORE_NOR_FAULT_DQ5 &&
           nor.fault_offset == NX_STORE_NOR_BANK1);
    assert(!io.read(io.context, 0, 0, output, sizeof output));
    flash.timed_out = false;
    assert(nx_store_nor_open(&nor, &bus, &io));
    flash.tick = UINT32_MAX - 2;
    flash.stable_dq6 = true; /* DQ7 remains meaningful without a detectable toggle. */
    flash.program_busy = 8;
    assert(io.program(io.context, 1, 2, data, 2) && nor.available);
    flash.program_busy = 13; /* finishes during the final deadline check */
    assert(io.program(io.context, 1, 4, data + 2, 2) && nor.available);
    flash.timed_out = true;
    flash.program_busy = 1; /* DQ5 asserted, but the DQ7 recheck detects completion. */
    assert(io.program(io.context, 1, 6, data, 2) && nor.available);
    flash.program_busy = 4;
    assert(!io.program(io.context, 1, 8, data + 2, 2) && !nor.available);
    assert(nor.operation == NX_STORE_NOR_PROGRAM && nor.fault == NX_STORE_NOR_FAULT_DQ5 &&
           nor.fault_offset == NX_STORE_NOR_BANK1 + 8);
    flash.timed_out = false;
    assert(nx_store_nor_open(&nor, &bus, &io));
    flash.slow_program = true;
    assert(!io.program(io.context, 1, 10, data, 2) && !nor.available);
    assert(nor.operation == NX_STORE_NOR_PROGRAM && nor.fault == NX_STORE_NOR_FAULT_DEADLINE &&
           nor.fault_offset == NX_STORE_NOR_BANK1 + 10);
    puts("S29GL064N: x16 query, protection, command bounds, program, erase and fault reporting passed");
    return 0;
}
