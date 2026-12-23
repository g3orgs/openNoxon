#include "av_dma.h"

/* DM840E, AV port 4 interface 0. By default Chekov's FIFO is in AHB0,
 * the packet source in uncached SDRAM and MACB queues in AHB1. */
#define REG(addr) (*(volatile uint32_t *)(uintptr_t)(addr))
#define DMA(offset) REG(UINT32_C(0xb5000000) + (offset))
#define PTU(offset) REG(UINT32_C(0xe0012000) + (offset))
enum {
    CONTEXT = 62,
    CONTEXT_BIT = 1u << (CONTEXT % 32),
    STATUS_OFFSET = (CONTEXT / 32) * 4,
    DESCRIPTOR = 0x4000 + CONTEXT * 32,
    LOOKUP = 0x5000 + CONTEXT * 32,
    EMPTY = 0x800 + STATUS_OFFSET,
    FULL = 0x820 + STATUS_OFFSET,
    FAST0 = 0x8000,
    FAST1 = 0x8004,
    TRIGGER = 1u << 11,
    WRITE_COUNT = 31u << 13,
    DMA_RESET = 0xfu << 20,
    PORT4 = 1u << 16,
    PACKET_FRAMES = 8,
    PACKET_BYTES = 8 + PACKET_FRAMES * 8,
    PACKET_HEADER = 0x26000000 | (PACKET_BYTES - 4),
    AM824_LABEL = 0x40000000,
    UNITY_Q15 = 32768,
    FIFO_START = 0x2ae0,
    FIFO_END = FIFO_START + 32 * PACKET_BYTES - 4,
    OEM_FIFO_END = FIFO_START + 180 - 4,
    AHB0 = 0x00500000,
    AHB1 = 0x00510000,
    AHB1_SOURCE = 0x00512000,
    FIFO_BANK1 = 1u << 15,
    MAX_QUEUED = 30,
    RATE = 44100,
    TICKS = 24576000,
    CYCLE = TICKS / 8000,
    MAX_PACED_LEAD = 32 * CYCLE,
    INTERVAL = TICKS * PACKET_FRAMES,
    POLL_LIMIT = 4096,
};

static struct av_packet {
    uint32_t header, timestamp;
    uint32_t samples[2 * PACKET_FRAMES];
} sdram_packet __attribute__((section(".av_buffers"), aligned(32)));

_Static_assert(sizeof sdram_packet == PACKET_BYTES, "AV packet layout");
_Static_assert(FIFO_END < 0x10000, "FIFO fits AHB0");
_Static_assert(AHB1_SOURCE + PACKET_BYTES <= AHB1 + FIFO_START &&
               AHB1 + FIFO_END + 4 <= 0x00514000, "AHB1 test buffers before MACB");

static struct nx_av_dma_stats stats;
static bool active, failed, scheduled;
static unsigned profile;
static uint32_t first_override, next_override, paced_first, paced_lead, offered_lead;
static unsigned offered;
static uint32_t next_timestamp, remainder;
static uint32_t ahb_last, ahb_time, ahb_fraction;

static bool uses_ahb1_fifo(unsigned id)
{
    return id == NX_AV_DMA_AHB1_FIFO || id == NX_AV_DMA_AHB1_BOTH;
}

bool nx_av_dma_profile(unsigned id)
{
    if (active || id >= NX_AV_DMA_PROFILE_COUNT) return false;
    /* H03's uncached AHB1 range is [0x00510000,0x00517c00). MACB
     * defaults to 0x00514000. Refuse an overlapping custom layout. */
#ifdef NX_BOARD_ETH_DMA_BASE
    if (uses_ahb1_fifo(id) && NX_BOARD_ETH_DMA_BASE < AHB1 + FIFO_END + 4)
        return false;
    if (id == NX_AV_DMA_AHB1 && NX_BOARD_ETH_DMA_BASE < AHB1_SOURCE + PACKET_BYTES)
        return false;
#endif
    profile = id;
    first_override = next_override = 0;
    return true;
}

