#include "noxon_aac.h"
#include "faad_heap.h"
#include "neaacdec.h"
#ifdef NX_BOARD_AUDIO
#include "../standalone/board.h"
#endif

enum { ADTS_HEADER = 7, ADTS_FRAME_LIMIT = 4096, ADTS_ERROR_LIMIT = 8 };

void noxon_aac_close(struct noxon_aac *aac)
{
    if (aac->decoder) {
        NeAACDecClose(aac->decoder);
        nx_faad_heap_reset();
    }
    *aac = (struct noxon_aac){0};
}

void noxon_aac_use_core(struct noxon_aac *aac)
{
    aac->core_only = 1;
    aac->using_sbr = 0;
    if (aac->decoder) nx_faad_set_sbr(aac->decoder, 0);
}

static unsigned adts_size(const uint8_t *input)
{
    /* Layer 0, AAC-LC profile, explicit frequency,
     * one raw data block and mono or stereo channel configuration. */
    if (input[0] != 0xff || (input[1] & 0xf6u) != 0xf0u ||
        (input[2] >> 6) != 1 || ((input[2] >> 2) & 15u) > 12 || (input[6] & 3u)) return 0;
    unsigned channels = ((input[2] & 1u) << 2) | (input[3] >> 6);
    if (channels != 1 && channels != 2) return 0;
    unsigned size = ((input[3] & 3u) << 11) | (input[4] << 3) | (input[5] >> 5);
    unsigned header = ADTS_HEADER + ((input[1] & 1u) ? 0u : 2u);
    return size > header && size <= ADTS_FRAME_LIMIT ? size : 0;
}

static int open_decoder(struct noxon_aac *aac, const uint8_t *input, size_t size)
{
    aac->decoder = NeAACDecOpen();
    if (!aac->decoder) {
        nx_faad_heap_reset();
        return 0;
    }
    NeAACDecConfigurationPtr config = NeAACDecGetCurrentConfiguration(aac->decoder);
    config->defObjectType = LC;
    config->outputFormat = FAAD_FMT_16BIT;
    config->dontUpSampleImplicitSBR = 1;
    nx_faad_set_sbr(aac->decoder, !aac->core_only);
    unsigned long rate;
    unsigned char channels;
    if (NeAACDecSetConfiguration(aac->decoder, config) &&
        NeAACDecInit(aac->decoder, (unsigned char *)input, size, &rate, &channels) == 0) return 1;
    noxon_aac_close(aac);
    return 0;
}

/* Preserve the output rate when SBR is too expensive. Interpolate the
 * core in place, keeping the previous sample across frames. */
static void double_rate(struct noxon_aac *aac, int16_t *pcm, unsigned frames, unsigned channels)
{
    int16_t tail[2];
    for (unsigned channel = 0; channel < channels; ++channel)
        tail[channel] = pcm[(frames - 1) * channels + channel];
    for (unsigned i = frames; i > 0; --i) {
#ifdef NX_BOARD_AUDIO
        if (!(i & 63u)) nx_board_service();
#endif
        unsigned input = (i - 1) * channels;
        unsigned output = 2 * input;
        for (unsigned channel = 0; channel < channels; ++channel) {
            int current = pcm[input + channel];
            int previous = i > 1 ? pcm[input - channels + channel] :
                           aac->have_previous ? aac->previous[channel] : current;
            pcm[output + channel] = (int16_t)((previous + current) / 2);
            pcm[output + channels + channel] = (int16_t)current;
        }
    }
    for (unsigned channel = 0; channel < channels; ++channel) aac->previous[channel] = tail[channel];
    aac->have_previous = 1;
}

enum noxon_decode_result noxon_aac_decode(struct noxon_aac *aac, const uint8_t *input,
                                         size_t length, int eof, int16_t *pcm,
                                         size_t pcm_capacity, struct noxon_audio_frame *frame)
{
    *frame = (struct noxon_audio_frame){0};
    if (pcm_capacity < NOXON_AAC_PCM_CAPACITY) return NOXON_DECODE_INVALID;
    if (!length && eof) return NOXON_DECODE_END;

    size_t start = 0;
    unsigned size = 0;
    while (length - start >= ADTS_HEADER && !(size = adts_size(input + start))) {
#ifdef NX_BOARD_AUDIO
        if (!(start & 127u)) nx_board_service();
#endif
        ++start;
    }
    if (start || (eof && !size)) {
        frame->consumed = eof && !size ? length : start;
        return NOXON_DECODE_SKIP;
    }
    if (!size) return NOXON_DECODE_MORE;
    if (length < size) return eof ? NOXON_DECODE_INVALID : NOXON_DECODE_MORE;
    frame->consumed = size;
    if (!aac->decoder && !open_decoder(aac, input, size)) return NOXON_DECODE_INVALID;

    void *output = pcm;
    NeAACDecFrameInfo info = {0};
    NeAACDecDecode2(aac->decoder, &info, (unsigned char *)input, size,
                    &output, pcm_capacity * sizeof(*pcm));
    if (info.error) return ++aac->errors < ADTS_ERROR_LIMIT ? NOXON_DECODE_SKIP : NOXON_DECODE_INVALID;
    aac->errors = 0;
    if (!info.samples) return NOXON_DECODE_SKIP;
    if (output != pcm || info.bytesconsumed != size || info.samples > pcm_capacity ||
        (info.channels != 1 && info.channels != 2) || info.samples % info.channels) {
        return NOXON_DECODE_INVALID;
    }
    frame->channels = info.channels;
    frame->sample_rate = (unsigned)info.samplerate;
    frame->samples_per_channel = (unsigned)(info.samples / info.channels);
    aac->using_sbr = !aac->core_only && info.sbr != 0;
    if (frame->sample_rate == 22050u || frame->sample_rate == 24000u) {
        if (info.samples > pcm_capacity / 2) return NOXON_DECODE_INVALID;
        double_rate(aac, pcm, frame->samples_per_channel, frame->channels);
        frame->sample_rate *= 2;
        frame->samples_per_channel *= 2;
    } else {
        for (unsigned ch = 0; ch < frame->channels; ++ch)
            aac->previous[ch] = pcm[info.samples - frame->channels + ch];
        aac->have_previous = 1;
    }
    return NOXON_DECODE_PCM;
}
