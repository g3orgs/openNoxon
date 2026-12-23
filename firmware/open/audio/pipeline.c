#include "pipeline.h"
#ifdef NX_BOARD_AUDIO
#include "../standalone/board.h"
#endif

static void discard(struct nx_audio *audio) {
#ifdef NOXON_AAC
    noxon_aac_close(&audio->aac);
#endif
#ifdef NOXON_OPUS
    noxon_opus_close(&audio->opus);
#endif
    audio->input_start = 0;
    audio->input_size = 0;
    audio->frame_start = 0;
    audio->frame_size = 0;
    audio->eof = 0;
    audio->decoder_ended = 0;
    audio->awaiting_input = 0;
    audio->pcm_token = 0;
    audio->source_rate = 0;
    audio->codec = NX_CODEC_MP3;
    nx_resample_reset(&audio->resample);
    nx_pcm_stop(&audio->output);
}

#if defined(NX_BOARD_AUDIO) && defined(__arm__)
static void reset_decode_metrics(struct nx_audio *audio)
{
    audio->decode_ticks = 0;
    audio->decode_peak_ticks = 0;
    audio->decode_frames = 0;
}
#endif

void nx_audio_init(struct nx_audio *audio) {
    audio->generation = 0;
    audio->token = 0;
#ifdef NOXON_AAC
    audio->aac = (struct noxon_aac){0};
#endif
    nx_pcm_init(&audio->output);
#if defined(NX_BOARD_AUDIO) && defined(__arm__)
    reset_decode_metrics(audio);
#endif
    nx_audio_stop(audio);
}

uint32_t nx_audio_open(struct nx_audio *audio) {
    discard(audio);
#ifdef NOXON_AAC
    audio->aac_slow_frames = 0;
#endif
#if defined(NX_BOARD_AUDIO) && defined(__arm__)
    reset_decode_metrics(audio);
#endif
    if (++audio->generation == 0) ++audio->generation;
    audio->token = audio->generation;
    audio->status = NX_AUDIO_STARTING;
    noxon_mp3_init(&audio->decoder);
    return audio->token;
}

void nx_audio_stop(struct nx_audio *audio) {
    discard(audio);
    audio->token = 0;
    audio->status = NX_AUDIO_STOPPED;
}

static int current(const struct nx_audio *audio, uint32_t token) {
    return token && token == audio->token && audio->status != NX_AUDIO_ERROR &&
           audio->status != NX_AUDIO_ENDED;
}

#ifdef NOXON_AAC
void nx_audio_select_aac(struct nx_audio *audio, uint32_t token) {
    if (current(audio, token) && !audio->input_size && !audio->pcm_token) audio->codec = NX_CODEC_AAC;
}
#endif
#ifdef NOXON_OPUS
void nx_audio_select_opus(struct nx_audio *audio, uint32_t token) {
    if (current(audio, token) && !audio->input_size && !audio->pcm_token) audio->codec = NX_CODEC_OPUS;
}
#endif

/* During compaction the destination precedes the source and overlaps it.
 * The board service consumes the separate hardware queue only. */
static void copy_forward(uint8_t *dest, const uint8_t *src, size_t count) {
    for (size_t i = 0; i < count; ++i) {
#ifdef NX_BOARD_AUDIO
        if (!(i & 255u)) nx_board_service();
#endif
        dest[i] = src[i];
    }
}

size_t nx_audio_push(struct nx_audio *audio, uint32_t token, const uint8_t *input, size_t size) {
    if (!current(audio, token) || !input || audio->eof) return 0;
    size_t capacity = NX_COMPRESSED_CAPACITY - audio->input_size;
    if (size > capacity) size = capacity;
    size_t end = audio->input_start + audio->input_size;
    if (size > NX_COMPRESSED_CAPACITY - end) {
        copy_forward(audio->input, audio->input + audio->input_start, audio->input_size);
        audio->input_start = 0;
        end = audio->input_size;
    }
    copy_forward(audio->input + end, input, size);
    audio->input_size += size;
    if (size) audio->awaiting_input = 0;
    return size;
}

void nx_audio_eof(struct nx_audio *audio, uint32_t token) {
    if (current(audio, token)) audio->eof = 1;
}

static void fail(struct nx_audio *audio) {
    discard(audio);
    audio->status = NX_AUDIO_ERROR;
}

static int set_format(struct nx_audio *audio, const struct noxon_audio_frame *frame) {
    if (frame->channels != 1 && frame->channels != 2) return 0;
    unsigned frames = frame->samples_per_channel;
    if (frames > sizeof audio->decoded / sizeof audio->decoded[0] / 2) return 0;
    if (!audio->pcm_token) {
        audio->source_rate = frame->sample_rate;
        unsigned rate = frame->sample_rate == 48000u ? 44100u : frame->sample_rate;
        audio->pcm_token = nx_pcm_begin(&audio->output, rate, 16, 2);
    } else if (frame->sample_rate != audio->source_rate) {
        return 0;
    }
    if (!audio->pcm_token) return 0;
    if (frame->channels == 1) {
        for (unsigned i = frames; i > 0; --i) {
#ifdef NX_BOARD_AUDIO
            if (!(i & 63u)) nx_board_service();
#endif
            int16_t sample = audio->decoded[i - 1];
            audio->decoded[2 * (i - 1)] = sample;
            audio->decoded[2 * (i - 1) + 1] = sample;
        }
    }
    audio->frame_start = 0;
    audio->frame_size = frame->sample_rate == 48000u ?
                        nx_resample_down(&audio->resample, audio->decoded, frames) : frames;
    return 1;
}

