#ifndef OPENNOXON_CODEC_DECODE_H
#define OPENNOXON_CODEC_DECODE_H

#include <stddef.h>

enum noxon_decode_result {
    NOXON_DECODE_MORE,
    NOXON_DECODE_PCM,
    NOXON_DECODE_SKIP,
    NOXON_DECODE_END,
    NOXON_DECODE_INVALID
};

struct noxon_audio_frame {
    size_t consumed;
    unsigned samples_per_channel;
    unsigned channels;
    unsigned sample_rate;
    unsigned bitrate_kbps;
};

#endif
