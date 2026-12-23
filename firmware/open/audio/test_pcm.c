#include "pcm.h"
#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

static void silent(const int16_t *samples, unsigned frames)
{
    for (unsigned i = 0; i < frames * NX_PCM_CHANNELS; ++i) assert(!samples[i]);
}

static void start_and_gain(void)
{
    struct nx_pcm pcm;
    nx_pcm_init(&pcm);
    int16_t output[12] = {1, 2, 3, 4};
    assert(!nx_pcm_render(&pcm, 0, output, 2));
    silent(output, 2);
    assert(!pcm.underrun_events && !pcm.underrun_frames);
    assert(!nx_pcm_flush(&pcm));

    uint32_t token = nx_pcm_begin(&pcm, 44100, NX_PCM_BITS, NX_PCM_CHANNELS);
    assert(token && pcm.sample_rate == 44100 && !pcm.queued);
    const int16_t limits[] = {INT16_MAX, INT16_MIN, 0, 0, 12345, -12345};
    assert(nx_pcm_write(&pcm, token, limits, 3) == 3);
    assert(!nx_pcm_begin(&pcm, 22050, 16, 2));
    assert(!nx_pcm_begin(&pcm, 44100, 24, 2));
    assert(!nx_pcm_begin(&pcm, 44100, 16, 1));
    assert(!nx_pcm_begin(&pcm, 48000, 16, 3));
    assert(pcm.generation == token && pcm.queued == 3);
    assert(nx_pcm_render(&pcm, token, output, 3) == 3);
    assert(output[0] == 583 && output[1] == -583);
    assert(!output[2] && !output[3] && output[4] == -output[5]);

    int16_t previous = 0;
    for (int db = -60; db <= -15; ++db) {
        assert(nx_pcm_set_volume(&pcm, db, 0));
        assert(nx_pcm_write(&pcm, token, limits, 3) == 3);
        assert(nx_pcm_render(&pcm, token, output, 3) == 3);
        double gain = pow(10, db / 20.0);
        for (unsigned i = 0; i < 6; ++i) assert(fabs(output[i] - limits[i] * gain) < 1.01);
        assert(output[0] > previous);
        previous = output[0];
    }

    assert(nx_pcm_write(&pcm, token, limits, 3) == 3);
    assert(!nx_pcm_set_volume(&pcm, -61, 0) && !nx_pcm_set_volume(&pcm, -14, 0));
    assert(!nx_pcm_set_volume(&pcm, -15, 2));
    assert(nx_pcm_render(&pcm, token, output, 3) == 3);
    assert(output[0] == 5827 && output[1] == -5827);
    assert(nx_pcm_set_volume(&pcm, -42, 1));
    assert(nx_pcm_write(&pcm, token, limits, 3) == 3);
    assert(nx_pcm_render(&pcm, token, output, 3) == 3);
    silent(output, 3);
    assert(!pcm.queued && !pcm.underrun_events && !pcm.underrun_frames);
}

static int16_t expected(int value)
{
    return (int16_t)((value * 5827 + 16384) >> 15);
}

static void ring_capacity(void)
{
    enum { FIRST = 950, CONSUME = 900, SOURCE_FRAMES = NX_PCM_CAPACITY * 2 };
    struct nx_pcm pcm;
    nx_pcm_init(&pcm);
    uint32_t token = nx_pcm_begin(&pcm, 48000, 16, 2);
    assert(token && pcm.sample_rate == 48000 && nx_pcm_set_volume(&pcm, -15, 0));
    static int16_t source[SOURCE_FRAMES * NX_PCM_CHANNELS];
    static int16_t output[NX_PCM_CAPACITY * NX_PCM_CHANNELS];
    for (unsigned i = 0; i < SOURCE_FRAMES; ++i) {
        source[2 * i] = (int16_t)(13 * i + 1);
        source[2 * i + 1] = (int16_t)(-source[2 * i] - 3);
    }
    assert(nx_pcm_write(&pcm, token, source, FIRST) == FIRST);
    assert(nx_pcm_render(&pcm, token, output, CONSUME) == CONSUME);
    for (unsigned i = 0; i < CONSUME; ++i) {
        assert(output[2 * i] == expected(source[2 * i]));
        assert(output[2 * i + 1] == -expected(-source[2 * i + 1]));
    }
    assert(nx_pcm_write(&pcm, token, source + FIRST * NX_PCM_CHANNELS, NX_PCM_CAPACITY) ==
           NX_PCM_CAPACITY - (FIRST - CONSUME));
    assert(!nx_pcm_write(&pcm, token, source, 1));
    assert(nx_pcm_render(&pcm, token, output, NX_PCM_CAPACITY) == NX_PCM_CAPACITY);
    for (unsigned i = 0; i < NX_PCM_CAPACITY; ++i) {
        unsigned j = CONSUME + i;
        assert(output[2 * i] == expected(source[2 * j]));
        assert(output[2 * i + 1] == -expected(-source[2 * j + 1]));
    }
    assert(!pcm.queued && !pcm.underrun_frames && !pcm.underrun_events);
}