bool nx_av_dma_timing(unsigned first_ticks, unsigned next_ticks)
{
    /* The original FIFO can also use explicit timing. The 180-byte
     * descriptor still limits it to two complete packets in flight. */
    if (active || (profile < NX_AV_DMA_PACED_1MS && profile != NX_AV_DMA_OEM_FIFO) ||
        first_ticks < CYCLE ||
        first_ticks > next_ticks || next_ticks > MAX_PACED_LEAD)
        return false;
    first_override = first_ticks;
    next_override = next_ticks;
    return true;
}

static volatile struct av_packet *packet_source(void)
{
    return (profile == NX_AV_DMA_AHB1 || profile == NX_AV_DMA_AHB1_BOTH) ?
        (volatile struct av_packet *)(uintptr_t)AHB1_SOURCE : &sdram_packet;
}

static unsigned fast_channel(void)
{
    /* H03 0x6021ade8 allocates ARM fast-access channels 0 through 15. */
    return profile == NX_AV_DMA_FAST1 ? FAST1 : FAST0;
}

static void barrier(void)
{
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(0) : "memory");
}

static bool fault(void)
{
    if (!failed) ++stats.errors;
    failed = true;
    return false;
}

static uint32_t wrap(uint32_t value)
{
    return value >= TICKS ? value - TICKS : value;
}

/* H03 0x601ccbf0 and 0x601c8d0c read the linear 25-bit counters.
 * Prefer the port's 1394 domain. For bring-up, an AHB-derived timeline
 * still permits probing the FIFO if both linear counters are stopped. */
static bool choose_clock(void)
{
    static const uint32_t counters[] = {0xe001b004, 0xe001b024, 0xffff0230};
    for (unsigned i = 0; i < sizeof counters / sizeof counters[0]; ++i) {
        if (paced_lead && i != 0) continue;
        if (profile == NX_AV_DMA_ETH && i != 1) continue;
        uint32_t first = REG(counters[i]);
        for (unsigned trial = 0; trial < 256; ++trial) {
            uint32_t now = REG(counters[i]);
            if (now == first || (i < 2 && (now & 0x1ffffffu) >= TICKS))
                continue;
            stats.clock = counters[i];
            ahb_last = now;
            ahb_time = ahb_fraction = 0;
            return true;
        }
    }
    return false;
}

static uint32_t timestamp(void)
{
    uint32_t now = REG(stats.clock);
    if (stats.clock != UINT32_C(0xffff0230))
        return wrap(now & 0x1ffffffu);
    /* 74.9568 MHz AHB -> 24.576 MHz. Preserve the fractional ticks. */
    uint32_t delta = (now - ahb_last) % 74956800u;
    ahb_last = now;
    uint32_t scaled = delta * 20u + ahb_fraction;
    ahb_fraction = scaled % 61u;
    ahb_time = wrap(ahb_time + scaled / 61u);
    return ahb_time;
}

static unsigned packets_in_fifo(void)
{
    /* WARP dmaNrPacketsReady, offsets 0xcc-0x10c. The consumer may be
     * partway through a packet, so never reuse all 32 counter values. */
    stats.last_status = DMA(DESCRIPTOR + 0x18);
    return ((stats.last_status >> 13) - stats.last_status) & 31u;
}

bool nx_av_dma_init(unsigned rate)
{
    return nx_av_dma_init_with_lead(rate, 0);
}

