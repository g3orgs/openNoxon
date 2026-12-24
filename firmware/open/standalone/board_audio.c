#include "board.h"
#include "av_port.h"
#include "av_dma.h"

/* One producer, one consumer, both in the polling loop. The decoder may
 * yield to the consumer, but the consumer never calls back into libmad.
 * Keep MP3 jitter out of the short hardware packet FIFO. */
enum {
    CAPACITY = 65536, PREBUFFER = 22050, FRAGMENT = 128, PACKET = 8,
    PREROLL = 2208, RAMP = 1024, STALL_MS = 250, SYNC_MS = 750,
    CAPTURE_FRAMES = 128, COPY_FRAMES = 64,
    LONG_DMA_LEAD_TICKS = 98304, /* 4 ms at 24.576 MHz */
    AHB_TICKS_60_US = 4497, AHB_TICKS_120_US = 8994
};
static int16_t pcm[CAPACITY * 2];
static const int16_t silence[FRAGMENT * 2];
static struct audio_output {
    unsigned head, queued, zeros, peak, faded, gaps;
    uint32_t played, began, progress, last_sync, reset_at;
#ifdef __arm__
    uint32_t poll_ticks, polls, max_poll_gap_ticks;
#endif
    bool started, dma, draining, running, failed, waiting, reset_requested;
} output;
static bool muted, long_lead;
static unsigned prebuffer = PREBUFFER;
static bool fine_precision = true;
static unsigned gain_q15 = 32768;
static struct {
    uint32_t first;
    unsigned frames, gain;
    int16_t samples[2 * CAPTURE_FRAMES];
} capture;

