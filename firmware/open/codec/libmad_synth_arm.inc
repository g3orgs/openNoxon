/*
 * ARM926 full-rate synthesis window derived from libmad synth.c.
 * Copyright (C) 2000-2004 Underbit Technologies, Inc.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

# if !defined(OPT_SSO)
#  error "ARM926 synthesis requires libmad's existing OPT_SPEED scaling"
# endif

# include "nx_mad_window.h"

/* Preserve the low 32 bits of the original SSO multiply-accumulate.
 * The window table holds the same coefficients in sample order so four
 * pairs of aligned loads replace sixteen individual loads. */
static inline unsigned int window_sum(unsigned int sum, const mad_fixed_t *samples,
                                     const mad_fixed_t *window)
{
  asm (".rept 4\n\t"
       "ldmia %1!, {r4, r5}\n\t"
       "ldmia %2!, {r6, r7}\n\t"
       "mla %0, r4, r6, %0\n\t"
       "mla %0, r5, r7, %0\n\t"
       ".endr"
       : "+&r" (sum), "+&r" (samples), "+&r" (window)
       : : "r4", "r5", "r6", "r7", "memory");
  return sum;
}

enum { BACK_EVEN, BACK_ODD, FORWARD_EVEN, FORWARD_ODD };

static void synth_full(struct mad_synth *synth, const struct mad_frame *frame,
                       unsigned int nch, unsigned int ns)
{
  for (unsigned int ch = 0; ch < nch; ++ch) {
    mad_fixed_t *pcm = synth->pcm.samples[ch];
    unsigned int phase = synth->phase;

    for (unsigned int s = 0; s < ns; ++s) {
# if defined(NX_MAD_BOARD_SERVICE)
      nx_board_service();
# endif
      mad_fixed_t (*even)[8] = synth->filter[ch][0][phase & 1];
      mad_fixed_t (*other_even)[8] = synth->filter[ch][0][~phase & 1];
      mad_fixed_t (*odd)[8] = synth->filter[ch][1][~phase & 1];
      dct32(frame->sbsample[ch][s], phase >> 1, even, synth->filter[ch][1][phase & 1]);

      unsigned int pe = phase & ~1u;
      unsigned int po = ((phase - 1) & 0xf) | 1;
      unsigned int back_even = (0u - (pe >> 1)) & 7;
      unsigned int back_odd = (0u - (po >> 1)) & 7;
      unsigned int forward_even = 7 - (po >> 1);
      unsigned int forward_odd = 7 - (pe >> 1);

      unsigned int sum = window_sum(0, other_even[0], window[0][BACK_ODD] + back_odd);
      sum = window_sum(0u - sum, even[0], window[0][BACK_EVEN] + back_even);
      pcm[0] = SHIFT((mad_fixed_t)sum);

      /* Generate the mirrored sample pair for each remaining subband. */
      for (unsigned int sb = 1; sb < 16; ++sb) {
        sum = window_sum(0, odd[sb - 1], window[sb][BACK_ODD] + back_odd);
        sum = window_sum(0u - sum, even[sb], window[sb][BACK_EVEN] + back_even);
        pcm[sb] = SHIFT((mad_fixed_t)sum);
        sum = window_sum(0, even[sb], window[sb][FORWARD_ODD] + forward_odd);
        sum = window_sum(sum, odd[sb - 1], window[sb][FORWARD_EVEN] + forward_even);
        pcm[32 - sb] = SHIFT((mad_fixed_t)sum);
      }

      sum = window_sum(0, odd[15], window[16][BACK_ODD] + back_odd);
      pcm[16] = SHIFT((mad_fixed_t)(0u - sum));
      pcm += 32;
      phase = (phase + 1) & 0xf;
    }
  }
}
