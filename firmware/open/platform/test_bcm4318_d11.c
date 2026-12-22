#include "bcm4318_d11.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static const uint8_t ucode[] = {
    'u', 1, 0, 0, 0, 0, 0, 8, 0, 0xc0, 8, 0x4e, 0, 0, 0x16, 0x0c
};
static const uint8_t table[] = {
    'i', 1, 0, 0, 0, 0, 0, 2, 0x81, 0x60, 3, 1, 0, 4, 1, 0x66, 0xab, 0xcd
};

struct model {
    uint32_t ctl, selector;
    unsigned cleared, words, delays, polls, waits, accesses;
    bool irq_cleared, table_mode, no_response, fail_run, fail_read;
    const uint8_t *image;
    size_t size;
    unsigned writes, first_offset, last_offset;
    uint32_t first_value, last_value;
};

static bool record(struct model *m, unsigned offset, uint32_t value)
{
    assert(offset >= 0x100 && offset < 0x800 && offset != 0x120);
    if (!m->writes++) {
        m->first_offset = offset;
        m->first_value = value;
    }
    m->last_offset = offset;
    m->last_value = value;
    return true;
}

static bool write32(void *ctx, unsigned offset, uint32_t value)
{
    struct model *m = ctx;
    ++m->accesses;
    if (m->table_mode) return record(m, offset, value);
    if (offset == 0x120) {
        if (!m->ctl) assert(value == 0x80020500);
        else if (value == 0x80020502) {
            assert(m->ctl == 0x80020504 && m->irq_cleared);
            m->ctl = value;
            return !m->fail_run;
        } else assert(value == 0x80020504);
        m->ctl = value;
    } else if (offset == 0x160) {
        m->selector = value;
    } else if (offset == 0x164) {
        assert(m->ctl == 0x80020504 && m->cleared == 64 + 2048);
        assert(m->selector == 0x01000000 && m->delays == m->words);
        assert(8 + 4 * (m->words + 1) <= m->size);
        const uint8_t *p = m->image + 8 + 4 * m->words++;
        for (unsigned i = 0; i < 4; ++i) assert(p[i] == ((value >> (24 - 8 * i)) & 255));
    } else {
        assert(offset == 0x128 && value == UINT32_MAX);
        assert(m->delays == m->words && 8 + 4 * m->words == m->size);
        m->irq_cleared = true;
    }
    return true;
}

static bool write16(void *ctx, unsigned offset, uint16_t value)
{
    struct model *m = ctx;
    ++m->accesses;
    if (m->table_mode) return record(m, offset, value);
    assert(m->ctl == 0x80020504 && !value);
    unsigned i = m->cleared++;
    if (i < 64) assert(m->selector == 0x20000 + i && offset == 0x164);
    else {
        assert(m->selector == 0x10000 + (i - 64) / 2);
        assert(offset == 0x164 + (i % 2) * 2);
    }
    return true;
}

static bool read32(void *ctx, unsigned offset, uint32_t *value)
{
    struct model *m = ctx;
    ++m->accesses;
    if (offset == 0x120) *value = m->ctl;
    else {
        assert(offset == 0x128 && m->ctl == 0x80020502);
        ++m->polls;
        *value = m->waits >= 2 && !m->no_response ? 1 : 0;
    }
    return true;
}

static bool read16(void *ctx, unsigned offset, uint16_t *value)
{
    struct model *m = ctx;
    ++m->accesses;
    static const uint16_t version[] = {410, 0x870, 0xffff, 0x7c0a};
    assert(m->ctl == 0x80020502 && m->selector >= 0x10000 && m->selector <= 0x10001);
    assert(offset == 0x164 || offset == 0x166);
    *value = version[(m->selector - 0x10000) * 2 + (offset - 0x164) / 2];
    return !(m->fail_read && offset == 0x166);
}

static void delay_us(void *ctx, unsigned us)
{
    struct model *m = ctx;
    if (us == 10) assert(++m->delays == m->words);
    else {
        assert(us == 50000 && m->polls == m->waits + 1);
        ++m->waits;
    }
}