bool nx_av_dma_init_with_lead(unsigned rate, unsigned min_lead_ticks)
{
    /* H03 0x601189bc starts eight 1394 cycles ahead. The other delays
     * probe the valid presentation window in whole 125 us cycles. */
    static const uint8_t cycles[NX_AV_DMA_PROFILE_COUNT] = {
        [NX_AV_DMA_PACED_1MS] = 8, [NX_AV_DMA_PACED_500US] = 4,
        [NX_AV_DMA_PACED_2MS] = 16, [NX_AV_DMA_PACED_4MS] = 32,
        [NX_AV_DMA_PACED_250US] = 2, [NX_AV_DMA_PACED_125US] = 1,
    };
    if (active || rate != RATE || min_lead_ticks > MAX_PACED_LEAD) return false;
    stats = (struct nx_av_dma_stats){0};
    failed = scheduled = false;
    offered = 0;
    paced_lead = next_override ? next_override : cycles[profile] * CYCLE;
    paced_first = first_override ? first_override : paced_lead;
    if (paced_lead && paced_lead < min_lead_ticks) paced_lead = min_lead_ticks;
    if ((PTU(0x20) & 0x7fu) != CONTEXT || !choose_clock())
        return fault();

    REG(0xe0007028) |= 1u << 2; /* TgDmaClkEn, 0x601bcf4c */
    barrier();
    stats.gate = REG(0xe0007028);
    if (!(stats.gate & (1u << 2))) return fault();
    /* H03 0x601bcaa0–0x601bcad4. Standalone exclusively owns Chekov.
     * Reset its engine and the three front ends, leaving MACB, CTR
     * and the running AV clocks alone. */
    REG(0xe0007020) = DMA_RESET;
    barrier();
    for (unsigned i = 0; i < 128; ++i) __asm__ volatile("nop");
    REG(0xe0007024) = DMA_RESET;
    barrier();
    if (REG(0xe0007020) & DMA_RESET) return fault();
    stats.last_fast = DMA(fast_channel());
    if (stats.last_fast & TRIGGER) return fault();

    /* H03 0x601f5e3c, client map at 0x602b1258. ctrlGeneralSet is
     * write-one-to-set. H03 sets 5 at 0x601f6026, the running context
     * reads back 0xd. Start with the complete observed state. */
    DMA(0x10) = profile == NX_AV_DMA_CTRL5 ? 5 : 0x0d;
    DMA(0x5c) = 0;
    DMA(0x60) = 1;
    DMA(0x30) = 0xc00;
    DMA(0x70) = 0x800;
    DMA(FULL) = CONTEXT_BIT;
    DMA(EMPTY) = CONTEXT_BIT;
    barrier();

    /* 0x6008a7f6 builds this packet FIFO descriptor, 0x601f6258 writes
     * all eight words. Both pointer pairs start at FIFO_START, limits
     * are byte offsets, upper limit includes the final 32-bit word. */
    uint32_t pointers = (FIFO_START << 16) | FIFO_START;
    uint32_t upper = profile == NX_AV_DMA_OEM_FIFO ? OEM_FIFO_END : FIFO_END;
    uint32_t limits = (upper << 16) | FIFO_START;
    /* H03 0x6008a7f6 places the SRAM bank in bit 15 of Max Packet Length. */
    uint32_t max_packet = PACKET_BYTES | (uses_ahb1_fifo(profile) ? FIFO_BANK1 : 0);
    /* H03 0x601f5fc6–0x601f5fda sets all 96 context pairs to identity. */
    for (uint32_t slot = 0; slot < 96; ++slot)
        DMA(0x5000 + slot * 32) = (slot << 16) | slot;
    DMA(DESCRIPTOR + 0x00) = pointers;
    DMA(DESCRIPTOR + 0x04) = 0xb4000001;
    DMA(DESCRIPTOR + 0x08) = (uint32_t)(uintptr_t)packet_source();
    DMA(DESCRIPTOR + 0x0c) = 0;
    DMA(DESCRIPTOR + 0x10) = pointers;
    DMA(DESCRIPTOR + 0x14) = limits;
    DMA(DESCRIPTOR + 0x18) = 0x20200080;
    DMA(DESCRIPTOR + 0x1c) = max_packet;
    barrier();
    active = true;
    stats.lookup = DMA(LOOKUP);
    stats.limits = DMA(DESCRIPTOR + 0x14);
    stats.max_packet = DMA(DESCRIPTOR + 0x1c);
    if (stats.lookup != ((CONTEXT << 16) | CONTEXT) ||
        stats.limits != limits ||
        stats.max_packet != max_packet || packets_in_fifo())
        return fault();

    DMA(FULL + 0x10) = CONTEXT_BIT;
    barrier();
    return nx_av_dma_poll();
}

