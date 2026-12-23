#include "noxon_ogg.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { PAGE_BODY_BYTES = 4320, LIVE_SEQUENCE = 2182932, SERIAL = 0xfe98543u };
static const uint8_t head[] = {
    'O', 'p', 'u', 's', 'H', 'e', 'a', 'd', 1, 2, 0x38, 1, 0x80, 0xbb, 0, 0, 0, 0xff, 0
};
static const uint8_t tags[] = {
    'O', 'p', 'u', 's', 'T', 'a', 'g', 's', 0, 0, 0, 0, 0, 0, 0, 0
};

struct fixture {
    uint8_t data[24000];
    size_t size;
};

static void put32(uint8_t *dst, uint32_t value)
{
    for (unsigned byte = 0; byte < 4; ++byte) {
        dst[byte] = (uint8_t)value;
        value >>= 8;
    }
}

static void put_crc(uint8_t *page, size_t size)
{
    uint32_t crc = 0;
    for (size_t byte = 0; byte < size; ++byte) {
        crc ^= (uint32_t)page[byte] << 24;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc << 1) ^ ((crc & 0x80000000u) ? 0x04c11db7u : 0);
    }
    put32(page + 22, crc);
}

static void page(struct fixture *f, unsigned flags, uint32_t sequence, uint64_t granule,
                 const uint8_t *laces, size_t count, const uint8_t *body)
{
    size_t bytes = 0;
    for (size_t i = 0; i < count; ++i) bytes += laces[i];
    size_t page_size = 27 + count + bytes;
    assert(count <= 255 && page_size <= sizeof(f->data) - f->size);
    uint8_t *dst = f->data + f->size;
    memset(dst, 0, 27);
    memcpy(dst, "OggS", 4);
    dst[5] = (uint8_t)flags;
    put32(dst + 6, (uint32_t)granule);
    put32(dst + 10, (uint32_t)(granule >> 32));
    put32(dst + 14, SERIAL);
    put32(dst + 18, sequence);
    dst[26] = (uint8_t)count;
    memcpy(dst + 27, laces, count);
    memcpy(dst + 27 + count, body, bytes);
    put_crc(dst, page_size);
    f->size += page_size;
}

static void headers(struct fixture *f)
{
    const uint8_t id_lace = sizeof head, tag_lace = sizeof tags;
    page(f, 2, 0, 0, &id_lace, 1, head);
    page(f, 0, 1, 0, &tag_lace, 1, tags);
}

typedef void (*packet_check)(const struct noxon_ogg_event *event, unsigned index);

static unsigned parse(const struct fixture *f, size_t chunk, bool valid,
                      packet_check check)
{
    struct noxon_ogg ogg;
    noxon_ogg_reset(&ogg);
    size_t offset = 0;
    unsigned packets = 0, heads = 0;
    for (;;) {
        size_t count = f->size - offset;
        if (count > chunk) count = chunk;
        struct noxon_ogg_event event;
        enum noxon_ogg_result result = noxon_ogg_feed(&ogg, f->data + offset, count,
                                                      offset + count == f->size, &event);
        assert(event.consumed <= count);
        offset += event.consumed;
        switch (result) {
        case NOXON_OGG_HEAD:
            assert(++heads == 1 && packets == 0);
            assert(ogg.channels == 2 && ogg.preskip == 312 && ogg.gain_q8 == -256);
            break;
        case NOXON_OGG_PACKET:
            assert(heads == 1 && event.length);
            if (check) check(&event, packets);
            ++packets;
            break;
        case NOXON_OGG_MORE:
            assert(event.consumed == count && offset < f->size);
            break;
        case NOXON_OGG_END:
            assert(valid && offset == f->size && heads == 1);
            return packets;
        case NOXON_OGG_INVALID:
            assert(!valid);
            return packets;
        }
    }
}

static void long_packet(const struct noxon_ogg_event *event, unsigned index)
{
    assert(event->length == 480);
    for (size_t i = 0; i < event->length; ++i)
        assert(event->packet[i] == (uint8_t)(index * 7 + i));
    assert(event->eos == (index == 17));
    if (event->eos) assert(event->granule == UINT64_C(56581638299));
}

static void long_pages(void)
{
    struct fixture f = {0};
    headers(&f);
    uint8_t laces[18], audio[PAGE_BODY_BYTES];
    for (unsigned p = 0; p < 2; ++p) {
        for (unsigned packet = 0; packet < 9; ++packet) {
            laces[2 * packet] = 255;
            laces[2 * packet + 1] = 225;
            for (size_t i = 0; i < 480; ++i)
                audio[packet * 480 + i] = (uint8_t)((p * 9 + packet) * 7 + i);
        }
        page(&f, p ? 4 : 0, LIVE_SEQUENCE + p,
             p ? UINT64_C(56581638299) : UINT64_C(56581612759), laces, sizeof laces, audio);
    }
    const size_t chunks[] = {1, 7, 27, 28, 255, 4096, 10000};
    for (size_t i = 0; i < sizeof(chunks) / sizeof(*chunks); ++i)
        assert(parse(&f, chunks[i], true, long_packet) == 18);

    --f.size; /* A cut body must not silently turn into clean EOF. */
    assert(parse(&f, 4096, false, NULL) == 17);
}

static void spanning_packet(const struct noxon_ogg_event *event, unsigned index)
{
    if (index == 0) {
        assert(event->length == 258 && !event->eos);
        assert(event->packet[0] == 0x31 && event->packet[254] == 0x31);
        assert(event->packet[255] == 6 && event->packet[257] == 8);
    } else {
        assert(index == 1 && event->length == 2 && event->packet[0] == 9 && event->packet[1] == 10);
        assert(event->eos && event->granule == 2160);
    }
}

