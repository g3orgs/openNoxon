#include "bcm4318_pccard.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { CTL = 0x736, DATA_LOW = 0x738, DATA_HIGH = 0x73a, ADDR_LOW = 0x73c, ADDR_HIGH = 0x73e };
enum stage { SELECT_HIGH, SELECT_LOW, COMMAND, POLL, READ_LOW, READ_HIGH };
enum fault { NO_FAULT, NO_CARD, BUSY, BUS_LOST, CRC_ERROR };

struct model {
    uint16_t rom[NX_BCM4318_SPROM_WORDS];
    enum stage stage;
    enum fault fault;
    unsigned index, commands, polls, delays;
};

static void write_attribute(void *context, bool attribute, unsigned offset, uint16_t value)
{
    struct model *m = context;
    assert(attribute);
    switch (m->stage) {
    case SELECT_HIGH:
        assert(offset == ADDR_HIGH && value == m->index >> 7);
        m->stage = SELECT_LOW;
        break;
    case SELECT_LOW:
        assert(offset == ADDR_LOW && value == ((m->index << 1) & 0xff));
        m->stage = COMMAND;
        break;
    case COMMAND:
        assert(offset == CTL && value == 2);
        assert(m->index < NX_BCM4318_SPROM_WORDS);
        ++m->commands;
        m->polls = 0;
        m->stage = POLL;
        break;
    default: assert(false);
    }
}

static uint16_t read_attribute(void *context, bool attribute, unsigned offset)
{
    struct model *m = context;
    assert(attribute);
    if (offset == 0 || offset == 2) {
        assert(!m->commands);
        if (m->fault == NO_CARD) return UINT16_MAX;
        return offset == 0 ? 0x6518 : 0x6543;
    }
    if (m->stage == POLL) {
        assert(offset == CTL);
        ++m->polls;
        if (m->index == 7 && m->fault == BUS_LOST) return UINT16_MAX;
        if ((m->index == 7 && m->fault == BUSY) || m->polls < 3) return 0xab02;
        m->stage = READ_LOW;
        return 0xab0a;
    }
    uint16_t word = m->rom[m->index];
    if (m->fault == CRC_ERROR && m->index == 63) word ^= 0x100;
    if (m->stage == READ_LOW) {
        assert(offset == DATA_LOW);
        m->stage = READ_HIGH;
        return 0xab00 | (word & 0xff);
    }
    assert(m->stage == READ_HIGH && offset == DATA_HIGH);
    ++m->index;
    m->stage = SELECT_HIGH;
    return 0xab00 | (word >> 8);
}

static void delay_us(void *context, unsigned delay)
{
    struct model *m = context;
    assert(m->stage == POLL && delay == 10);
    ++m->delays;
}

static void check(uint16_t trailer, enum fault fault, unsigned revision)
{
    struct model m = {.fault = fault};
    for (unsigned i = 0; i < NX_BCM4318_SPROM_WORDS - 1; ++i)
        m.rom[i] = (uint16_t)(0xa123u + 0x037bu * i);
    m.rom[NX_BCM4318_SPROM_WORDS - 1] = trailer;

    const struct nx_bcm4318_pccard card = {
        .context = &m, .read = read_attribute, .write = write_attribute,
    };
    struct nx_bcm4318_sprom result;
    memset(&result, 0x55, sizeof result);
    unsigned char sentinel[sizeof result];
    memcpy(sentinel, &result, sizeof sentinel);
    assert(nx_bcm4318_read_sprom(&card, delay_us, &result) == (revision != 0));
    if (revision) {
        assert(result.revision == revision);
        assert(!memcmp(result.words, m.rom, sizeof result.words));
    } else {
        assert(!memcmp(&result, sentinel, sizeof result));
    }
    if (fault == NO_CARD) {
        assert(!m.commands && !m.delays && !m.index);
    } else if (fault == BUSY || fault == BUS_LOST) {
        assert(m.commands == 8 && m.index == 7);
        assert(m.polls == (fault == BUSY ? 1000u : 1u));
        assert(m.delays == (fault == BUSY ? 1014u : 14u));
    } else {
        assert(m.commands == NX_BCM4318_SPROM_WORDS && m.index == NX_BCM4318_SPROM_WORDS);
        assert(m.delays == 2 * NX_BCM4318_SPROM_WORDS);
    }
}

int main(void)
{
    /* Trailer CRCs from the b43-tools lookup table over the fixture bytes. */
    check(0xeb10, NO_FAULT, 1);
    check(0x8801, NO_FAULT, 1);
    check(0xc602, NO_FAULT, 2);
    check(0x3103, NO_FAULT, 3);
    check(0x5a04, NO_FAULT, 0);
    check(0xeb10, CRC_ERROR, 0);
    check(0xeb10, NO_CARD, 0);
    check(0xeb10, BUSY, 0);
    check(0xeb10, BUS_LOST, 0);
    puts("BCM4318 SPROM read-only commands, byte order, CRC, revisions, and bounded failure passed");
    return 0;
}