bool nx_av_dma_poll(void)
{
    offered = 0;
    if (!active || failed) return !failed;
    stats.last_fill = PTU(0x820);
    if (PTU(0xc24) & 1u) return fault();
    if (!paced_lead && scheduled && !packets_in_fifo() && (DMA(EMPTY) & CONTEXT_BIT) &&
        (PTU(0x800) & PORT4)) {
        scheduled = false;
    }
    return true;
}

static unsigned paced_slots(unsigned slots)
{
    /* Reading an empty FIFO says nothing about the presentation time.
     * The PTU can consume an entire packet before WrPkt is observed. */
    if (!scheduled) return 1;
    offered_lead = wrap(next_timestamp + TICKS - timestamp());
    if (offered_lead > TICKS / 2) return 1;
    if (offered_lead > paced_lead) return 0;
    /* Count a bounded burst after a scheduling gap. Keep the fractional
     * part from 196608000/44100, including across the one-second wrap. */
    unsigned n = 1;
    while (n < slots) {
        uint32_t delta = n * (INTERVAL / RATE) + (remainder + n * (INTERVAL % RATE)) / RATE;
        if (offered_lead + delta > paced_lead) break;
        /* Reserve room in an adjustable burst for a fresh first lead
         * if a scheduling gap occurs between writable() and write(). */
        if (first_override + delta > paced_lead) break;
        ++n;
    }
    return n;
}

int nx_av_dma_writable(void)
{
    offered = 0;
    if (!active || failed) return -1;
    /* H03's 180-byte FIFO at 0x2ae0..0x2b93 holds two whole packets. */
    unsigned capacity = profile == NX_AV_DMA_OEM_FIFO ? 2 : MAX_QUEUED;
    unsigned queued = packets_in_fifo();
    if (queued >= capacity || (DMA(FULL) & CONTEXT_BIT)) return 0;
    unsigned slots = capacity - queued;
    if (paced_lead) slots = paced_slots(slots);
    offered = slots * PACKET_FRAMES;
    return (int)offered;
}

/* Bit 11 acknowledges the fast request. Require the FIFO's five-bit
 * WrPkt to advance separately, even when the PTU immediately consumes
 * the packet. One outstanding request keeps wrap unambiguous. */
static bool submit(uint32_t source)
{
    uint32_t expected = (DMA(DESCRIPTOR + 0x18) + (1u << 13)) & WRITE_COUNT;
    unsigned channel = fast_channel();
    bool complete = false;
    barrier();
    DMA(DESCRIPTOR + 8) = source;
    barrier();
    DMA(channel) = TRIGGER | CONTEXT;
    barrier();
    for (unsigned i = 0; i < POLL_LIMIT; ++i) {
        stats.last_fast = DMA(channel);
        stats.last_status = DMA(DESCRIPTOR + 0x18);
        if (!(stats.last_fast & TRIGGER) &&
            (stats.last_status & WRITE_COUNT) == expected) {
            complete = true;
            break;
        }
    }
    if (!stats.packets) {
        /* H03 os mseg confirms both uncached SRAM windows. Snapshot only
         * the known first slot, never a hardware-provided pointer. */
        uint32_t fifo = (uses_ahb1_fifo(profile) ? AHB1 : AHB0) + FIFO_START;
        stats.first_status = stats.last_status;
        stats.first_ptr = DMA(DESCRIPTOR + 0x10);
        stats.first_source = DMA(DESCRIPTOR + 8);
        stats.first_expected = next_timestamp;
        stats.first_header = REG(fifo);
        stats.first_timestamp = REG(fifo + 4);
        stats.first_sample = REG(fifo + 8);
    }
    if (!complete) ++stats.stalls;
    return complete;
}

