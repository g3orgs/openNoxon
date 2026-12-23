#include "board.h"
#include "av_port.h"
#include "av_dma.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct nx_av_dma_stats stats;
static unsigned time_ms, nonzero, silence, stops, min_lead;
static bool active, muted, sync_ready, dma_ready, blocked;
static int16_t block[256 * 2];

void nx_board_log(const char *text) { (void)text; }
uint32_t nx_board_millis(void *context) { (void)context; return time_ms; }

bool nx_av_init(unsigned rate)
{
    assert(rate == 44100 && !active);
    active = muted = true;
    return true;
}
bool nx_av_synced(void) { return sync_ready; }
void nx_av_packet_ready(void) { assert(active && muted && dma_ready); }
bool nx_av_release_dac(void) { assert(muted); return sync_ready; }
void nx_av_report(void) {}
void nx_av_mute(bool value)
{
    assert(active);
    if (!value) assert(sync_ready && silence >= 2208 && dma_ready);
    muted = value;
}
void nx_av_stop(void)
{
    assert(muted && !dma_ready);
    active = false;
    ++stops;
}
bool nx_av_dma_init_with_lead(unsigned rate, unsigned min_lead_ticks)
{
    assert(rate == 44100 && active && muted);
    min_lead = min_lead_ticks;
    dma_ready = true;
    silence = nonzero = 0;
    return true;
}
bool nx_av_dma_poll(void) { return dma_ready; }
int nx_av_dma_writable(void) { return blocked ? 0 : 80; }
int nx_av_dma_write(const int16_t *samples, unsigned frames)
{
    assert(dma_ready && frames && frames % 8 == 0 && frames <= 80);
    for (unsigned i = 0; i < frames; ++i) {
        assert(samples[2*i] == -samples[2*i+1]);
        if (samples[2*i]) {
            assert(!muted && samples[2*i] <= 1024);
            ++nonzero;
        } else ++silence;
    }
    return 1;
}
int nx_av_dma_write_pcm(const int16_t *samples, unsigned frames, unsigned gain_q15, bool fine)
{
    assert(gain_q15 == 32768 && fine);
    return nx_av_dma_write(samples, frames);
}
int nx_av_dma_drained(void) { return 1; }
void nx_av_dma_stop(void) { assert(muted); dma_ready = false; }
const struct nx_av_dma_stats *nx_av_dma_metrics(void) { return &stats; }

static void pump(unsigned count)
{
    while (count--) {
        time_ms += 2;
        nx_board_audio_poll();
    }
}

int main(void)
{
    for (unsigned i = 0; i < 256; ++i) {
        block[2*i] = 1024;
        block[2*i+1] = -1024;
    }
    const struct nx_audio_sink *sink = nx_board_audio_init();
    assert(!sink->start(NULL, 48000));
    assert(sink->start(NULL, 44100));
    for (unsigned i = 0; i < 87; ++i) assert(sink->write(NULL, block, 256));
    pump(32);
    assert(active && muted && !nonzero && nx_board_audio_state() == 0 && min_lead == 0);
    sync_ready = true;
    pump(10);
    assert(muted && !nonzero);
    pump(4);
    assert(nx_board_audio_state() == 1 && !muted && nonzero);
    nx_board_audio_mute(true);
    assert(muted);
    nx_board_audio_mute(false);
    assert(!muted);
    for (unsigned i = 0; i < 200; ++i) {
        if (sink->writable(NULL) >= 256) assert(sink->write(NULL, block, 256));
        pump(2);
    }
    pump(600);
    assert(muted && nx_board_audio_state() == 0);
    assert(sink->write(NULL, block, 11));
    assert(!sink->drained(NULL));
    pump(1);
    assert(sink->drained(NULL));
    sink->stop(NULL);
    assert(!active && muted && stops == 1);

    for (unsigned failure = 0; failure < 2; ++failure) {
        blocked = failure == 1;
        sync_ready = false;
        assert(sink->start(NULL, 44100));
        for (unsigned i = 0; i < 87; ++i) assert(sink->write(NULL, block, 256));
        pump(400);
        assert(nx_board_audio_state() < 0 && muted && !nonzero);
        sink->stop(NULL);
    }
    assert(stops == 3);
    blocked = false;
    sync_ready = true;
    nx_board_audio_buffered(true);
    nx_board_audio_long_lead(true);
    assert(sink->start(NULL, 44100));
    for (unsigned i = 0; i < 172; ++i) assert(sink->write(NULL, block, 256));
    assert(!active);
    assert(sink->write(NULL, block, 256));
    pump(50);
    assert(active && !muted && nonzero && min_lead == 98304);
    sink->stop(NULL);
    /* EOF of a short clip must bypass the larger threshold. */
    assert(sink->start(NULL, 44100));
    assert(sink->write(NULL, block, 135));
    assert(!active && !sink->drained(NULL));
    pump(50);
    assert(sink->drained(NULL) && nonzero);
    sink->stop(NULL);
    nx_board_audio_buffered(false);
    nx_board_audio_long_lead(false);
    assert(sink->start(NULL, 44100));
    for (unsigned i = 0; i < 87; ++i) assert(sink->write(NULL, block, 256));
    assert(active && min_lead == 0);
    sink->stop(NULL);
    puts("PCM queue, silent pre-roll, sync, mute, rebuffer, drain and timeouts passed");
}