void nx_board_uint(const char *label, uint32_t value)
{
    char buf[11];
    char *p = buf + sizeof buf;
    *--p = 0;
    do {
        *--p = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    nx_board_log(label);
    nx_board_log(p);
}

static void hex(const char *label, uint32_t value)
{
    char buf[9];
    for (unsigned i = 0; i < 8; ++i) {
        buf[7 - i] = "0123456789abcdef"[value & 15u];
        value >>= 4;
    }
    buf[8] = 0;
    nx_board_log(label);
    nx_board_log(buf);
}

static void reg(const char *label, uintptr_t address)
{
#ifdef __arm__
    hex(label, *(volatile uint32_t *)address);
#else
    (void)label;
    (void)address;
#endif
}

static void report_clock(void)
{
    reg("\r\nDCO0 rate=", 0xe00071c0);
    reg(" coeff=", 0xe00071c4);
    reg(" control=", 0xe00071c8);
    reg(" gate=", 0xe0007190);
    reg("\r\nDCO3 rate=", 0xe0007340);
    reg(" control=", 0xe0007348);
    reg(" gate=", 0xe0007310);
    reg(" route=", 0xe000701c);
    reg(" LLC=", 0xb3000048);
    reg(" counter=", 0xe001b004);
    reg("\r\nI2S route=", 0xe0007580);
    reg(" bclk=", 0xe0007584);
    reg(" ws=", 0xe0007588);
    reg(" mclk=", 0xe000758c);
    reg(" mask=", 0xe0007590);
    reg(" dir=", 0xffff0400);
    reg(" pins=", 0xffff0408);
    nx_board_log("\r\n");
}

void nx_board_dma_metrics_report(void)
{
    const struct nx_av_dma_stats *m = nx_av_dma_metrics();
    nx_board_uint(" packets=", m->packets);
    nx_board_uint(" stalls=", m->stalls);
    nx_board_uint(" underruns=", m->underruns);
    nx_board_uint(" errors=", m->errors);
    nx_board_uint(" slips=", m->slips);
    nx_board_uint(" min_lead_ticks=", m->min_lead);
    nx_board_uint(" max_lead_ticks=", m->max_lead);
    hex(" desc=", m->last_status);
    hex(" fast=", m->last_fast);
    hex(" ts=", m->last_timestamp);
    hex(" clock=", m->clock);
    if (m->errors) {
        hex(" gate=", m->gate);
        hex(" lookup=", m->lookup);
        hex(" limits=", m->limits);
        hex(" max=", m->max_packet);
    }
    if (m->pcm_expected) {
        hex(" pcm_expected=", m->pcm_expected);
        hex(" pcm_actual=", m->pcm_actual);
        hex(" pcm_offset=", m->pcm_offset);
        hex(" pcm_bad=", m->pcm_bad);
        nx_board_uint(" pcm_seq=", m->pcm_seq);
        nx_board_uint(" pcm_gain=", m->pcm_gain);
        nx_board_uint(" pcm_bits=", m->pcm_bits);
        hex(" pcm_s16=", m->pcm_s16);
    }
}

void nx_board_audio_report(void)
{
    nx_board_uint("AV PCM=", output.played);
    nx_board_uint(" peak=", output.peak);
    nx_board_uint(" queued=", output.queued);
    nx_board_uint(" gaps=", output.gaps);
#ifdef __arm__
    nx_board_uint(" polls=", output.polls);
    nx_board_uint(" max_poll_gap_ticks=", output.max_poll_gap_ticks);
#endif
    nx_board_uint(" gain_q15=", gain_q15);
    nx_board_uint(" bits=", fine_precision ? 24u : 16u);
    nx_board_dma_metrics_report();
    if (output.started) {
        nx_board_uint(" ms=", nx_board_millis(NULL) - output.began);
        reg("\r\nAV port=", 0xe000c000);
        reg(" status=", 0xe000c800);
        reg(" ts_error=", 0xe000c804);
        reg(" sync=", 0xe000c808);
        reg(" flags=", 0xe000cc00);
        reg(" fill=", 0xe0012820);
        reg(" GPIO=", 0xffff0408);
    }
    if (output.dma) nx_board_dma_report();
    nx_board_log("\r\n");
}

void nx_board_dma_report(void)
{
    reg("\r\nDMA flags=", 0xb50047d8);
    reg(" pointers=", 0xb50047d0);
    reg(" PTU=", 0xe0012008);
    reg(" abort=", 0xe0012c24);
    reg(" ctr=", 0xe001b004);
    reg(" empty=", 0xb5000804);
    reg(" full=", 0xb5000824);
    reg(" hs=", 0xb5000900);
    reg("\r\nDMA ctrl=", 0xb5000010);
    reg(" lock=", 0xb5000030);
    reg(" old=", 0xb50047c0);
    reg(" source=", 0xb50047c8);
    reg(" count=", 0xb50047cc);
    reg("\r\nDMA IRQ=", 0xb5000950);
    reg("/", 0xb5000954);
    reg("/", 0xb5000958);
    reg("/", 0xb500095c);
}

static void stop(void *unused)
{
    (void)unused;
    if (output.started) {
        nx_av_mute(true);
        nx_board_audio_report();
        if (output.dma) nx_av_dma_stop();
        nx_av_stop();
        nx_board_log("AV stopped\r\n");
    }
    output.started = output.dma = output.running = output.failed = false;
    output.queued = 0;
}

static int start(void *unused, unsigned rate)
{
    (void)unused;
    if (rate != 44100 || output.started) return 0;
    output = (struct audio_output){0};
    capture.frames = 0;
    nx_board_log("AV PCM 44100 Hz stereo\r\n");
    output.waiting = true;
    return 1;
}

static bool begin(void)
{
    nx_board_log("AV start muted\r\n");
    if (!nx_av_init(44100)) {
        nx_board_log("AV port init failed\r\n");
        report_clock();
        nx_av_stop();
        return false;
    }
    output.started = true;
    report_clock();
    output.began = output.progress = nx_board_millis(NULL);
    if (!nx_av_dma_init_with_lead(44100, long_lead ? LONG_DMA_LEAD_TICKS : 0)) {
        nx_board_log("AV DMA init failed\r\n");
        nx_av_report();
        nx_av_dma_stop();
        return false;
    }
    output.dma = true;
    return true;
}

static void fail(const char *reason)
{
    nx_av_mute(true);
    output.failed = true;
    nx_board_log(reason);
    nx_av_report();
}

void nx_board_audio_poll(void)
{
    if (!output.dma || output.failed) return;
#ifdef __arm__
    uint32_t ticks = *(const volatile uint32_t *)UINT32_C(0xffff0230);
    uint32_t gap = ticks - output.poll_ticks;
    /* A packet lasts 181 us. Limit repeated DMA register reads during
     * buffered playback, using the shorter interval near an empty queue
     * and while rebuffering. The DMA still paces each packet by timestamp. */
    if (prebuffer > PREBUFFER && output.running && !output.draining && output.polls) {
        unsigned interval = !output.waiting && output.queued >= PACKET
                            ? AHB_TICKS_120_US : AHB_TICKS_60_US;
        if (gap < interval) return;
    }
    if (output.poll_ticks && gap > output.max_poll_gap_ticks) output.max_poll_gap_ticks = gap;
    output.poll_ticks = ticks;
    ++output.polls;
#endif
    if (!nx_av_dma_poll()) {
        fail("AV DMA fault\r\n");
        return;
    }
    uint32_t now = nx_board_millis(NULL);
    if (output.running && now - output.last_sync >= 5) {
        if (nx_av_synced()) output.last_sync = now;
        else if (now - output.last_sync >= 100) {
            fail("AV lost sync\r\n");
            return;
        }
    }
    int available = nx_av_dma_writable();
    if (available < 0 || now - output.progress > STALL_MS) {
        fail("AV DMA stalled\r\n");
        return;
    }
    unsigned frames = (unsigned)available;
    if (frames > FRAGMENT) frames = FRAGMENT;
    frames -= frames % PACKET;
    if (!frames) return;

    if (!output.running && !output.reset_requested && output.zeros >= PREROLL) {
        if (nx_av_release_dac()) {
            output.reset_requested = true;
            output.reset_at = now;
        } else if (now - output.began >= SYNC_MS) {
            fail("AV digital sync timeout\r\n");
            return;
        }
    }
    if (!output.running && output.reset_requested && now - output.reset_at > 20) {
        if (nx_av_synced()) {
            output.running = true;
            output.last_sync = now;
            nx_board_log("AV port 4 in sync\r\n");
        } else if (now - output.reset_at >= 100) {
            fail("AV DAC reset or sync timeout\r\n");
            return;
        }
    }
    if (output.waiting && output.running &&
        (output.queued >= prebuffer || output.draining)) {
        output.waiting = false;
        output.faded = 0;
        nx_av_mute(muted);
    }

    if (!output.waiting && output.queued < PACKET && !output.draining) {
        ++output.gaps;
        nx_av_mute(true);
        output.waiting = true;
    }
    if (output.waiting) {
        if (!nx_av_dma_write(silence, frames)) fail("AV silence failed\r\n");
        else if (!output.zeros) nx_av_packet_ready();
        output.zeros += frames;
    } else {
        if (frames > output.queued) frames = output.queued;
        if (frames > CAPACITY - output.head) frames = CAPACITY - output.head;
        frames -= frames % PACKET;
        if (!frames) return;
        int16_t *src = pcm + 2 * output.head;
        for (unsigned i = 0; i < frames && output.faded < RAMP; ++i) {
            ++output.faded;
            for (unsigned c = 0; c < 2; ++c)
                src[2*i+c] = (int16_t)((int)src[2*i+c] * (int)output.faded / RAMP);
        }
        if (!capture.frames && output.played >= 2u * RAMP) {
            capture.first = output.played;
            capture.gain = gain_q15;
        }
        if (output.played >= 2u * RAMP && capture.frames < CAPTURE_FRAMES) {
            unsigned available_frames = CAPTURE_FRAMES - capture.frames;
            if (available_frames > frames) available_frames = frames;
            for (unsigned i = 0; i < 2 * available_frames; ++i)
                capture.samples[2 * capture.frames + i] = src[i];
            capture.frames += available_frames;
        }
        if (!nx_av_dma_write_pcm(src, frames, gain_q15, fine_precision)) {
            fail("AV packet failed\r\n");
            return;
        }
        output.head = (output.head + frames) % CAPACITY;
        output.queued -= frames;
        output.played += frames;
    }
    output.progress = now;
}

int nx_board_audio_state(void)
{
    return output.failed ? -1 : (output.running && !output.waiting);
}

unsigned nx_board_audio_queued(void)
{
    return output.queued;
}

unsigned nx_board_audio_gaps(void)
{
    return output.gaps;
}

uint32_t nx_board_audio_underruns(void)
{
    return output.dma ? nx_av_dma_metrics()->underruns : 0;
}

void nx_board_audio_mute(bool value)
{
    muted = value;
    if (output.dma && !output.failed && !output.waiting) nx_av_mute(muted);
}

void nx_board_audio_buffered(bool buffered)
{
    /* A one-second PCM reserve absorbs Wi-Fi RX bursts and AAC decode
     * spikes. Keep the shorter startup delay for MP3 on direct LAN. */
    if (!output.started) prebuffer = buffered ? 44100u : PREBUFFER;
}

void nx_board_audio_long_lead(bool enabled)
{
    if (!output.started) long_lead = enabled;
}

static int writable(void *unused)
{
    (void)unused;
    return output.failed ? -1 : (int)(CAPACITY - output.queued);
}

static int write_samples(void *unused, const int16_t *samples, unsigned frames)
{
    (void)unused;
    if (output.failed || frames > CAPACITY - output.queued) return 0;
    unsigned position = (output.head + output.queued) % CAPACITY;
    unsigned peak = 0;
    for (unsigned copied = 0; copied < frames;) {
        unsigned count = frames - copied;
        if (count > CAPACITY - position) count = CAPACITY - position;
#ifdef __arm__
        if (count > COPY_FRAMES) count = COPY_FRAMES;
        if (copied) nx_board_service();
#endif
        int16_t *dest = pcm + 2 * position;
        for (unsigned i = 0; i < 2 * count; ++i) {
            int sample = *samples++;
            unsigned level = (unsigned)(sample < 0 ? -sample : sample);
            if (level > peak) peak = level;
            *dest++ = (int16_t)sample;
        }
        copied += count;
        position = (position + count) % CAPACITY;
    }
    peak = (peak * gain_q15 + 16384u) >> 15;
    if (peak > output.peak) output.peak = peak;
    if (output.failed) return 0;
    output.queued += frames;
    return output.started || output.queued < prebuffer || begin();
}

static void set_gain(void *unused, unsigned value)
{
    (void)unused;
    if (value <= 32768) gain_q15 = value;
}

void nx_board_audio_precision(bool fine)
{
    fine_precision = fine;
    nx_board_uint("AV output bits=", fine ? 24 : 16);
    nx_board_log("\r\n");
}

void nx_board_pcm_snapshot(void)
{
    nx_board_uint("AV sample capture first=", capture.first);
    nx_board_uint(" frames=", capture.frames);
    nx_board_uint(" gain_q15=", capture.gain);
    nx_board_log("\r\n");
    for (unsigned i = 0; i < capture.frames; ++i) {
        hex(i % 8 ? " " : "PCM ", (uint32_t)(uint16_t)capture.samples[2*i] << 16 |
                                  (uint16_t)capture.samples[2*i+1]);
        if (i % 8 == 7 || i + 1 == capture.frames) nx_board_log("\r\n");
    }
}

static int drained(void *unused)
{
    (void)unused;
    if (output.failed) return -1;
    if (!output.draining) {
        unsigned pad = (PACKET - output.queued % PACKET) % PACKET;
        if (pad && !write_samples(NULL, silence, pad)) return -1;
        output.draining = true;
        if (!output.started && !begin()) return -1;
    }
    return output.queued ? 0 : nx_av_dma_drained();
}

const struct nx_audio_sink *nx_board_audio_init(void)
{
    static const struct nx_audio_sink sink = {
        .start = start, .writable = writable, .write = write_samples,
        .drained = drained, .stop = stop, .set_gain_q15 = set_gain
    };
    return &sink;
}
