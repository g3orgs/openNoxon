#include "noxon_ogg.h"

#include <string.h>

enum page_stage { PAGE_HEADER, PAGE_LACES, PAGE_BODY };
enum packet_kind { OPUS_HEAD, OPUS_TAGS, OPUS_AUDIO };
enum page_flag { CONTINUED = 1, BOS = 2, EOS = 4 };
enum tag_stage {
    TAG_MAGIC, TAG_VENDOR_LENGTH, TAG_VENDOR, TAG_COUNT,
    TAG_COMMENT_LENGTH, TAG_COMMENT, TAG_PADDING
};
enum { TAG_LIMIT = 65536 };

static uint32_t le32(const uint8_t *input)
{
    return (uint32_t)input[0] | (uint32_t)input[1] << 8 |
           (uint32_t)input[2] << 16 | (uint32_t)input[3] << 24;
}

static uint32_t checksum(uint32_t crc, const uint8_t *input, size_t count)
{
    static const uint32_t table[] = {
        0x00000000u, 0x04c11db7u, 0x09823b6eu, 0x0d4326d9u,
        0x130476dcu, 0x17c56b6bu, 0x1a864db2u, 0x1e475005u,
        0x2608edb8u, 0x22c9f00fu, 0x2f8ad6d6u, 0x2b4bcb61u,
        0x350c9b64u, 0x31cd86d3u, 0x3c8ea00au, 0x384fbdbdu
    };
    while (count--) {
        uint8_t value = *input++;
        crc = (crc << 4) ^ table[(crc >> 28) ^ (value >> 4)];
        crc = (crc << 4) ^ table[(crc >> 28) ^ (value & 15u)];
    }
    return crc;
}

void noxon_ogg_reset(struct noxon_ogg *ogg)
{
    memset(ogg, 0, sizeof(*ogg));
    ogg->first_page = true;
    ogg->first_audio_page = true;
}

static enum noxon_ogg_result fail(struct noxon_ogg *ogg)
{
    ogg->failed = true;
    return NOXON_OGG_INVALID;
}

static bool start_page(struct noxon_ogg *ogg)
{
    const uint8_t *header = ogg->header;
    unsigned flags = header[5];
    if (memcmp(header, "OggS", 4) || header[4] || (flags & ~7u)) return false;
    uint32_t serial = le32(header + 14);
    uint32_t sequence = le32(header + 18);
    ogg->page_granule = le32(header + 6) | (uint64_t)le32(header + 10) << 32;
    if (ogg->first_page) {
        if (flags != BOS || sequence || ogg->page_granule || !header[26]) return false;
        ogg->serial = serial;
        ogg->first_page = false;
    } else {
        bool first_audio = ogg->kind == OPUS_AUDIO && ogg->first_audio_page;
        if (serial != ogg->serial || (flags & BOS) ||
            (!first_audio && sequence != ogg->sequence + 1u)) return false;
        if (first_audio) {
            ogg->first_audio_page = false;
            /* A live server may send the headers followed by a much later
             * audio page. Discard a packet that started before the join. */
            if (sequence != ogg->sequence + 1u)
                ogg->drop = ogg->partial = (flags & CONTINUED) != 0;
        }
        if (ogg->partial != ((flags & CONTINUED) != 0) ||
            (ogg->kind == OPUS_TAGS && (flags & EOS))) return false;
    }
    ogg->sequence = sequence;
    ogg->page_crc = le32(header + 22);
    static const uint8_t zero_crc[4];
    ogg->crc = checksum(checksum(checksum(0, header, 22), zero_crc, 4), header + 26, 1);
    ogg->stage = PAGE_LACES;
    return true;
}

static bool finish_page(struct noxon_ogg *ogg)
{
    /* With bounded streaming storage, prior packets on this page may
     * already have been delivered when its CRC becomes available. */
    if (ogg->crc != ogg->page_crc) return false;
    ogg->ended = (ogg->header[5] & EOS) != 0;
    ogg->stage = PAGE_HEADER;
    ogg->header_used = ogg->laces_used = ogg->lace = 0;
    return true;
}