static enum noxon_decode_result decode_frame(struct nx_audio *audio, struct noxon_audio_frame *frame) {
    const uint8_t *input = audio->input + audio->input_start;
    size_t pcm_capacity = sizeof audio->decoded / sizeof audio->decoded[0];
#ifdef NOXON_AAC
    if (audio->codec == NX_CODEC_AAC)
        return noxon_aac_decode(&audio->aac, input, audio->input_size, audio->eof,
                                 audio->decoded, pcm_capacity, frame);
#endif
#ifdef NOXON_OPUS
    if (audio->codec == NX_CODEC_OPUS)
        return noxon_opus_decode(&audio->opus, input, audio->input_size, audio->eof,
                                 audio->decoded, pcm_capacity, frame);
#endif
    return noxon_mp3_decode(&audio->decoder, input, audio->input_size, audio->eof,
                            audio->decoded, pcm_capacity, frame);
}

void nx_audio_pump(struct nx_audio *audio, uint32_t token) {
    if (!current(audio, token) || audio->decoder_ended) return;
    /* Bound work in the event loop, even if a bad stream keeps losing sync. */
    for (unsigned step = 0; step < 4; ++step) {
        if (audio->frame_size) {
            unsigned moved = nx_pcm_write(&audio->output, audio->pcm_token,
                                          audio->decoded + 2 * audio->frame_start, audio->frame_size);
            audio->frame_start += moved;
            audio->frame_size -= moved;
            if (moved) audio->status = NX_AUDIO_RUNNING;
        }
        if (audio->frame_size || audio->output.queued == NX_PCM_CAPACITY) return;
        struct noxon_audio_frame frame;
#if defined(NX_BOARD_AUDIO) && defined(__arm__)
        static const volatile uint32_t *const ticks = (const volatile uint32_t *)UINT32_C(0xffff0230);
        uint32_t decode_start = *ticks;
#endif
        enum noxon_decode_result result = decode_frame(audio, &frame);
        audio->input_start += frame.consumed;
        audio->input_size -= frame.consumed;
        if (!audio->input_size) audio->input_start = 0;
        switch (result) {
        case NOXON_DECODE_MORE:
            audio->awaiting_input = 1;
            return;
        case NOXON_DECODE_END:
            audio->decoder_ended = 1;
            if (!audio->output.queued) audio->status = NX_AUDIO_ENDED;
            return;
        case NOXON_DECODE_PCM:
            if (!set_format(audio, &frame)) {
                fail(audio);
                return;
            }
#if defined(NX_BOARD_AUDIO) && defined(__arm__)
        {
            uint32_t duration = *ticks - decode_start;
            audio->decode_ticks += duration;
            if (duration > audio->decode_peak_ticks) audio->decode_peak_ticks = duration;
            ++audio->decode_frames;
#ifdef NOXON_AAC
            /* A 2048-frame SBR block lasts 46.4 ms. Leave time for TLS,
             * input and the audio DMA on the 74.96 MHz system timer. */
            if (audio->codec == NX_CODEC_AAC && audio->aac.using_sbr) {
                if (duration < 2800000u) audio->aac_slow_frames = 0;
                else if (++audio->aac_slow_frames >= 3) {
                    noxon_aac_use_core(&audio->aac);
                    nx_board_log("AAC SBR exceeds decode budget; using AAC core\r\n");
                }
            }
#endif
        }
#endif
            break;
        case NOXON_DECODE_SKIP:
            break;
        case NOXON_DECODE_INVALID:
            fail(audio);
            return;
        }
    }
}

static unsigned pull(struct nx_audio *audio, uint32_t token, int16_t *output, unsigned frames,
                     int raw) {
    uint32_t pcm_token = current(audio, token) ? audio->pcm_token : 0;
    unsigned used = raw ? nx_pcm_render_raw(&audio->output, pcm_token, output, frames) :
                          nx_pcm_render(&audio->output, pcm_token, output, frames);
    if (current(audio, token) && audio->decoder_ended && !audio->output.queued)
        audio->status = NX_AUDIO_ENDED;
    return used;
}

unsigned nx_audio_pull(struct nx_audio *audio, uint32_t token, int16_t *output, unsigned frames) {
    return pull(audio, token, output, frames, 0);
}

unsigned nx_audio_pull_raw(struct nx_audio *audio, uint32_t token, int16_t *output, unsigned frames) {
    return pull(audio, token, output, frames, 1);
}

int nx_audio_volume(struct nx_audio *audio, int db, int mute) {
    return nx_pcm_set_volume(&audio->output, db, mute);
}