static void startup(const struct nx_d11_io *io, const uint8_t *image, size_t size)
{
    struct model *m = io->context;
    *m = (struct model){.image = image, .size = size};
    assert(nx_d11_start(io, image, size));
    assert(m->ctl == 0x80020502 && m->polls == 4 && m->waits == 2);
    struct nx_d11_version version;
    assert(nx_d11_version(io, &version));
    assert(version.revision == 410 && version.patch == 0x870);
    assert(version.date == 0xffff && version.time == 31754);
    m->fail_read = true;
    version.revision = 42;
    assert(!nx_d11_version(io, &version) && version.revision == 42);
}

static void malformed(const struct nx_d11_io *io)
{
    struct model *m = io->context;
    for (size_t size = 0; size < sizeof ucode; ++size)
        assert(!nx_d11_start(io, ucode, size));
    for (size_t size = 0; size < sizeof table; ++size)
        assert(!nx_d11_initvals(io, table, size));
    uint8_t bad[sizeof table + 1] = {0};
    memcpy(bad, table, sizeof table);
    assert(!nx_d11_initvals(io, bad, sizeof bad));
    bad[15] = 0x67; /* Unaligned second entry. */
    assert(!nx_d11_initvals(io, bad, sizeof table));
    bad[15] = 0x20; /* MACCTL. */
    assert(!nx_d11_initvals(io, bad, sizeof table));
    bad[14] = 0x0f; /* SSB control range. */
    assert(!nx_d11_initvals(io, bad, sizeof table));
    memcpy(bad, ucode, sizeof ucode);
    bad[7] = 4;
    assert(!nx_d11_start(io, bad, 12) && !nx_d11_start(io, bad, sizeof ucode));
    assert(!nx_d11_start(io, ucode, SIZE_MAX) && !nx_d11_initvals(io, ucode, sizeof ucode));
    assert(!m->accesses);
}

static size_t read_asset(const char *file, uint8_t *data, size_t limit)
{
    FILE *f = fopen(file, "rb");
    assert(f);
    size_t n = fread(data, 1, limit, f);
    assert(feof(f) && !ferror(f));
    fclose(f);
    return n;
}

int main(int argc, char **argv)
{
    struct model m = {0};
    const struct nx_d11_io io = {&m, read16, read32, write16, write32, delay_us};
    malformed(&io);
    startup(&io, ucode, sizeof ucode);
    m = (struct model){.image = ucode, .size = sizeof ucode, .no_response = true};
    assert(!nx_d11_start(&io, ucode, sizeof ucode));
    assert(m.polls == 20 && m.waits == 19 && m.ctl == 0x80020504);
    m = (struct model){.image = ucode, .size = sizeof ucode, .fail_run = true};
    assert(!nx_d11_start(&io, ucode, sizeof ucode));
    assert(!m.polls && m.ctl == 0x80020504);
    m = (struct model){.table_mode = true};
    assert(nx_d11_initvals(&io, table, sizeof table) && m.writes == 2);
    assert(m.first_offset == 0x160 && m.first_value == 0x03010004);
    assert(m.last_offset == 0x166 && m.last_value == 0xabcd);
    assert(argc == 1 || argc == 4);
    if (argc == 4) {
        /* Optional actual OpenFWWF 5.2 ucode, base and band assets. */
        uint8_t data[16384];
        size_t size = read_asset(argv[1], data, sizeof data);
        startup(&io, data, size);
        assert(m.words == 2380);
        m.table_mode = true;
        for (int i = 2; i < 4; ++i) {
            size = read_asset(argv[i], data, sizeof data);
            m.writes = 0;
            assert(nx_d11_initvals(&io, data, size));
            assert(m.writes == (i == 2 ? 177u : 31u));
        }
    }
    puts("D11 PSM: memory clear, big-endian upload, suspend, version, initvals and faults OK");
    return 0;
}