static uint32_t pcm_word(int32_t sample, unsigned gain, bool fine)
{
    /* H03 0x60118cf8–0x60118e78 labels each route with 0x40. S16
     * times Q15 fits in uint32_t, including the rounding term.
     * Round magnitudes so half steps go away from zero on both sides. */
    uint32_t product = (uint32_t)(sample < 0 ? -sample : sample) * gain;
    uint32_t value = fine ? (product + 64u) >> 7 : ((product + 16384u) >> 15) << 8;
    if (sample < 0) value = 0u - value;
    return AM824_LABEL | (value & 0x00ffffffu);
}

static void check_pcm(const int16_t *samples, unsigned gain, bool fine)
{
    /* Derive offsets from the number of confirmed packets, never from
     * an MMIO pointer. The short ring wraps inside every third packet
     * of a five-packet cycle. Compare the write pointer after WrPkt. */
    enum { SHORT_BYTES = OEM_FIFO_END + 4 - FIFO_START };
    bool short_ring = profile == NX_AV_DMA_OEM_FIFO;
    uint32_t base = uses_ahb1_fifo(profile) ? AHB1 : AHB0;
    uint32_t end = (short_ring ? OEM_FIFO_END : FIFO_END) + 4;
    uint32_t pos = FIFO_START + (short_ring ?
        (stats.packets % 5u) * PACKET_BYTES % SHORT_BYTES :
        (stats.packets & 31u) * PACKET_BYTES);
    uint32_t next = pos + PACKET_BYTES;
    if (next >= end) next -= end - FIFO_START;
    bool valid = (DMA(DESCRIPTOR + 0x10) & 0xffffu) == next;
    if (!valid) stats.pcm_bad |= 1u << 18;
    else {
        if (REG(base + pos) != PACKET_HEADER) stats.pcm_bad |= 1u << 16;
        if (REG(base + pos + 4) != next_timestamp) stats.pcm_bad |= 1u << 17;
    }
    stats.pcm_seq = stats.packets + 1u;
    stats.pcm_gain = gain;
    stats.pcm_bits = fine ? 24u : 16u;
    int peak = -1;
    pos += 8;
    for (unsigned i = 0; i < 2 * PACKET_FRAMES; ++i) {
        if (pos == end) pos = FIFO_START;
        uint32_t expected = pcm_word(samples[i], gain, fine);
        uint32_t actual = valid ? REG(base + pos) : 0;
        if (valid && actual != expected) stats.pcm_bad |= 1u << i;
        int magnitude = samples[i] < 0 ? -samples[i] : samples[i];
        if (magnitude > peak) {
            peak = magnitude;
            stats.pcm_s16 = (uint16_t)samples[i];
            stats.pcm_expected = expected;
            stats.pcm_actual = actual;
            stats.pcm_offset = pos;
        }
        pos += 4;
    }
}

