#include "resample.h"

#include <assert.h>
#include <math.h>
#include <string.h>

enum { INPUT = 4800, OUTPUT = 4410 };
static int16_t input[2 * INPUT], whole[2 * INPUT], chunk[2 * INPUT];

int main(void)
{
    struct nx_resample state;
    for (unsigned i = 0; i < INPUT; ++i) {
        input[2 * i] = 12345;
        input[2 * i + 1] = -23456;
    }
    memcpy(whole, input, sizeof whole);
    nx_resample_reset(&state);
    assert(nx_resample_down(&state, whole, 0) == 0);
    assert(nx_resample_down(&state, whole, INPUT) == OUTPUT);
    assert(memcmp(whole, input, OUTPUT * 2 * sizeof(*whole)) == 0);

    const double tau = 6.283185307179586;
    for (unsigned i = 0; i < INPUT; ++i) {
        input[2 * i] = (int16_t)(16000 * sin(tau * (1000.0 / 48000) * i));
        input[2 * i + 1] = (int16_t)(16000 * sin(tau * (23200.0 / 48000) * i));
    }
    memcpy(whole, input, sizeof whole);
    nx_resample_reset(&state);
    assert(nx_resample_down(&state, whole, INPUT) == OUTPUT);

    nx_resample_reset(&state);
    for (unsigned at = 0, out = 0; at < INPUT; ) {
        unsigned count = at % 97 + 1;
        if (count > INPUT - at) count = INPUT - at;
        memcpy(chunk, input + 2 * at, 2 * count * sizeof(*chunk));
        unsigned got = nx_resample_down(&state, chunk, count);
        assert(memcmp(chunk, whole + 2 * out, 2 * got * sizeof(*chunk)) == 0);
        out += got;
        at += count;
        assert(out == at * 147 / 160);
    }

    double real = 0, imag = 0, high_peak = 0;
    for (unsigned i = 50; i < OUTPUT; ++i) {
        const double phase = tau * (1000.0 / 44100) * i;
        real += whole[2 * i] * cos(phase);
        imag += whole[2 * i] * sin(phase);
        double high = fabs((double)whole[2 * i + 1]);
        if (high > high_peak) high_peak = high;
    }
    double amplitude = 2 * hypot(real, imag) / (OUTPUT - 50);
    assert(amplitude > 15800 && amplitude < 16200);
    assert(high_peak < 320);
}
