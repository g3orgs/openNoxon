#include "standalone_audio.h"
#ifdef NX_BOARD_AUDIO
#include "../standalone/board.h"
#endif

enum {
    TONE_RATE = 44100,
    TONE_PULSE = TONE_RATE / 4,
    TONE_SECOND = TONE_RATE * 2 / 5,
    TONE_REPEAT = TONE_RATE * 2,
    TONE_FADE = 256,
};

static enum nx_audio_status finish(struct nx_standalone_audio *audio, enum nx_audio_status status)
{
    if (audio->sink_started) audio->sink->stop(audio->sink->context);
    nx_audio_stop(&audio->pipeline);
    audio->sink_started = 0;
    audio->tone_active = 0;
    audio->status = status;
    return status;
}

void nx_standalone_audio_init(struct nx_standalone_audio *audio, const struct nx_audio_sink *sink)
{
    audio->sink = sink && sink->start && sink->writable && sink->write && sink->drained
                      && sink->stop ? sink : NULL;
    audio->sink_started = 0;
    audio->tone_active = 0;
    audio->status = NX_AUDIO_STOPPED;
    nx_audio_init(&audio->pipeline);
    if (audio->sink && audio->sink->set_gain_q15)
        audio->sink->set_gain_q15(audio->sink->context, audio->pipeline.output.gain_q15);
}

static int prepare(struct nx_standalone_audio *audio)
{
    nx_standalone_audio_stop(audio);
    if (!audio->sink) {
        audio->status = NX_AUDIO_ERROR;
        return 0;
    }
    audio->status = NX_AUDIO_STARTING;
    return 1;
}

uint32_t nx_standalone_audio_open(struct nx_standalone_audio *audio)
{
    if (!prepare(audio)) return 0;
    return nx_audio_open(&audio->pipeline);
}

int nx_standalone_audio_open_tone(struct nx_standalone_audio *audio)
{
    if (!prepare(audio)) return 0;
    audio->tone_position = 0;
    audio->tone_phase = 0;
    audio->tone_active = 1;
    return 1;
}

size_t nx_standalone_audio_push(struct nx_standalone_audio *audio, uint32_t token,
                                const uint8_t *input, size_t length)
{
    return nx_audio_push(&audio->pipeline, token, input, length);
}

void nx_standalone_audio_eof(struct nx_standalone_audio *audio, uint32_t token)
{
    nx_audio_eof(&audio->pipeline, token);
}

void nx_standalone_audio_stop(struct nx_standalone_audio *audio)
{
    finish(audio, NX_AUDIO_STOPPED);
}

int nx_standalone_audio_volume(struct nx_standalone_audio *audio, int db, int mute)
{
    int ok = nx_audio_volume(&audio->pipeline, db, mute);
    if (ok && audio->sink && audio->sink->set_gain_q15)
        audio->sink->set_gain_q15(audio->sink->context, audio->pipeline.output.gain_q15);
    return ok;
}

static int start_sink(struct nx_standalone_audio *audio, unsigned rate)
{
    if (audio->sink_started) return 1;
    audio->sink_started = 1;
    return audio->sink->start(audio->sink->context, rate);
}

/* Two short sine pulses with a quiet interval and a smooth envelope.
 * The sample position advances only for frames handed to the hardware queue. */