static bool read_head(struct noxon_ogg *ogg, size_t length)
{
    const uint8_t *head = ogg->packet;
    if (length < 19 || memcmp(head, "OpusHead", 8) ||
        !head[8] || head[8] > 15 || (head[8] == 1 && length != 19) ||
        (head[9] != 1 && head[9] != 2) || head[18]) return false;
    ogg->channels = head[9];
    ogg->preskip = head[10] | (unsigned)head[11] << 8;
    unsigned gain = head[16] | (unsigned)head[17] << 8;
    ogg->gain_q8 = gain < 32768u ? (int)gain : (int)gain - 65536;
    return true;
}

static bool read_tags(struct noxon_ogg *ogg, const uint8_t *input, size_t count)
{
    static const uint8_t magic[] = "OpusTags";
    while (count) {
        if (ogg->tag_stage == TAG_PADDING) return true;
        if (ogg->tag_stage == TAG_VENDOR || ogg->tag_stage == TAG_COMMENT) {
            size_t skip = count < ogg->tag_remaining ? count : ogg->tag_remaining;
            input += skip;
            count -= skip;
            ogg->tag_remaining -= (uint32_t)skip;
            if (ogg->tag_remaining) continue;
            ogg->tag_stage = ogg->tag_stage == TAG_VENDOR ? TAG_COUNT :
                             ogg->tag_count ? TAG_COMMENT_LENGTH : TAG_PADDING;
            continue;
        }
        uint8_t byte = *input++;
        --count;
        if (ogg->tag_stage == TAG_MAGIC) {
            if (byte != magic[ogg->tag_bytes++]) return false;
            if (ogg->tag_bytes == sizeof(magic) - 1) {
                ogg->tag_stage = TAG_VENDOR_LENGTH;
                ogg->tag_bytes = 0;
            }
            continue;
        }
        ogg->tag_value |= (uint32_t)byte << (8 * ogg->tag_bytes++);
        if (ogg->tag_bytes != 4) continue;
        uint32_t value = ogg->tag_value;
        ogg->tag_value = ogg->tag_bytes = 0;
        if (ogg->tag_stage == TAG_COUNT) {
            if (value > TAG_LIMIT / 4) return false;
            ogg->tag_count = value;
            ogg->tag_stage = value ? TAG_COMMENT_LENGTH : TAG_PADDING;
        } else {
            if (value > TAG_LIMIT) return false;
            ogg->tag_remaining = value;
            if (ogg->tag_stage == TAG_VENDOR_LENGTH) {
                ogg->tag_stage = value ? TAG_VENDOR : TAG_COUNT;
            } else {
                --ogg->tag_count;
                ogg->tag_stage = value ? TAG_COMMENT :
                                 ogg->tag_count ? TAG_COMMENT_LENGTH : TAG_PADDING;
            }
        }
    }
    return true;
}

static bool add_segment(struct noxon_ogg *ogg, const uint8_t *input, size_t count)
{
    ogg->crc = checksum(ogg->crc, input, count);
    if (ogg->drop) return true;
    size_t limit = ogg->kind == OPUS_TAGS ? TAG_LIMIT : NOXON_OGG_PACKET_LIMIT;
    if (count > limit - ogg->packet_size) return false;
    if (ogg->kind == OPUS_TAGS) {
        if (!read_tags(ogg, input, count)) return false;
    } else {
        memcpy(ogg->packet + ogg->packet_size, input, count);
    }
    ogg->packet_size += count;
    return true;
}

