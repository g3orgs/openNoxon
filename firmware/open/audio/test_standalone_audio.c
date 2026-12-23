#include "standalone_audio.h"

#include <assert.h>
#include <stdio.h>

struct sink_state {
    unsigned rate;
    unsigned frames;
    int capacity;
    int starts, stops, audible;
    int start_ok, write_ok, drain;
    int expect_mono;
};

static int start(void *context, unsigned rate)
{
    struct sink_state *sink = context;
    ++sink->starts;
    sink->rate = rate;
    return sink->start_ok;
}

static int writable(void *context)
{
    struct sink_state *sink = context;
    return sink->capacity;
}

static int write_samples(void *context, const int16_t *samples, unsigned frames)
{
    struct sink_state *sink = context;
    assert(frames && frames <= NX_AUDIO_BLOCK_FRAMES && frames <= (unsigned)sink->capacity);
    if (sink->expect_mono)
        for (unsigned i = 0; i < frames; ++i) assert(samples[2 * i] == samples[2 * i + 1]);
    for (unsigned i = 0; i < frames * NX_PCM_CHANNELS; ++i)
        if (samples[i]) sink->audible = 1;
    sink->frames += frames;
    return sink->write_ok;
}

static int drained(void *context)
{
    struct sink_state *sink = context;
    return sink->drain;
}

static void stop(void *context)
{
    struct sink_state *sink = context;
    ++sink->stops;
}

static struct nx_audio_sink make_sink(struct sink_state *state)
{
    return (struct nx_audio_sink){
        .context = state, .start = start, .writable = writable, .write = write_samples,
        .drained = drained, .stop = stop
    };
}

static void check_alarm_tone(struct nx_standalone_audio *audio)
{
    struct sink_state state = {.start_ok = 1, .write_ok = 1, .expect_mono = 1};
    const struct nx_audio_sink sink = make_sink(&state);
    nx_standalone_audio_init(audio, &sink);
    uint32_t stale = nx_standalone_audio_open(audio);
    assert(stale && nx_standalone_audio_open_tone(audio));
    const uint8_t input = 0;
    assert(!nx_standalone_audio_push(audio, stale, &input, 1));
    nx_standalone_audio_eof(audio, stale);
    assert(nx_standalone_audio_step(audio) == NX_AUDIO_STARTING);
    assert(state.starts == 1 && state.rate == 44100 && !state.frames);

    state.capacity = NX_AUDIO_BLOCK_FRAMES * 2;
    unsigned heard = 0, quiet = 0;
    while (state.frames < 44100 * 2 + NX_AUDIO_BLOCK_FRAMES) {
        state.audible = 0;
        assert(nx_standalone_audio_step(audio) == NX_AUDIO_RUNNING);
        if (state.audible) ++heard;
        else ++quiet;
    }
    assert(heard && quiet && state.audible && state.starts == 1);

    assert(nx_standalone_audio_volume(audio, -20, 1));
    state.audible = 0;
    assert(nx_standalone_audio_step(audio) == NX_AUDIO_RUNNING && !state.audible);
    assert(nx_standalone_audio_volume(audio, -20, 0));
    assert(nx_standalone_audio_step(audio) == NX_AUDIO_RUNNING && state.audible);
    nx_standalone_audio_stop(audio);
    assert(state.stops == 1 && nx_standalone_audio_step(audio) == NX_AUDIO_STOPPED);

    state.write_ok = 0;
    assert(nx_standalone_audio_open_tone(audio));
    assert(nx_standalone_audio_step(audio) == NX_AUDIO_ERROR);
    assert(state.starts == 2 && state.stops == 2);
}

int main(void)
{
    static uint8_t input[32 * 1024];
    static struct nx_standalone_audio audio;
    size_t size = fread(input, 1, sizeof input, stdin);
    assert(size && size < sizeof input && feof(stdin));

    struct sink_state state = {.start_ok = 1, .write_ok = 1};
    const struct nx_audio_sink sink = make_sink(&state);

    nx_standalone_audio_init(&audio, NULL);
    assert(!nx_standalone_audio_open(&audio));
    assert(!nx_standalone_audio_open_tone(&audio));
    assert(nx_standalone_audio_step(&audio) == NX_AUDIO_ERROR);

    nx_standalone_audio_init(&audio, &sink);
    uint32_t first = nx_standalone_audio_open(&audio);
    assert(first);
    assert(nx_standalone_audio_push(&audio, first, input, 10) == 10);
    nx_standalone_audio_stop(&audio);
    assert(!state.starts && !state.stops);
    uint32_t token = nx_standalone_audio_open(&audio);
    assert(token && token != first);
    assert(!nx_standalone_audio_push(&audio, first, input, size));
    assert(nx_standalone_audio_volume(&audio, -20, 0));
    assert(!nx_standalone_audio_volume(&audio, 0, 0));

    size_t used = 0;
    for (unsigned i = 0; i < 32; ++i) {
        size_t offer = size - used < 311 ? size - used : 311;
        used += nx_standalone_audio_push(&audio, token, input + used, offer);
        assert(nx_standalone_audio_step(&audio) == NX_AUDIO_STARTING);
    }
    assert(state.starts == 1 && state.frames == 0 && state.rate == 44100);
    state.capacity = 193;
    for (unsigned i = 0; i < 1000 && audio.pipeline.status != NX_AUDIO_ENDED; ++i) {
        used += nx_standalone_audio_push(&audio, token, input + used, size - used);
        if (used == size) nx_standalone_audio_eof(&audio, token);
        assert(nx_standalone_audio_step(&audio) == NX_AUDIO_RUNNING);
    }
    assert(audio.pipeline.status == NX_AUDIO_ENDED && state.frames >= 1152 && state.audible);
    assert(nx_standalone_audio_step(&audio) == NX_AUDIO_RUNNING && !state.stops);
    state.drain = 1;
    assert(nx_standalone_audio_step(&audio) == NX_AUDIO_ENDED);
    assert(state.stops == 1);
    nx_standalone_audio_stop(&audio);
    assert(state.stops == 1);

    state.start_ok = 0;
    token = nx_standalone_audio_open(&audio);
    assert(nx_standalone_audio_push(&audio, token, input, size) > 0);
    assert(nx_standalone_audio_step(&audio) == NX_AUDIO_ERROR);
    assert(state.starts == 2 && state.stops == 2);

    state.start_ok = 1;
    state.write_ok = 0;
    token = nx_standalone_audio_open(&audio);
    assert(nx_standalone_audio_push(&audio, token, input, size) > 0);
    assert(nx_standalone_audio_step(&audio) == NX_AUDIO_ERROR);
    assert(state.starts == 3 && state.stops == 3);

    token = nx_standalone_audio_open(&audio);
    nx_standalone_audio_eof(&audio, token);
    assert(nx_standalone_audio_step(&audio) == NX_AUDIO_ERROR);
    assert(state.starts == 3 && state.stops == 3);
    check_alarm_tone(&audio);
    puts("openNoxon standalone MP3/PCM and local alarm tone, gain, backpressure and faults passed");
}