static void render_tone(struct nx_standalone_audio *audio, unsigned frames)
{
    static const int16_t sine[32] = {
             0,   2926,   5740,   8334,  10607,  12472,  13858,  14712,
         15000,  14712,  13858,  12472,  10607,   8334,   5740,   2926,
             0,  -2926,  -5740,  -8334, -10607, -12472, -13858, -14712,
        -15000, -14712, -13858, -12472, -10607,  -8334,  -5740,  -2926,
    };
    unsigned position = audio->tone_position;
    uint32_t phase = audio->tone_phase;
    int scale = !audio->sink->set_gain_q15;
    int gain = (int)audio->pipeline.output.gain_q15;
    for (unsigned i = 0; i < frames; ++i) {
#ifdef NX_BOARD_AUDIO
        if (!(i & 63u)) nx_board_service();
#endif
        int sample = 0;
        if (position < TONE_PULSE ||
            (position >= TONE_SECOND && position < TONE_SECOND + TONE_PULSE)) {
            unsigned pulse = position < TONE_PULSE ? position : position - TONE_SECOND;
            unsigned end = TONE_PULSE - 1 - pulse;
            unsigned fade = pulse < end ? pulse : end;
            if (fade > TONE_FADE) fade = TONE_FADE;
            sample = (int)sine[phase >> 27] * (int)fade / TONE_FADE;
            /* Round 2^32 / 60 or 2^32 / 50 for 735 Hz and 882 Hz at 44.1 kHz. */
            phase += position < TONE_PULSE ? UINT32_C(71582788) : UINT32_C(85899346);
        }
        if (scale) sample = sample * gain / 32768;
        audio->block[2 * i] = audio->block[2 * i + 1] = (int16_t)sample;
        if (++position == TONE_REPEAT) position = 0;
    }
    audio->tone_position = position;
    audio->tone_phase = phase;
}

static enum nx_audio_status tone_step(struct nx_standalone_audio *audio)
{
    const struct nx_audio_sink *sink = audio->sink;
    if (!start_sink(audio, TONE_RATE)) return finish(audio, NX_AUDIO_ERROR);
    int writable = sink->writable(sink->context);
    if (writable < 0) return finish(audio, NX_AUDIO_ERROR);
    unsigned frames = (unsigned)writable;
    if (frames > NX_AUDIO_BLOCK_FRAMES) frames = NX_AUDIO_BLOCK_FRAMES;
    if (frames) {
        render_tone(audio, frames);
        if (!sink->write(sink->context, audio->block, frames))
            return finish(audio, NX_AUDIO_ERROR);
        audio->status = NX_AUDIO_RUNNING;
    }
    return audio->status;
}

enum nx_audio_status nx_standalone_audio_step(struct nx_standalone_audio *audio)
{
    if (audio->tone_active) return tone_step(audio);
    struct nx_audio *pipeline = &audio->pipeline;
    uint32_t token = pipeline->token;
    if (!token) return audio->status;

    nx_audio_pump(pipeline, token);
    if (pipeline->status == NX_AUDIO_ERROR) return finish(audio, NX_AUDIO_ERROR);

    const struct nx_audio_sink *sink = audio->sink;
    if (pipeline->output.queued) {
        if (!start_sink(audio, pipeline->output.sample_rate))
            return finish(audio, NX_AUDIO_ERROR);
        int writable = sink->writable(sink->context);
        if (writable < 0) return finish(audio, NX_AUDIO_ERROR);
        unsigned frames = (unsigned)writable;
        if (frames > NX_AUDIO_BLOCK_FRAMES) frames = NX_AUDIO_BLOCK_FRAMES;
        /* Push only decoded frames. An intermittently empty TCP receive
         * queue must not insert zero padding into a buffered live stream. */
        if (frames > pipeline->output.queued)
            frames = pipeline->output.queued;
        if (frames) {
            unsigned samples = sink->set_gain_q15 ? nx_audio_pull_raw(pipeline, token, audio->block, frames) :
                                                   nx_audio_pull(pipeline, token, audio->block, frames);
            if (!sink->write(sink->context, audio->block, frames))
                return finish(audio, NX_AUDIO_ERROR);
            if (samples) audio->status = NX_AUDIO_RUNNING;
        }
    }

    if (pipeline->status == NX_AUDIO_ENDED) {
        if (!audio->sink_started) return finish(audio, NX_AUDIO_ERROR);
        int drained = sink->drained(sink->context);
        if (drained < 0) return finish(audio, NX_AUDIO_ERROR);
        if (drained) return finish(audio, NX_AUDIO_ENDED);
    }
    return audio->status;
}