static void generations_and_underrun(void)
{
    struct nx_pcm pcm;
    nx_pcm_init(&pcm);
    const int16_t input[] = {2048, -4096, 8192, -16384};
    int16_t output[8] = {1, 2};
    uint32_t first = nx_pcm_begin(&pcm, 32000, 16, 2);
    assert(first && pcm.sample_rate == 32000);
    assert(nx_pcm_write(&pcm, first, input, 2) == 2);

    uint32_t next = nx_pcm_flush(&pcm);
    assert(next && next != first && !pcm.queued && pcm.sample_rate == 32000);
    assert(!nx_pcm_write(&pcm, first, input, 2));
    assert(nx_pcm_write(&pcm, next, input, 2) == 2);
    assert(!nx_pcm_render(&pcm, first, output, 3));
    silent(output, 3);
    assert(pcm.queued == 2 && !pcm.underrun_events);
    assert(!nx_pcm_render(&pcm, next, NULL, 3));
    assert(nx_pcm_render(&pcm, next, output, 4) == 2);
    assert(output[0] > 0 && output[1] < 0 && output[2] > 0 && output[3] < 0);
    silent(output + 4, 2);
    assert(!pcm.queued && pcm.underrun_events == 1 && pcm.underrun_frames == 2);

    output[0] = 123;
    assert(!nx_pcm_render(&pcm, next, output, NX_PCM_CAPACITY + 1));
    assert(output[0] == 123 && pcm.underrun_events == 1 && pcm.underrun_frames == 2);
    assert(!nx_pcm_render(&pcm, next, output, 0));
    assert(output[0] == 123 && pcm.underrun_events == 1);
    assert(!nx_pcm_render(&pcm, next, output, 3));
    silent(output, 3);
    assert(pcm.underrun_events == 2 && pcm.underrun_frames == 5);

    assert(nx_pcm_write(&pcm, next, input, 2) == 2);
    nx_pcm_stop(&pcm);
    assert(!pcm.sample_rate && !pcm.queued && !nx_pcm_write(&pcm, next, input, 2));
    assert(!nx_pcm_render(&pcm, next, output, 4));
    silent(output, 4);
    assert(pcm.underrun_events == 2 && pcm.underrun_frames == 5);

    pcm.generation = UINT32_MAX;
    pcm.underrun_frames = UINT32_MAX - 1;
    pcm.underrun_events = UINT32_MAX - 1;
    uint32_t wrapped = nx_pcm_begin(&pcm, 44100, 16, 2);
    assert(wrapped == 1);
    assert(!nx_pcm_render(&pcm, wrapped, output, 4));
    assert(!nx_pcm_render(&pcm, wrapped, output, 4));
    assert(pcm.underrun_events == UINT32_MAX && pcm.underrun_frames == UINT32_MAX);
}

static void tone_frequency(unsigned rate)
{
    enum { FRAMES = 960 };
    struct nx_pcm pcm;
    int16_t input[2 * FRAMES], output[2 * FRAMES];
    nx_pcm_init(&pcm);
    uint32_t token = nx_pcm_begin(&pcm, rate, 16, 2);
    const double two_pi = 6.283185307179586;
    double input_energy[2] = {0, 0}, output_energy[2] = {0, 0};
    for (unsigned block = 0; block < 6; ++block) {
        for (unsigned f = 0; f < FRAMES; ++f) {
            unsigned i = block * FRAMES + f;
            input[2 * f] = (int16_t)(15000 * sin(two_pi * 30 * i / rate));
            input[2 * f + 1] = (int16_t)(15000 * sin(two_pi * 0.43 * i));
        }
        assert(nx_pcm_write(&pcm, token, input, FRAMES) == FRAMES);
        assert(nx_pcm_render_raw(&pcm, token, output, FRAMES) == FRAMES);
        if (!block) {
            assert(memcmp(input, output, sizeof input) == 0);
            assert(nx_pcm_set_tone(&pcm, 6, -6));
        } else if (block > 1) {
            for (unsigned f = 0; f < 2 * FRAMES; ++f) {
                input_energy[f % 2] += (double)input[f] * input[f];
                output_energy[f % 2] += (double)output[f] * output[f];
            }
        }
    }
    double relative = sqrt((output_energy[0] / input_energy[0]) /
                           (output_energy[1] / input_energy[1]));
    assert(relative > 3.75 && relative < 4.12); /* The two shelves differ by about 12 dB. */
}