static bool send_packet(const int16_t *samples, unsigned gain, bool fine)
{
    /* H03 0x600b2230–0x600b2294: SYT plus eight stereo frames. The
     * sync word itself is excluded from its encoded byte count. */
    volatile struct av_packet *packet = packet_source();
    packet->header = PACKET_HEADER;
    uint32_t signal = 0;
    for (unsigned i = 0; i < 2 * PACKET_FRAMES; ++i) {
        uint32_t word = pcm_word(samples[i], gain, fine);
        packet->samples[i] = word;
        signal |= word;
    }

    /* Date the first packet after filling its samples. With a short
     * capture window, recheck CTR just before submission in case the
     * producer paused after writable() or between packets in a burst. */
    uint32_t now = 0;
    if (first_override) {
        now = timestamp();
        if (scheduled) offered_lead = wrap(next_timestamp + TICKS - now);
    }
    bool restart = !scheduled || (paced_lead && offered_lead > TICKS / 2);
    if (restart) {
        /* H03 0x601189bc adds 24576 ticks to RTPTimeService's linear CTR. */
        uint32_t lead = profile == NX_AV_DMA_LEAD_2MS ? TICKS / 500 : TICKS / 1000;
        if (paced_lead) lead = paced_first;
        if (!first_override) now = timestamp();
        next_timestamp = wrap(now + lead);
        offered_lead = lead;
        remainder = 0;
        scheduled = true;
    }
    packet->timestamp = next_timestamp;

    /* H03 0x60018fa0 submits a direct ARM pointer. */
    if (!submit((uint32_t)(uintptr_t)packet)) return fault();
    /* No extra FIFO reads between changes. Skip silent preroll and the
     * forced-silence ETH diagnostic. An actual zero gain checks mute. */
    if ((stats.pcm_gain != gain || stats.pcm_bits != (fine ? 24u : 16u)) &&
        (signal != AM824_LABEL || (!gain && profile != NX_AV_DMA_ETH)))
        check_pcm(samples, gain, fine);
    if (restart && stats.packets) {
        ++stats.underruns;
        if (paced_lead) ++stats.slips;
    }
    if (paced_lead) {
        if (!stats.packets || offered_lead < stats.min_lead) stats.min_lead = offered_lead;
        if (offered_lead > stats.max_lead) stats.max_lead = offered_lead;
    }
    ++stats.packets;
    stats.frames += PACKET_FRAMES;
    stats.last_timestamp = next_timestamp;
    remainder += INTERVAL % RATE;
    uint32_t delta = INTERVAL / RATE + (remainder >= RATE);
    next_timestamp = wrap(next_timestamp + delta);
    offered_lead += delta;
    if (remainder >= RATE) remainder -= RATE;
    return true;
}

int nx_av_dma_write_pcm(const int16_t *samples, unsigned frames, unsigned gain_q15, bool fine)
{
    /* Single producer: once offered, space cannot shrink until this CPU
     * submits. Poll expires the offer. */
    int available = paced_lead && offered ? (int)offered : nx_av_dma_writable();
    offered = 0;
    if (!samples || gain_q15 > UNITY_Q15 || available < 0 ||
        frames > (unsigned)available || frames % PACKET_FRAMES)
        return 0;
    if (profile == NX_AV_DMA_ETH) gain_q15 = 0;
    for (unsigned i = 0; i < frames; i += PACKET_FRAMES) {
        if (!send_packet(samples + 2 * i, gain_q15, fine)) return 0;
    }
    return 1;
}

int nx_av_dma_write(const int16_t *samples, unsigned frames)
{
    return nx_av_dma_write_pcm(samples, frames, UNITY_Q15, false);
}

int nx_av_dma_drained(void)
{
    if (!active || failed) return -1;
    if (packets_in_fifo() || !(DMA(EMPTY) & CONTEXT_BIT) || !(PTU(0x800) & PORT4)) return 0;
    if (paced_lead && scheduled) {
        uint32_t ahead = wrap(next_timestamp + TICKS - timestamp());
        if (ahead && ahead <= TICKS / 2) return 0;
    }
    return 1;
}

void nx_av_dma_stop(void)
{
    if (active) {
        DMA(fast_channel()) &= ~TRIGGER;
        barrier();
        DMA(FULL) = CONTEXT_BIT;
        DMA(EMPTY) = CONTEXT_BIT;
        barrier();
    }
    offered = 0;
    active = failed = scheduled = false;
}

const struct nx_av_dma_stats *nx_av_dma_metrics(void)
{
    return &stats;
}