static enum noxon_ogg_result finish_packet(struct noxon_ogg *ogg, struct noxon_ogg_event *event,
                                           bool page_done)
{
    size_t length = ogg->packet_size;
    ogg->packet_size = 0;
    if (ogg->drop) {
        ogg->drop = false;
        return NOXON_OGG_MORE;
    }
    if (ogg->kind == OPUS_HEAD) {
        if (!page_done || !read_head(ogg, length)) return fail(ogg);
        ogg->kind = OPUS_TAGS;
        return NOXON_OGG_HEAD;
    }
    if (ogg->kind == OPUS_TAGS) {
        if (!page_done || ogg->page_granule || ogg->tag_stage != TAG_PADDING) return fail(ogg);
        ogg->kind = OPUS_AUDIO;
        return NOXON_OGG_MORE;
    }
    if (!length) return fail(ogg);
    event->packet = ogg->packet;
    event->length = length;
    event->eos = page_done && ogg->ended;
    event->granule = event->eos ? ogg->page_granule : 0;
    return NOXON_OGG_PACKET;
}

static size_t available(size_t length, size_t consumed, size_t need)
{
    size_t remaining = length - consumed;
    return need < remaining ? need : remaining;
}

enum noxon_ogg_result noxon_ogg_feed(struct noxon_ogg *ogg, const uint8_t *input, size_t length,
                                    int eof, struct noxon_ogg_event *event)
{
    *event = (struct noxon_ogg_event){0};
    if (ogg->failed) return NOXON_OGG_INVALID;
    for (;;) {
        if (ogg->ended) return event->consumed == length ? NOXON_OGG_END : fail(ogg);
        if (ogg->stage == PAGE_HEADER) {
            size_t count = available(length, event->consumed, sizeof(ogg->header) - ogg->header_used);
            if (!count) break;
            memcpy(ogg->header + ogg->header_used, input + event->consumed, count);
            event->consumed += count;
            ogg->header_used += (unsigned)count;
            if (ogg->header_used < sizeof(ogg->header)) break;
            if (!start_page(ogg)) return fail(ogg);
        }
        unsigned laces = ogg->header[26];
        if (ogg->stage == PAGE_LACES) {
            size_t count = available(length, event->consumed, laces - ogg->laces_used);
            if (count) {
                const uint8_t *bytes = input + event->consumed;
                memcpy(ogg->laces + ogg->laces_used, bytes, count);
                ogg->crc = checksum(ogg->crc, bytes, count);
                ogg->laces_used += (unsigned)count;
                event->consumed += count;
            }
            if (ogg->laces_used < laces) break;
            if (ogg->header[5] & EOS) {
                if (ogg->page_granule > INT64_MAX || (laces && ogg->laces[laces - 1] == 255))
                    return fail(ogg);
            }
            if (!laces) {
                if (ogg->kind != OPUS_AUDIO || ogg->partial || !finish_page(ogg)) return fail(ogg);
                continue;
            }
            if (ogg->kind == OPUS_HEAD && ogg->laces[laces - 1] == 255) return fail(ogg);
            ogg->stage = PAGE_BODY;
        }
        unsigned lace = ogg->laces[ogg->lace];
        size_t count = available(length, event->consumed, lace - ogg->segment_used);
        if (count) {
            const uint8_t *bytes = input + event->consumed;
            event->consumed += count;
            if (!add_segment(ogg, bytes, count)) return fail(ogg);
            ogg->segment_used += (unsigned)count;
        }
        if (ogg->segment_used < lace) break;
        ogg->segment_used = 0;
        ogg->partial = lace == 255;
        bool page_done = ++ogg->lace == laces;
        if (page_done && !finish_page(ogg)) return fail(ogg);
        if (!ogg->partial) {
            enum noxon_ogg_result result = finish_packet(ogg, event, page_done);
            if (result != NOXON_OGG_MORE) return result;
        }
    }
    if (!eof) return NOXON_OGG_MORE;
    if (ogg->kind != OPUS_AUDIO || ogg->stage != PAGE_HEADER || ogg->header_used || ogg->partial)
        return fail(ogg);
    ogg->ended = true;
    return NOXON_OGG_END;
}