static void tone_smoothing(void)
{
    enum { FRAMES = 882 };
    struct nx_pcm pcm;
    int16_t input[2 * FRAMES], output[2 * FRAMES];
    nx_pcm_init(&pcm);
    for (unsigned f = 0; f < FRAMES; ++f) {
        input[2 * f] = 16000;
        input[2 * f + 1] = 0;
    }
    uint32_t token = nx_pcm_begin(&pcm, 44100, 16, 2);
    assert(!nx_pcm_set_tone(&pcm, -7, 0));
    assert(!nx_pcm_set_tone(&pcm, 0, 7));
    assert(nx_pcm_write(&pcm, token, input, 10) == 10);
    assert(nx_pcm_set_tone(&pcm, -6, 0));
    assert(nx_pcm_render_raw(&pcm, token, output, 10) == 10);
    assert(memcmp(input, output, 10 * 2 * sizeof *input) == 0);
    assert(nx_pcm_write(&pcm, token, input, FRAMES) == FRAMES);
    assert(nx_pcm_render_raw(&pcm, token, output, FRAMES) == FRAMES);
    int16_t previous = input[0];
    for (unsigned f = 0; f < FRAMES; ++f) {
        assert(previous >= output[2 * f] && previous - output[2 * f] < 30);
        assert(output[2 * f + 1] == 0);
        previous = output[2 * f];
    }
    int16_t settled = output[2 * (FRAMES - 1)];
    assert(settled > 4000 && settled < 6000);
    nx_pcm_stop(&pcm);
    token = nx_pcm_begin(&pcm, 44100, 16, 2);
    assert(nx_pcm_write(&pcm, token, input, FRAMES) == FRAMES);
    assert(nx_pcm_render_raw(&pcm, token, output, FRAMES) == FRAMES);
    assert(output[0] == settled);
    assert(nx_pcm_set_tone(&pcm, 0, 0));
    assert(nx_pcm_write(&pcm, token, input, FRAMES) == FRAMES);
    assert(nx_pcm_render_raw(&pcm, token, output, FRAMES) == FRAMES);
    assert(output[0] - settled < 30 && output[2 * (FRAMES - 1)] == input[0]);
    assert(nx_pcm_write(&pcm, token, input, FRAMES) == FRAMES);
    assert(nx_pcm_render_raw(&pcm, token, output, FRAMES) == FRAMES);
    assert(memcmp(input, output, sizeof input) == 0);
}

static void tone_headroom(unsigned rate)
{
    enum { FRAMES = NX_PCM_CAPACITY };
    struct nx_pcm pcm;
    int16_t input[2 * FRAMES], output[2 * FRAMES];
    nx_pcm_init(&pcm);
    for (unsigned f = 0; f < FRAMES; ++f) {
        /* Sustained full-scale polarity, abrupt reversals, and Nyquist. */
        bool positive = f < 400 || (f >= 800 && f % 2 == 0);
        input[2 * f] = positive ? INT16_MAX : INT16_MIN;
        input[2 * f + 1] = positive ? INT16_MIN : INT16_MAX;
    }
    for (int bass = -6; bass <= 6; ++bass) {
        for (int treble = -6; treble <= 6; ++treble) {
            if (!bass && !treble) continue;
            assert(nx_pcm_set_tone(&pcm, bass, treble));
            uint32_t token = nx_pcm_begin(&pcm, rate, 16, 2);
            assert(nx_pcm_write(&pcm, token, input, FRAMES) == FRAMES);
            assert(nx_pcm_render_raw(&pcm, token, output, FRAMES) == FRAMES);
            for (unsigned i = 0; i < 2 * FRAMES; ++i)
                assert(output[i] > INT16_MIN && output[i] < INT16_MAX);
        }
    }
}

int main(void)
{
    start_and_gain();
    ring_capacity();
    generations_and_underrun();
    tone_smoothing();
    const unsigned rates[] = {32000, 44100, 48000};
    for (unsigned i = 0; i < sizeof rates / sizeof rates[0]; ++i) {
        tone_frequency(rates[i]);
        tone_headroom(rates[i]);
    }
    puts("openNoxon PCM tests passed");
    return 0;
}
