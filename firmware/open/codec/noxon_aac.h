#ifndef OPENNOXON_CODEC_NOXON_AAC_H
#define OPENNOXON_CODEC_NOXON_AAC_H

#include <stdint.h>
#include "decode.h"

/* Up to 2048 samples per channel after SBR reconstruction. */
enum { NOXON_AAC_PCM_CAPACITY = 4096 };

struct noxon_aac {
    void *decoder;
    unsigned errors;
    int core_only, using_sbr, have_previous;
    int16_t previous[2];
};

void noxon_aac_close(struct noxon_aac *aac);
void noxon_aac_use_core(struct noxon_aac *aac);
/* Decode one ADTS frame at most, leaving any subsequent bytes in the input. */
enum noxon_decode_result noxon_aac_decode(struct noxon_aac *aac, const uint8_t *input,
                                          size_t length, int eof, int16_t *pcm,
                                          size_t pcm_capacity, struct noxon_audio_frame *frame);

#endif
