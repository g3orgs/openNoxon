#ifndef OPENNOXON_AV_DMA_H
#define OPENNOXON_AV_DMA_H

#include <stdbool.h>
#include <stdint.h>

struct nx_av_dma_stats {
    uint32_t packets, frames, stalls, underruns, errors;
    uint32_t last_status, last_fill, last_timestamp, last_fast, clock;
    uint32_t gate, lookup, limits, max_packet;
    /* First request, including an unacknowledged or stalled transfer.
     * The FIFO may hold stale bytes. Compare its timestamp to the source. */
    uint32_t first_header, first_timestamp, first_sample, first_expected;
    uint32_t first_status, first_ptr, first_source;
    /* Paced packets only, in 24.576 MHz ticks at scheduling time.
     * Slips count actual re-anchors after a missed presentation. */
    uint32_t min_lead, max_lead, slips;
    /* Check one packet per gain/precision setting. Ignore silence except
     * for explicit mute. pcm_seq is its one-based packet number, pcm_s16
     * the strongest input's low 16 bits, pcm_offset its SRAM byte offset.
     * pcm_bad accumulates across checks until init: bits 0..15 payload,
     * 16 header, 17 SYT, 18 write pointer (no FIFO read in this case). */
    uint32_t pcm_expected, pcm_actual, pcm_offset, pcm_bad;
    uint32_t pcm_seq, pcm_gain, pcm_bits, pcm_s16;
};

enum nx_av_dma_profile_id {
    NX_AV_DMA_STANDARD = 0,
    NX_AV_DMA_AHB1 = 1,
    NX_AV_DMA_FAST1 = 2,
    NX_AV_DMA_CTRL5 = 3,
    NX_AV_DMA_LEAD_2MS = 4,
    NX_AV_DMA_ETH = 5,
    NX_AV_DMA_OEM_FIFO = 6,
    NX_AV_DMA_AHB1_FIFO = 7,
    NX_AV_DMA_AHB1_BOTH = 8,
    NX_AV_DMA_PACED_1MS = 9,
    NX_AV_DMA_PACED_500US = 10,
    NX_AV_DMA_PACED_2MS = 11,
    NX_AV_DMA_PACED_4MS = 12,
    NX_AV_DMA_PACED_250US = 13,
    NX_AV_DMA_PACED_125US = 14,
    NX_AV_DMA_PROFILE_COUNT
};

/* Single producer in the board event loop. Configure and mute the AV port
 * before init. A profile can only be selected while stopped, and persists
 * across restarts. Profile 5 forces silence and requires the ETH counter.
 * Paced profiles use only linear CTR1394. Poll before checking the
 * writable window and submit within that same event loop iteration.
 * Continue polling while PCM is queued and while draining. */
bool nx_av_dma_profile(unsigned id);
/* While stopped, override a paced profile in RAM. The first packet
 * gets its own write so the board can start the port immediately.
 * 3072 <= first_ticks <= next_ticks <= 98304. Selecting a profile
 * clears the override, stop/init by itself retains it. */
bool nx_av_dma_timing(unsigned first_ticks, unsigned next_ticks);
bool nx_av_dma_init(unsigned rate);
/* In a paced profile, increase the steady lead for this run only. The first
 * packet keeps the profile's timing. Use 0 for the profile defaults. */
bool nx_av_dma_init_with_lead(unsigned rate, unsigned min_lead_ticks);
bool nx_av_dma_poll(void);
int nx_av_dma_writable(void);
/* Accept a multiple of eight frames up to the last advertised capacity.
 * Returns 1 on success. A hardware error requires a stop before restart. */
int nx_av_dma_write(const int16_t *samples, unsigned frames);
/* Same contract, with Q15 gain 0..32768. Fine mode rounds directly to
 * signed 24-bit. Legacy mode rounds to S16 before packing the slot. */
int nx_av_dma_write_pcm(const int16_t *samples, unsigned frames, unsigned gain_q15, bool fine);
int nx_av_dma_drained(void);
void nx_av_dma_stop(void);
const struct nx_av_dma_stats *nx_av_dma_metrics(void);

#endif