static void continuations(void)
{
    struct fixture f = {0};
    headers(&f);
    const uint8_t incomplete[] = {255};
    uint8_t body[255];
    memset(body, 0x31, sizeof body);
    page(&f, 0, 2, UINT64_MAX, incomplete, 1, body);
    const uint8_t first_lace = 3, ending[] = {6, 7, 8};
    page(&f, 1, 3, 1080, &first_lace, 1, ending);
    const uint8_t second_lace = 2, second[] = {9, 10};
    page(&f, 4, 4, 2160, &second_lace, 1, second);
    assert(parse(&f, 1, true, spanning_packet) == 2);

    /* A live join can skip a packet continued into the first audio page. */
    f = (struct fixture){0};
    headers(&f);
    page(&f, 1, LIVE_SEQUENCE, UINT64_MAX, incomplete, 1, body);
    const uint8_t next_laces[] = {3, 2}, next[] = {6, 7, 8, 9, 10};
    page(&f, 5, LIVE_SEQUENCE + 1, 2160, next_laces, 2, next);
    assert(parse(&f, 31, true, NULL) == 1);

    /* Once joined, an incomplete packet requires a continuation page. */
    f = (struct fixture){0};
    headers(&f);
    page(&f, 0, 2, UINT64_MAX, incomplete, 1, body);
    page(&f, 4, 3, 2160, next_laces, 2, next);
    assert(parse(&f, 4096, false, NULL) == 0);

    f.size = 0;
    headers(&f);
    page(&f, 5, 2, 2160, next_laces, 2, next);
    assert(parse(&f, 4096, false, NULL) == 0);
}

static void metadata(void)
{
    struct fixture f = {0};
    const uint8_t id_lace = sizeof head;
    page(&f, 2, 0, 0, &id_lace, 1, head);
    uint8_t large[9000] = {0};
    memcpy(large, tags, 8);
    put32(large + 8, sizeof large - sizeof tags - 15);
    size_t count_offset = sizeof large - 19;
    put32(large + count_offset, 2);
    put32(large + count_offset + 4, 3);
    memcpy(large + count_offset + 8, "a=b", 3);
    put32(large + count_offset + 11, 0);
    uint8_t laces[20];
    memset(laces, 255, sizeof laces);
    page(&f, 0, 1, UINT64_MAX, laces, sizeof laces, large);
    size_t left = sizeof large - sizeof(laces) * 255;
    size_t last = left / 255;
    laces[last] = (uint8_t)(left % 255);
    page(&f, 1, 2, 0, laces, last + 1, large + sizeof(laces) * 255);
    const uint8_t audio_lace = 2, audio[] = {0x78, 42};
    page(&f, 4, 3, 960, &audio_lace, 1, audio);
    assert(parse(&f, 1, true, NULL) == 1);
    assert(parse(&f, 4096, true, NULL) == 1);
}

static void invalid(void)
{
    struct fixture f = {0};
    const uint8_t id_lace = sizeof head, tag_lace = sizeof tags, audio_lace = 1;
    uint8_t bad_head[sizeof head], short_tags[sizeof tags], audio = 0x78;
    memcpy(bad_head, head, sizeof head);
    bad_head[18] = 1;
    page(&f, 2, 0, 0, &id_lace, 1, bad_head);
    assert(parse(&f, 1, false, NULL) == 0);

    f.size = 0;
    page(&f, 2, 0, 0, &id_lace, 1, head);
    memcpy(short_tags, tags, sizeof tags);
    short_tags[12] = 1; /* Declares a comment but never supplies its length. */
    page(&f, 0, 1, 0, &tag_lace, 1, short_tags);
    assert(parse(&f, 3, false, NULL) == 0);

    f.size = 0;
    headers(&f);
    page(&f, 0, LIVE_SEQUENCE, 960, &audio_lace, 1, &audio);
    page(&f, 4, LIVE_SEQUENCE + 2, 1920, &audio_lace, 1, &audio);
    assert(parse(&f, 4096, false, NULL) == 1);

    f.size = 0;
    headers(&f);
    page(&f, 4, 2, 960, &audio_lace, 1, &audio);
    f.data[f.size - 1] ^= 0x80; /* CRC must catch a corrupt single-packet page. */
    assert(parse(&f, 4096, false, NULL) == 0);

    f.size = 0;
    headers(&f);
    uint8_t oversized[8415] = {0};
    uint8_t laces[34];
    memset(laces, 255, sizeof laces);
    laces[33] = 0;
    page(&f, 4, 2, 960, laces, sizeof laces, oversized);
    assert(parse(&f, 4096, false, NULL) == 0);
}

static void compatible_head(void)
{
    struct fixture f = {0};
    uint8_t extended[20] = {0};
    memcpy(extended, head, sizeof head);
    extended[8] = 2;
    extended[9] = 1;
    const uint8_t lace = sizeof extended;
    page(&f, 2, 0, 0, &lace, 1, extended);
    struct noxon_ogg ogg;
    struct noxon_ogg_event event;
    noxon_ogg_reset(&ogg);
    assert(noxon_ogg_feed(&ogg, f.data, f.size, 0, &event) == NOXON_OGG_HEAD);
    assert(ogg.channels == 1 && ogg.preskip == 312 && ogg.gain_q8 == -256);
}

int main(void)
{
    long_pages();
    continuations();
    metadata();
    invalid();
    compatible_head();
    puts("Ogg Opus: fragmented headers and laces, long pages, live joins, metadata, bounds and CRC passed");
    return 0;
}
