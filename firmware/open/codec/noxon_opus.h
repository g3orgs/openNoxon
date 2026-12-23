#ifndef OPENNOXON_CODEC_NOXON_OPUS_H
#define OPENNOXON_CODEC_NOXON_OPUS_H

#include <stdbool.h>
#include <stdint.h>

#include "decode.h"
#include "noxon_ogg.h"

enum { NOXON_OPUS_RATE = 48000, NOXON_OPUS_PCM_CAPACITY = 11520 };

struct noxon_opus {
    struct noxon_ogg ogg;
    union {
        uint64_t align;
        uint8_t bytes[28 * 1024];
    } decoder;
    uint64_t decoded_frames;
    unsigned preskip;
    bool initialized;
};

/* Ready the decoder for another Ogg stream. No allocation or free is needed. */
void noxon_opus_close(struct noxon_opus *opus);

/* Incremental Ogg Opus decoder. PCM is interleaved stereo, at 48 kHz.
 * Capacity is counted in int16_t samples, at least NOXON_OPUS_PCM_CAPACITY. */
enum noxon_decode_result noxon_opus_decode(struct noxon_opus *opus, const uint8_t *input,
                                          size_t length, int eof, int16_t *pcm,
                                          size_t pcm_capacity, struct noxon_audio_frame *frame);

#endif
