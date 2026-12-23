#include "resample.h"
#ifdef NX_BOARD_AUDIO
#include "../standalone/board.h"
#endif

enum { INPUT_STEP = 147, OUTPUT_STEP = 160, Q_BITS = 14 };
static const int16_t kernel[INPUT_STEP][NX_RESAMPLE_TAPS] = {
#include "resample_kernel.inc"
};

void nx_resample_reset(struct nx_resample *resample)
{
    resample->newest = 0;
    resample->phase = 0;
    resample->primed = 0;
}

static int16_t sample_q14(int32_t sum)
{
    int32_t sample = (sum + (1 << (Q_BITS - 1))) >> Q_BITS;
    if (sample > INT16_MAX) return INT16_MAX;
    if (sample < INT16_MIN) return INT16_MIN;
    return (int16_t)sample;
}

static void filter(const int16_t *tap, const int16_t *history, int16_t *output)
{
    int32_t left = 0, right = 0;
#if defined(__ARM_FEATURE_DSP) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    /* Each aligned history word holds one stereo frame. ARM926 can
     * accumulate either signed halfword directly without unpacking it. */
    const unsigned char *aligned = __builtin_assume_aligned(history, 4);
    for (unsigned k = 0; k < NX_RESAMPLE_TAPS; k += 4) {
#ifdef __clang__
#pragma clang loop unroll(full)
#endif
        for (unsigned j = 0; j < 4; ++j) {
            uint32_t pair;
            __builtin_memcpy(&pair, aligned + 4 * (k + j), sizeof pair);
            int coeff = tap[k + j];
            __asm__("smlabb %[left], %[coeff], %[pair], %[left]\n\t"
                    "smlabt %[right], %[coeff], %[pair], %[right]"
                    : [left] "+&r" (left), [right] "+&r" (right)
                    : [coeff] "r" (coeff), [pair] "r" (pair));
        }
    }
#else
    for (unsigned k = 0; k < NX_RESAMPLE_TAPS; ++k) {
        left += (int32_t)tap[k] * history[2 * k];
        right += (int32_t)tap[k] * history[2 * k + 1];
    }
#endif
    output[0] = sample_q14(left);
    output[1] = sample_q14(right);
}

unsigned nx_resample_down(struct nx_resample *resample, int16_t *pcm, unsigned frames)
{
    if (!frames) return 0;
    if (!resample->primed) {
        for (unsigned i = 0; i < NX_RESAMPLE_TAPS * 2; ++i) {
            resample->history[2 * i] = pcm[0];
            resample->history[2 * i + 1] = pcm[1];
        }
        resample->primed = 1;
    }

    unsigned written = 0, newest = resample->newest, phase = resample->phase;
    for (unsigned i = 0; i < frames; ++i) {
#ifdef NX_BOARD_AUDIO
        if (!(i & 31u)) nx_board_service();
#endif
        if (!newest) newest = NX_RESAMPLE_TAPS;
        --newest;
        /* Duplicate the history so the filter reads a contiguous span. */
        int16_t *history = resample->history + 2 * newest;
        history[0] = history[2 * NX_RESAMPLE_TAPS] = pcm[2 * i];
        history[1] = history[2 * NX_RESAMPLE_TAPS + 1] = pcm[2 * i + 1];
        phase += INPUT_STEP;
        if (phase < OUTPUT_STEP) continue;
        phase -= OUTPUT_STEP;
        filter(kernel[phase], history, pcm + 2 * written);
        ++written;
    }
    resample->newest = newest;
    resample->phase = phase;
    return written;
}
