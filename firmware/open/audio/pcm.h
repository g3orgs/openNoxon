#ifndef NOXON_PCM_H
#define NOXON_PCM_H

#include <stdbool.h>
#include <stdint.h>

enum { NX_PCM_CAPACITY = 1024, NX_PCM_CHANNELS = 2, NX_PCM_BITS = 16 };
enum { NX_PCM_TONE_MIN_DB = -6, NX_PCM_TONE_MAX_DB = 6 };

struct nx_pcm_tone {
    int bass_db, treble_db;
    int32_t pole[2], history[2][NX_PCM_CHANNELS];
    int32_t mix[3], target[3], step[3];
    unsigned ramp_left;
    bool primed;
};

/* Device-side PCM queue for a single event loop. Producers and the output
 * backend use ordinary thread context. Interrupts can signal work but must
 * not call these functions concurrently. All lengths are stereo frames. */
struct nx_pcm {
    uint32_t generation;
    uint32_t underrun_frames;
    uint32_t underrun_events;
    unsigned sample_rate;
    unsigned read_position;
    unsigned queued;
    unsigned gain_q15;
    struct nx_pcm_tone tone;
    int16_t samples[NX_PCM_CAPACITY][NX_PCM_CHANNELS];
};

void nx_pcm_init(struct nx_pcm *pcm);

/* Begin accepts signed 16-bit stereo at 32000, 44100 or 48000 Hz.
 * The old stream continues if the format is rejected. */
uint32_t nx_pcm_begin(struct nx_pcm *pcm, unsigned sample_rate, unsigned bits, unsigned channels);

/* Discard queued audio and replace the active token. A flush while stopped
 * returns zero. Stop discards queued audio and leaves no active token. */
uint32_t nx_pcm_flush(struct nx_pcm *pcm);
void nx_pcm_stop(struct nx_pcm *pcm);

/* Returns 1 on success. Volume uses negative dB, mute is 0 or 1. */
int nx_pcm_set_volume(struct nx_pcm *pcm, int db, int mute);
/* Independent bass and treble shelves from -6 to +6 dB in whole dB.
 * Settings survive begin, stop and flush. New settings ramp in over 20 ms. */
int nx_pcm_set_tone(struct nx_pcm *pcm, int bass_db, int treble_db);

/* Accept only samples for the active token. A short write leaves the
 * remaining frames with the caller. The buffers may not alias the queue. */
unsigned nx_pcm_write(struct nx_pcm *pcm, uint32_t token, const int16_t *input, unsigned frames);

/* Writes exactly frames of interleaved output for requests up to capacity.
 * Returns the number of frames pulled from the queue. Silence fills the
 * remainder, including the entire output for stale tokens or when stopped.
 * An invalid buffer or count leaves the queue and output untouched. */
unsigned nx_pcm_render(struct nx_pcm *pcm, uint32_t token, int16_t *output, unsigned frames);
/* For a sink that applies the current gain at greater precision. */
unsigned nx_pcm_render_raw(struct nx_pcm *pcm, uint32_t token, int16_t *output, unsigned frames);

#endif
