#include "standalone_audio.h"

static enum nx_audio_status finish(struct nx_standalone_audio *audio, enum nx_audio_status status)
{
    if (audio->sink_started) audio->sink->stop(audio->sink->context);
    nx_audio_stop(&audio->pipeline);
    audio->sink_started = 0;
    audio->status = status;
    return status;
}

void nx_standalone_audio_init(struct nx_standalone_audio *audio, const struct nx_audio_sink *sink)
{
    audio->sink = sink && sink->start && sink->writable && sink->write && sink->drained
                      && sink->stop ? sink : NULL;
    audio->sink_started = 0;
    audio->status = NX_AUDIO_STOPPED;
    nx_audio_init(&audio->pipeline);
    if (audio->sink && audio->sink->set_gain_q15)
        audio->sink->set_gain_q15(audio->sink->context, audio->pipeline.output.gain_q15);
}

uint32_t nx_standalone_audio_open(struct nx_standalone_audio *audio)
{
    nx_standalone_audio_stop(audio);
    if (!audio->sink) {
        audio->status = NX_AUDIO_ERROR;
        return 0;
    }
    audio->status = NX_AUDIO_STARTING;
    return nx_audio_open(&audio->pipeline);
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

enum nx_audio_status nx_standalone_audio_step(struct nx_standalone_audio *audio)
{
    struct nx_audio *pipeline = &audio->pipeline;
    uint32_t token = pipeline->token;
    if (!token) return audio->status;

    nx_audio_pump(pipeline, token);
    if (pipeline->status == NX_AUDIO_ERROR) return finish(audio, NX_AUDIO_ERROR);

    const struct nx_audio_sink *sink = audio->sink;
    if (pipeline->output.queued) {
        if (!audio->sink_started) {
            audio->sink_started = 1;
            if (!sink->start(sink->context, pipeline->output.sample_rate))
                return finish(audio, NX_AUDIO_ERROR);
        }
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
