#ifndef OPENNOXON_AUDIO_PIPELINE_H
#define OPENNOXON_AUDIO_PIPELINE_H

#include <stddef.h>
#include <stdint.h>

#include "pcm.h"
#include "resample.h"
#include "../codec/noxon_mp3.h"
#ifdef NOXON_AAC
#include "../codec/noxon_aac.h"
#endif
#ifdef NOXON_OPUS
#include "../codec/noxon_opus.h"
#endif

enum { NX_COMPRESSED_CAPACITY = 4096 };

enum nx_audio_status { NX_AUDIO_STOPPED, NX_AUDIO_STARTING, NX_AUDIO_RUNNING,
                       NX_AUDIO_ENDED, NX_AUDIO_ERROR };

enum nx_audio_codec { NX_CODEC_MP3, NX_CODEC_AAC, NX_CODEC_OPUS };

struct nx_audio {
    struct noxon_mp3 decoder;
    struct nx_pcm output;
    struct nx_resample resample;
    uint8_t input[NX_COMPRESSED_CAPACITY];
#ifdef NOXON_AAC
    struct noxon_aac aac;
    unsigned aac_slow_frames;
#endif
#ifdef NOXON_OPUS
    struct noxon_opus opus;
    int16_t decoded[NOXON_OPUS_PCM_CAPACITY];
#elif defined(NOXON_AAC)
    int16_t decoded[NOXON_AAC_PCM_CAPACITY];
#else
    int16_t decoded[NOXON_MP3_PCM_CAPACITY];
#endif
    size_t input_start, input_size;
    unsigned frame_start, frame_size, source_rate;
    uint32_t generation, token, pcm_token;
#if defined(NX_BOARD_AUDIO) && defined(__arm__)
    uint64_t decode_ticks;
    uint32_t decode_peak_ticks, decode_frames;
#endif
    int eof, decoder_ended, awaiting_input;
    enum nx_audio_codec codec;
    enum nx_audio_status status;
};

void nx_audio_init(struct nx_audio *audio);
uint32_t nx_audio_open(struct nx_audio *audio);
void nx_audio_stop(struct nx_audio *audio);
#ifdef NOXON_AAC
/* Select AAC from the final HTTP response before accepting the body. */
void nx_audio_select_aac(struct nx_audio *audio, uint32_t token);
#endif
#ifdef NOXON_OPUS
void nx_audio_select_opus(struct nx_audio *audio, uint32_t token);
#endif
/* Use the returned byte count to preserve backpressure. Input is copied. */
size_t nx_audio_push(struct nx_audio *audio, uint32_t token, const uint8_t *input, size_t size);
void nx_audio_eof(struct nx_audio *audio, uint32_t token);
void nx_audio_pump(struct nx_audio *audio, uint32_t token);
unsigned nx_audio_pull(struct nx_audio *audio, uint32_t token, int16_t *output, unsigned frames);
unsigned nx_audio_pull_raw(struct nx_audio *audio, uint32_t token, int16_t *output, unsigned frames);
int nx_audio_volume(struct nx_audio *audio, int db, int mute);

#endif
