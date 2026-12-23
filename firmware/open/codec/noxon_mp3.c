#include "noxon_mp3.h"
#include <string.h>
#ifdef NX_BOARD_AUDIO
#include "../standalone/board.h"
#endif

#ifndef NOXON_MP3_LIBMAD
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#include "vendor/minimp3.h"
#endif

struct mp3_header {
    unsigned bytes;
    unsigned sample_rate;
};

void noxon_mp3_init(struct noxon_mp3 *mp3)
{
#ifdef NOXON_MP3_LIBMAD
    mad_stream_init(&mp3->stream);
    mad_frame_init(&mp3->frame);
    mad_synth_init(&mp3->synth);
    mp3->stream.main_data = &mp3->main_data;
    mp3->frame.overlap = &mp3->overlap;
    mad_frame_mute(&mp3->frame);
#else
    memset(&mp3->decoder, 0, sizeof(mp3->decoder));
    mp3dec_init(&mp3->decoder);
#endif
    mp3->sample_rate = 0;
}

static int parse_header(const uint8_t *header, struct mp3_header *parsed)
{
    static const unsigned rates[] = {44100, 48000, 32000};
    static const unsigned bitrates[] = {
        0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320
    };
    unsigned bitrate = header[2] >> 4;
    unsigned sample = (header[2] >> 2) & 3u;
    /* MPEG-1, Layer III, non-free-format and defined sampling frequency. */
    if (header[0] != 0xff || (header[1] & 0xfeu) != 0xfau ||
        !bitrate || bitrate == 15u || sample == 3u || (header[3] & 3u) == 2u)
        return 0;
    parsed->sample_rate = rates[sample];
    parsed->bytes = 144000u * bitrates[bitrate] / parsed->sample_rate
        + ((header[2] >> 1) & 1u);
    return 1;
}

static enum noxon_decode_result skip(struct noxon_audio_frame *frame, size_t count)
{
    frame->consumed = count;
    return count ? NOXON_DECODE_SKIP : NOXON_DECODE_MORE;
}

#ifdef NOXON_MP3_LIBMAD

static int16_t signed_pcm(mad_fixed_t sample)
{
    enum { SHIFT = MAD_F_FRACBITS + 1 - 16, ROUND = 1 << (SHIFT - 1) };
    if (sample >= MAD_F_ONE - ROUND) return INT16_MAX;
    if (sample <= -MAD_F_ONE) return INT16_MIN;
    return (int16_t)((sample + ROUND) >> SHIFT);
}

static enum noxon_decode_result decode_aligned(struct noxon_mp3 *mp3,
                                           const uint8_t *input, size_t length,
                                           int end_of_stream, struct mp3_header header,
                                           int16_t *pcm, struct noxon_audio_frame *frame)
{
    size_t size = header.bytes + MAD_BUFFER_GUARD;
    /* Libmad looks ahead into the next header and side information to
     * maintain its bit reservoir. Its final frame instead needs 8 zeros. */
    if (size <= length) {
        memcpy(mp3->input, input, size);
    } else {
        if (!end_of_stream) return NOXON_DECODE_MORE;
        memcpy(mp3->input, input, header.bytes);
        memset(mp3->input + header.bytes, 0, MAD_BUFFER_GUARD);
    }

    mad_stream_buffer(&mp3->stream, mp3->input, size);
    frame->consumed = header.bytes;
    mp3->sample_rate = header.sample_rate;
    if (mad_frame_decode(&mp3->frame, &mp3->stream)) return NOXON_DECODE_SKIP;
    if (mp3->stream.next_frame != mp3->input + header.bytes ||
        mp3->frame.header.layer != MAD_LAYER_III ||
        mp3->frame.header.samplerate != header.sample_rate) {
        noxon_mp3_init(mp3);
        return NOXON_DECODE_SKIP;
    }

    mad_synth_frame(&mp3->synth, &mp3->frame);
    const struct mad_pcm *output = &mp3->synth.pcm;
    if (output->length != 1152 || (output->channels != 1 && output->channels != 2))
        return NOXON_DECODE_SKIP;
    /* The last synthesis callback precedes all 1152 frames of PCM.
     * Keep feeding the short AV FIFO during conversion as well. */
    const unsigned channels = output->channels;
    for (unsigned i = 0; i < 1152; ++i) {
#ifdef NX_BOARD_AUDIO
        if (!(i & 63u)) nx_board_service();
#endif
        *pcm++ = signed_pcm(output->samples[0][i]);
        if (channels == 2) *pcm++ = signed_pcm(output->samples[1][i]);
    }
    frame->samples_per_channel = output->length;
    frame->channels = output->channels;
    frame->sample_rate = output->samplerate;
    frame->bitrate_kbps = mp3->frame.header.bitrate / 1000;
    return NOXON_DECODE_PCM;
}

