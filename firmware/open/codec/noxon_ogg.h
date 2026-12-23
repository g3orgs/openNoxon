#ifndef OPENNOXON_CODEC_NOXON_OGG_H
#define OPENNOXON_CODEC_NOXON_OGG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { NOXON_OGG_PACKET_LIMIT = 8192, NOXON_OGG_HEADER_BYTES = 27 };

enum noxon_ogg_result {
    NOXON_OGG_MORE, NOXON_OGG_HEAD, NOXON_OGG_PACKET, NOXON_OGG_END, NOXON_OGG_INVALID
};

struct noxon_ogg_event {
    size_t consumed;
    const uint8_t *packet;
    size_t length;
    /* Valid on the final packet that completes on an EOS page. */
    bool eos;
    uint64_t granule;
};

struct noxon_ogg {
    /* Valid once NOXON_OGG_HEAD is returned. */
    unsigned channels, preskip;
    int gain_q8;

    uint8_t header[NOXON_OGG_HEADER_BYTES], laces[255], packet[NOXON_OGG_PACKET_LIMIT];
    uint64_t page_granule;
    uint32_t serial, sequence, page_crc, crc;
    uint32_t tag_value, tag_remaining, tag_count;
    size_t packet_size;
    unsigned stage, kind, header_used, laces_used, lace, segment_used;
    unsigned tag_stage, tag_bytes;
    bool first_page, first_audio_page, partial, drop, ended, failed;
};

void noxon_ogg_reset(struct noxon_ogg *ogg);
/* HEAD and PACKET each return one event. The packet view is valid until the
 * next call. MORE consumes the entire offered fragment. Pass eof when no
 * more bytes can arrive. An incomplete frame or page at EOF is INVALID. */
enum noxon_ogg_result noxon_ogg_feed(struct noxon_ogg *ogg, const uint8_t *input, size_t length,
                                    int eof, struct noxon_ogg_event *event);

#endif
