#ifndef OPENNOXON_MP3_H
#define OPENNOXON_MP3_H

#include <stddef.h>
#include <stdint.h>

#ifdef NOXON_MP3_LIBMAD
#include "mad.h"
#else
#include "vendor/minimp3.h"
#endif

/* 1,152 samples per channel, up to 2 channels, interleaved signed PCM. */
#define NOXON_MP3_PCM_CAPACITY 2304u
#define NOXON_MP3_INPUT_LIMIT 16384u
/* Largest supported MPEG-1 Layer III frame at 320 kbit/s / 32 kHz,
 * including the optional padding byte. */
#define NOXON_MP3_FRAME_LIMIT 1441u

enum noxon_mp3_result {
    NOXON_MP3_MORE,
    NOXON_MP3_PCM,
    NOXON_MP3_SKIP,
    NOXON_MP3_END,
    NOXON_MP3_INVALID
};

struct noxon_mp3 {
#ifdef NOXON_MP3_LIBMAD
    struct mad_stream stream;
    struct mad_frame frame;
    struct mad_synth synth;
    unsigned char main_data[MAD_BUFFER_MDLEN];
    mad_fixed_t overlap[2][32][18];
    uint8_t input[NOXON_MP3_FRAME_LIMIT + MAD_BUFFER_GUARD];
#else
    mp3dec_t decoder;
#endif
    unsigned sample_rate;
};

struct noxon_mp3_frame {
    size_t consumed;
    unsigned samples_per_channel;
    unsigned channels;
    unsigned sample_rate;
    unsigned bitrate_kbps;
};

void noxon_mp3_init(struct noxon_mp3 *mp3);

/*
 * Consume zero or more bytes from a buffered HTTP body and produce one
 * MPEG-1 Layer III frame at most. Retain all body bytes after consumed.
 * MORE requests additional bytes. SKIP consumes bytes without PCM.
 * Set end_of_stream only when no further input can arrive. Then the
 * caller can decode a final complete frame and drain trailing bytes.
 * At least NOXON_MP3_PCM_CAPACITY entries are required in pcm.
 */
enum noxon_mp3_result noxon_mp3_decode(struct noxon_mp3 *mp3, const uint8_t *input,
                                       size_t length, int end_of_stream, int16_t *pcm,
                                       size_t pcm_capacity, struct noxon_mp3_frame *frame);

#endif
