#include "resample.h"
#ifdef NX_BOARD_AUDIO
#include "../standalone/board.h"
#endif

enum { INPUT_STEP = 147, OUTPUT_STEP = 160, Q_BITS = 14 };
_Alignas(uint32_t) static const int16_t kernel[INPUT_STEP][NX_RESAMPLE_TAPS] = {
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
    /* A coefficient word holds two taps and a history word holds one
     * stereo frame. Load four taps at a time and accumulate in tap order. */
    _Static_assert(NX_RESAMPLE_TAPS % 4 == 0, "ARM filter needs groups of four taps");
    unsigned groups = NX_RESAMPLE_TAPS / 4;
    __asm__(
        "1:\n\t"
        "ldmia %[coefficients]!, {r0, r1}\n\t"
        "ldmia %[frames]!, {r2-r5}\n\t"
        "smlabb %[left], r0, r2, %[left]\n\t"
        "smlabt %[right], r0, r2, %[right]\n\t"
        "smlatb %[left], r0, r3, %[left]\n\t"
        "smlatt %[right], r0, r3, %[right]\n\t"
        "smlabb %[left], r1, r4, %[left]\n\t"
        "smlabt %[right], r1, r4, %[right]\n\t"
        "smlatb %[left], r1, r5, %[left]\n\t"
        "smlatt %[right], r1, r5, %[right]\n\t"
        "subs %[groups], %[groups], #1\n\t"
        "bne 1b"
        : [left] "+&r" (left), [right] "+&r" (right), [groups] "+&r" (groups),
          [coefficients] "+&r" (tap), [frames] "+&r" (history)
        :
        : "r0", "r1", "r2", "r3", "r4", "r5", "cc", "memory");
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
