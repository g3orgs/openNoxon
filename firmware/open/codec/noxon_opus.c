#include "noxon_opus.h"
#include <opus.h>
#ifdef NX_BOARD_AUDIO
#include "../standalone/board.h"
#endif
#ifdef NX_BOARD_IR_DIAG
#include "../standalone/board_keys.h"
#endif

void noxon_opus_close(struct noxon_opus *opus)
{
    noxon_ogg_reset(&opus->ogg);
    opus->decoded_frames = 0;
    opus->preskip = 0;
    opus->initialized = false;
}

static bool begin(struct noxon_opus *opus)
{
    /* With mapping family 0, libopus duplicates mono data if stereo is requested. */
    int bytes = opus_decoder_get_size(2);
    if (bytes <= 0 || (size_t)bytes > sizeof opus->decoder.bytes) return false;
    OpusDecoder *decoder = (OpusDecoder *)(void *)opus->decoder.bytes;
    if (opus_decoder_init(decoder, NOXON_OPUS_RATE, 2) != OPUS_OK) return false;
    if (opus->ogg.gain_q8 && opus_decoder_ctl(decoder, OPUS_SET_GAIN(opus->ogg.gain_q8)) != OPUS_OK)
        return false;
    opus->decoded_frames = 0;
    opus->preskip = opus->ogg.preskip;
    opus->initialized = true;
    return true;
}

static enum noxon_decode_result decode_packet(struct noxon_opus *opus,
                                               const struct noxon_ogg_event *packet,
                                               int16_t *pcm, struct noxon_audio_frame *frame)
{
    if (!opus->initialized || !packet->length || packet->length > INT32_MAX)
        return NOXON_DECODE_INVALID;
    OpusDecoder *decoder = (OpusDecoder *)(void *)opus->decoder.bytes;
#ifdef NX_BOARD_IR_DIAG
    enum nx_keys_ir_phase phase = nx_keys_ir_phase_set(NX_KEYS_IR_OPUS);
#endif
    int decoded = opus_decode(decoder, packet->packet, (opus_int32)packet->length, pcm,
                              NOXON_OPUS_PCM_CAPACITY / 2, 0);
#ifdef NX_BOARD_IR_DIAG
    nx_keys_ir_phase_set(phase);
#endif
    if (decoded <= 0) return NOXON_DECODE_INVALID;
    unsigned frames = (unsigned)decoded;
    uint64_t end = opus->decoded_frames + frames;
    /* A finite stream can end with encoder padding. A live mount can start
     * with an absolute granule beyond this local decoded-frame count. */
    if (packet->eos && packet->granule < end && packet->granule >= opus->decoded_frames)
        frames = (unsigned)(packet->granule - opus->decoded_frames);
    opus->decoded_frames = end;

    unsigned skip = opus->preskip < frames ? opus->preskip : frames;
    opus->preskip -= skip;
    frames -= skip;
    if (!frames) return NOXON_DECODE_SKIP;
    if (skip) {
        for (unsigned i = 0; i < frames * 2; ++i) {
#ifdef NX_BOARD_AUDIO
            if (!(i & 255u)) nx_board_service();
#endif
            pcm[i] = pcm[2 * skip + i];
        }
    }
    frame->channels = 2;
    frame->sample_rate = NOXON_OPUS_RATE;
    frame->samples_per_channel = frames;
    return NOXON_DECODE_PCM;
}

enum noxon_decode_result noxon_opus_decode(struct noxon_opus *opus, const uint8_t *input,
                                          size_t length, int eof, int16_t *pcm,
                                          size_t pcm_capacity, struct noxon_audio_frame *frame)
{
    *frame = (struct noxon_audio_frame){0};
    if (!pcm || pcm_capacity < NOXON_OPUS_PCM_CAPACITY) return NOXON_DECODE_INVALID;
    struct noxon_ogg_event event = {0};
    enum noxon_ogg_result result = noxon_ogg_feed(&opus->ogg, input, length, eof, &event);
    frame->consumed = event.consumed;
    switch (result) {
    case NOXON_OGG_MORE:
        return NOXON_DECODE_MORE;
    case NOXON_OGG_HEAD:
        return begin(opus) ? NOXON_DECODE_SKIP : NOXON_DECODE_INVALID;
    case NOXON_OGG_PACKET:
        return decode_packet(opus, &event, pcm, frame);
    case NOXON_OGG_END:
        return NOXON_DECODE_END;
    case NOXON_OGG_INVALID:
        return NOXON_DECODE_INVALID;
    }
    return NOXON_DECODE_INVALID;
}