#else

static enum noxon_decode_result decode_aligned(struct noxon_mp3 *mp3,
                                           const uint8_t *input, size_t length,
                                           int end_of_stream, struct mp3_header header,
                                           int16_t *pcm, struct noxon_audio_frame *frame)
{
    (void)length;
    (void)end_of_stream;
    mp3dec_frame_info_t info = {0};
    int samples = mp3dec_decode_frame(&mp3->decoder, input, (int)header.bytes, pcm, &info);
    frame->consumed = header.bytes;
    if (info.frame_bytes != (int)header.bytes || info.frame_offset ||
        info.layer != 3 || info.hz != (int)header.sample_rate ||
        (info.channels != 1 && info.channels != 2)) {
        noxon_mp3_init(mp3);
        return NOXON_DECODE_SKIP;
    }

    mp3->sample_rate = header.sample_rate;
    if (samples != 1152)
        return NOXON_DECODE_SKIP;
    frame->samples_per_channel = (unsigned)samples;
    frame->channels = (unsigned)info.channels;
    frame->sample_rate = (unsigned)info.hz;
    frame->bitrate_kbps = (unsigned)info.bitrate_kbps;
    return NOXON_DECODE_PCM;
}

#endif

enum noxon_decode_result noxon_mp3_decode(struct noxon_mp3 *mp3, const uint8_t *input,
                                       size_t length, int end_of_stream, int16_t *pcm,
                                       size_t pcm_capacity, struct noxon_audio_frame *frame)
{
    if (!frame)
        return NOXON_DECODE_INVALID;
    *frame = (struct noxon_audio_frame){0};
    if (!mp3 || (!input && length) || !pcm || pcm_capacity < NOXON_MP3_PCM_CAPACITY ||
        length > NOXON_MP3_INPUT_LIMIT)
        return NOXON_DECODE_INVALID;
    if (!length && end_of_stream)
        return NOXON_DECODE_END;
    if (length < 4)
        return end_of_stream ? skip(frame, length) : NOXON_DECODE_MORE;

    struct mp3_header first, next;
    if (mp3->sample_rate) {
        if (parse_header(input, &first) && first.sample_rate == mp3->sample_rate) {
            if (length < first.bytes)
                return end_of_stream ? skip(frame, length) : NOXON_DECODE_MORE;
            return decode_aligned(mp3, input, length, end_of_stream, first, pcm, frame);
        }
        noxon_mp3_init(mp3);
    }

    for (size_t offset = 0; offset <= length - 4; ++offset) {
#ifdef NX_BOARD_AUDIO
        if (!(offset & 127u)) nx_board_service();
#endif
        if (!parse_header(input + offset, &first))
            continue;
        size_t remaining = length - offset;
        if (remaining < first.bytes + 4u) {
            if (!end_of_stream)
                return skip(frame, offset);
            if (remaining != first.bytes)
                continue;
        } else if (!parse_header(input + offset + first.bytes, &next) ||
                   next.sample_rate != first.sample_rate) {
            continue;
        }
        if (offset)
            return skip(frame, offset);
        return decode_aligned(mp3, input, length, end_of_stream, first, pcm, frame);
    }
    return skip(frame, end_of_stream ? length : length - 3);
}
