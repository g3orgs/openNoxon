#ifndef OPENNOXON_AUDIO_RESAMPLE_H
#define OPENNOXON_AUDIO_RESAMPLE_H

#include <stdint.h>

enum { NX_RESAMPLE_TAPS = 24 };

struct nx_resample {
    _Alignas(uint32_t) int16_t history[NX_RESAMPLE_TAPS * 4];
    unsigned phase, newest;
    int primed;
};

void nx_resample_reset(struct nx_resample *resample);
/* Convert 48 kHz stereo to 44.1 kHz in place, preserving phase across calls. */
unsigned nx_resample_down(struct nx_resample *resample, int16_t *pcm, unsigned frames);

#endif
