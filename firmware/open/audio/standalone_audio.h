#ifndef OPENNOXON_STANDALONE_AUDIO_H
#define OPENNOXON_STANDALONE_AUDIO_H

#include "pipeline.h"

/* Drain a full decoded PCM queue before returning to the main event loop. */
enum { NX_AUDIO_BLOCK_FRAMES = NX_PCM_CAPACITY };

struct nx_audio_sink {
    void *context;
    /* Configure signed interleaved S16 stereo, initially with silence. */
    int (*start)(void *context, unsigned sample_rate);
    /* Writable frames, zero for backpressure, or a negative device error. */
    int (*writable)(void *context);
    /* Accept all frames and consume or copy them before returning. */
    int (*write)(void *context, const int16_t *samples, unsigned frames);
    /* After EOF: one once the last queued frame has played, zero while
     * draining, or a negative device error. */
    int (*drained)(void *context);
    /* Mute and discard pending output, including after a failed start. */
    void (*stop)(void *context);
    /* If present, write receives raw PCM. Apply this gain at the output. */
    void (*set_gain_q15)(void *context, unsigned gain_q15);
};

struct nx_standalone_audio {
    struct nx_audio pipeline;
    const struct nx_audio_sink *sink;
    int16_t block[NX_AUDIO_BLOCK_FRAMES * NX_PCM_CHANNELS];
    enum nx_audio_status status;
    int sink_started;
    int tone_active;
    unsigned tone_position;
    uint32_t tone_phase;
};

/* All calls run in the event loop. The sink must outlive the audio service. */
void nx_standalone_audio_init(struct nx_standalone_audio *audio, const struct nx_audio_sink *sink);
/* A zero token indicates there is no usable PCM sink. */
uint32_t nx_standalone_audio_open(struct nx_standalone_audio *audio);
/* Start the repeating local alarm tone without opening the MP3 decoder. */
int nx_standalone_audio_open_tone(struct nx_standalone_audio *audio);
size_t nx_standalone_audio_push(struct nx_standalone_audio *audio, uint32_t token,
                                const uint8_t *input, size_t length);
void nx_standalone_audio_eof(struct nx_standalone_audio *audio, uint32_t token);
void nx_standalone_audio_stop(struct nx_standalone_audio *audio);
int nx_standalone_audio_volume(struct nx_standalone_audio *audio, int db, int mute);
enum nx_audio_status nx_standalone_audio_step(struct nx_standalone_audio *audio);

#endif
