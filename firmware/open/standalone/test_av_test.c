#include "av_test.h"
#include "av_counter.h"
#include "av_dma.h"
#include "av_gpio_test.h"
#include "av_port.h"
#include "board.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum fault { NO_FAULT, PROFILE, PORT, ISOLATE, DMA_INIT, DMA_POLL, DMA_SPACE, DMA_WRITE };
enum {
    CAPACITY = 128, PACKET = 8, PORT_VARIANTS = 17,
    PROFILE_COUNT = NX_AV_DMA_PROFILE_COUNT + PORT_VARIANTS,
    TRIALS = PROFILE_COUNT + 3, SWEEP_COUNT = 6 * (1 + PORT_VARIANTS),
    PLL_SELECT_0 = 10,
};

static struct {
    struct nx_av_dma_stats stats;
    enum fault faults[PROFILE_COUNT];
    unsigned profile, port_variant, format, ws_delay, verify, underrun, queued, fraction, profile_count;
    unsigned profiles[TRIALS + 2];
    unsigned gpio_checks, counter_reports, port_stops, dma_stops, unmutes;
    unsigned tone_frames, positive, negative, peak;
    uint32_t now, reset_at, dropped;
    bool cache, log_ready, dac, av, dma_owned, dma, isolated, muted, released, allow_tone, sweep, tuned;
    char log[65536];
    size_t log_size;
} board;

static void reset_board(void)
{
    assert(!nx_av_test_busy());
    memset(&board, 0, sizeof board);
    board.cache = board.log_ready = board.dac = board.muted = true;
}

void nx_board_log(const char *text)
{
    size_t size = strlen(text);
    assert(size < sizeof board.log - board.log_size);
    memcpy(board.log + board.log_size, text, size + 1);
    board.log_size += size;
}

void nx_board_uint(const char *label, uint32_t value)
{
    char digits[11];
    int size = snprintf(digits, sizeof digits, "%lu", (unsigned long)value);
    assert(size > 0 && (size_t)size < sizeof digits);
    nx_board_log(label);
    nx_board_log(digits);
}

uint32_t nx_board_millis(void *context) { (void)context; return board.now; }
uint32_t nx_board_log_dropped(void) { return board.dropped; }
bool nx_board_log_idle(void) { return board.log_ready; }
bool nx_board_cache_start(void) { return board.cache; }
void nx_board_audio_report(void) {}
void nx_board_dma_report(void) {}
void nx_board_dma_metrics_report(void) {}
void nx_av_counter_report(void) { ++board.counter_reports; }
void nx_av_report(void) {}
void nx_av_packet_ready(void) { assert(board.av && board.stats.packets && board.muted); }
bool nx_av_matrix_prepare(void) { return !board.av && !board.dma_owned && board.muted; }

bool nx_av_gpio_test(void)
{
    assert(!board.av && !board.dma_owned && board.muted);
    ++board.gpio_checks;
    return true;
}

bool nx_av_port_profile(unsigned id)
{
    assert(!board.av && !board.dma_owned && board.muted);
    if (id > NX_AV_PORT_OEM_CSP) return false;
    board.port_variant = id;
    return true;
}

bool nx_av_port_format(unsigned id)
{
    assert(!board.av && !board.dma_owned && board.muted && id < NX_AV_I2S_FORMATS);
    board.format = id;
    return true;
}

bool nx_av_word_strobe_delay(unsigned id)
{
    assert(!board.av && !board.dma_owned && board.muted && id < NX_AV_WS_DELAYS);
    board.ws_delay = id;
    return true;
}

bool nx_av_dma_profile(unsigned profile)
{
    assert(profile < NX_AV_DMA_PROFILE_COUNT && !board.av && !board.dma_owned && board.muted);
    if (board.sweep) {
        unsigned pair = board.profile_count < SWEEP_COUNT ? board.profile_count : SWEEP_COUNT - 1;
        assert(board.port_variant == pair / 6);
        assert(profile == NX_AV_DMA_PACED_1MS + pair % 6);
        board.profile = 0;
        ++board.profile_count;
        return true;
    }
    if (board.tuned) {
        board.profile = 0;
        ++board.profile_count;
        return true;
    }
    if (board.port_variant == NX_AV_PORT_OEM_OPEN_LOOP && profile == NX_AV_DMA_PACED_250US) {
        board.profiles[board.profile_count++] = board.profile = 142;
        return true;
    }
    if (board.port_variant > 3) {
        assert(profile == NX_AV_DMA_PACED_1MS);
        profile = 14 + board.port_variant;
    } else if (board.port_variant) {
        assert(profile == NX_AV_DMA_STANDARD);
        profile = 8 + board.port_variant;
    } else if (profile >= 9) profile += 3;
    assert(board.profile_count < sizeof board.profiles / sizeof board.profiles[0]);
    board.profiles[board.profile_count++] = profile;
    if (board.faults[profile] == PROFILE) return false;
    board.profile = profile;
    return true;
}

bool nx_av_init(unsigned rate)
{
    assert(rate == 44100 && !board.av && !board.dma_owned && board.muted);
    if (board.faults[board.profile] == PORT) return false;
    board.av = true;
    return true;
}

bool nx_av_hold_output(void)
{
    assert(board.av && !board.dma_owned && !board.released && board.muted);
    if (board.faults[board.profile] == ISOLATE) return false;
    board.isolated = true;
    return true;
}

bool nx_av_digital_sync(void) { return board.av && board.dma && !board.isolated; }

bool nx_av_release_dac(void)
{
    if (!nx_av_digital_sync() || board.released) return false;
    assert(board.muted && board.stats.frames >= 2208);
    board.released = true;
    board.reset_at = board.now;
    return true;
}

bool nx_av_synced(void)
{
    return nx_av_digital_sync() && board.released && board.dac &&
           (board.verify & (1u << board.profile));
}

struct nx_av_snapshot nx_av_snapshot(void)
{
    bool locked = nx_av_synced();
    return (struct nx_av_snapshot){.control = locked ? 0x01000001 : 1, .sync = locked,
        .fill = locked ? 15 : 0, .gpio = (locked ? 0x10 : 0) | (board.muted ? 0 : 0x20)};
}

bool nx_av_dma_timing(unsigned first, unsigned steady)
{
    assert(!board.dma_owned && first >= 3072 && steady >= first && steady <= 98304);
    return true;
}

void nx_av_mute(bool muted)
{
    if (!muted) {
        assert(board.allow_tone && nx_av_synced() && board.now - board.reset_at > 20);
        ++board.unmutes;
    }
    board.muted = muted;
}

void nx_av_stop(void)
{
    assert(board.muted && !board.dma_owned);
    if (board.av) ++board.port_stops;
    board.av = board.released = board.isolated = false;
}

bool nx_av_dma_init(unsigned rate)
{
    assert(rate == 44100 && board.av && !board.dma_owned && board.muted);
    board.stats = (struct nx_av_dma_stats){0};
    board.queued = board.fraction = 0;
    board.dma_owned = true;
    board.dma = board.faults[board.profile] != DMA_INIT;
    return board.dma;
}

bool nx_av_dma_poll(void)
{
    assert(board.dma && board.av);
    if (!board.isolated && board.faults[board.profile] == DMA_POLL) return false;
    board.stats.last_fill = board.queued / PACKET;
    return true;
}

int nx_av_dma_writable(void)
{
    assert(board.dma && board.av);
    if (!board.isolated && board.faults[board.profile] == DMA_SPACE) return -1;
    return CAPACITY - (int)board.queued;
}

int nx_av_dma_write(const int16_t *samples, unsigned frames)
{
    assert(board.dma && board.av && frames && frames % PACKET == 0);
    assert(board.queued + frames <= CAPACITY);
    if (board.isolated) assert(frames == PACKET && !board.stats.packets);
    if (!board.isolated && board.faults[board.profile] == DMA_WRITE) return 0;
    for (unsigned i = 0; i < frames; ++i) {
        int sample = samples[2*i];
        assert(sample == samples[2*i+1]);
        if (board.muted) {
            assert(!sample);
            continue;
        }
        assert(board.allow_tone && sample >= -300 && sample <= 300);
        unsigned peak = (unsigned)(sample < 0 ? -sample : sample);
        if (!board.positive && !peak) continue;
        if (peak > board.peak) board.peak = peak;
        if (sample > 0) ++board.positive;
        if (sample < 0) ++board.negative;
        ++board.tone_frames;
    }
    board.stats.first_header = 0x26000044;
    board.stats.first_timestamp = board.stats.first_expected = 123456;
    board.stats.first_sample = 0x40000000;
    board.stats.frames += frames;
    board.stats.packets += frames / PACKET;
    board.stats.underruns = (board.underrun >> board.profile) & 1u;
    board.queued += frames;
    return 1;
}

void nx_av_dma_stop(void)
{
    assert(board.dma_owned && board.av && board.muted);
    board.dma_owned = board.dma = false;
    ++board.dma_stops;
}

const struct nx_av_dma_stats *nx_av_dma_metrics(void) { return &board.stats; }

static void step(void)
{
    ++board.now;
    if (board.dma && !board.isolated) {
        board.fraction += 44100;
        unsigned consume = board.fraction / (1000 * PACKET) * PACKET;
        board.fraction %= 1000 * PACKET;
        board.queued -= consume < board.queued ? consume : board.queued;
    }
    nx_av_test_poll();
}

static void finish(void)
{
    for (unsigned i = 0; i < 40000 && nx_av_test_busy(); ++i) step();
    assert(!nx_av_test_busy() && !board.av && !board.dma_owned && board.muted);
}

static void expected_trials(unsigned selected)
{
    unsigned expected[TRIALS + 1] = {0, 1};
    for (unsigned i = 0; i < PROFILE_COUNT; ++i) expected[i + 2] = i;
    expected[TRIALS] = selected;
    assert(board.profile_count == sizeof expected / sizeof expected[0]);
    assert(!memcmp(board.profiles, expected, sizeof expected));
    assert(board.profile == selected);
    assert(board.gpio_checks == 3 && board.counter_reports == 2);
    assert(strstr(board.log, "TEST GPIO before\r\n") && strstr(board.log, "TEST GPIO after\r\n"));
    assert(strstr(board.log, "FIFO header=26000044 timestamp=0001e240 expected=0001e240 sample=40000000"));
    assert(!board.unmutes && !board.tone_frames && !board.released);
}

static void guarded_tone(void)
{
    reset_board();
    nx_av_test_begin(true);
    assert(strstr(board.log, "TEST tone blocked: no verified profile") && !nx_av_test_busy());
    board.cache = false;
    nx_av_test_begin(false);
    assert(!nx_av_test_busy() && !board.profile_count);
}

static void mixed_suite(void)
{
    reset_board();
    board.verify = (1u << NX_AV_DMA_AHB1) | (1u << PLL_SELECT_0) | (1u << NX_AV_DMA_ETH);
    board.underrun = 1u << NX_AV_DMA_AHB1;
    board.faults[NX_AV_DMA_CTRL5] = DMA_INIT;
    board.faults[NX_AV_DMA_LEAD_2MS] = DMA_POLL;
    board.faults[NX_AV_DMA_OEM_FIFO] = DMA_WRITE;
    board.dropped = 7;
    board.log_ready = false;
    nx_av_test_begin(false);
    for (unsigned i = 0; i < 5; ++i) step();
    assert(nx_av_test_busy() && !board.gpio_checks && !board.profile_count);
    board.log_ready = true;
    finish();
    expected_trials(PLL_SELECT_0);
    assert(board.port_stops == TRIALS && board.dma_stops == TRIALS);
    assert(strstr(board.log, "TEST DMA init failed\r\n"));
    assert(strstr(board.log, "TEST poll failed profile=4"));
    assert(strstr(board.log, "TEST write failed profile=6"));
    assert(strstr(board.log, "TEST selected format=0 ws_delay=0\r\nTEST END selected=10\r\n"));
    assert(strstr(board.log, "TEST UART dropped=7\r\n"));
}

static void play_tone(void)
{
    reset_board();
    board.tuned = true;
    board.verify = 1;
    nx_av_test_qualify();
    finish();
    assert(strstr(board.log, "TEST END selected=142 qualified=1\r\n"));
    assert(board.port_stops == 1 && board.unmutes == 0);

    reset_board();
    board.tuned = true;
    board.verify = 1;
    board.allow_tone = true;
    board.now = UINT32_MAX - 30;
    nx_av_test_begin(true);
    assert(nx_av_test_busy() && board.port_variant == NX_AV_PORT_OEM_OPEN_LOOP);
    nx_av_test_begin(false);
    assert(board.profile_count == 1);
    finish();
    assert(board.unmutes == 1 && board.port_stops == 1 && board.dma_stops == 1);
    assert(board.positive > 20000 && board.negative > 20000 && board.peak == 300);
    assert(board.tone_frames > 44000 && board.tone_frames < 44544 + CAPACITY);
    assert(strstr(board.log, "TEST tone 441 Hz\r\n") && strstr(board.log, "TEST tone end frames="));
}

static void stop_tone(void)
{
    reset_board();
    board.tuned = true;
    board.allow_tone = true;
    board.verify = 1;
    nx_av_test_begin(true);
    for (unsigned i = 0; i < 200 && !board.unmutes; ++i) step();
    assert(nx_av_test_busy() && board.unmutes == 1 && !board.muted);
    nx_av_test_stop();
    finish();
    assert(board.port_stops == 1 && board.dma_stops == 1 && board.port_variant == NX_AV_PORT_OEM_OPEN_LOOP);
    assert(strstr(board.log, "TEST cancelled\r\n"));
    nx_av_test_stop();
    assert(board.port_stops == 1 && board.dma_stops == 1);

    reset_board();
    board.tuned = true;
    board.verify = 1;
    board.dac = false;
    nx_av_test_begin(true);
    finish();
    assert(!board.unmutes && !board.tone_frames && board.port_stops == 1 && board.dma_stops == 1);

    reset_board();
    board.tuned = true;
    board.allow_tone = true;
    board.verify = 1;
    nx_av_test_begin(true);
    for (unsigned i = 0; i < 200 && !board.unmutes; ++i) step();
    assert(nx_av_test_busy() && board.unmutes == 1 && !board.muted);
    unsigned frames_at_loss = board.tone_frames;
    board.dac = false;
    step();
    assert(!nx_av_test_busy() && board.muted && board.tone_frames == frames_at_loss);
    assert(board.port_stops == 1 && board.dma_stops == 1);
}

static void repeated_suite(void)
{
    reset_board();
    board.verify = UINT32_MAX;
    nx_av_test_begin(false);
    finish();
    expected_trials(NX_AV_DMA_STANDARD);
    assert(strstr(board.log, "TEST END selected=0\r\n"));

    reset_board();
    board.verify = 1u << NX_AV_DMA_ETH;
    board.faults[NX_AV_DMA_AHB1] = ISOLATE;
    board.faults[NX_AV_DMA_FAST1] = PROFILE;
    board.faults[NX_AV_DMA_CTRL5] = PORT;
    board.faults[NX_AV_DMA_LEAD_2MS] = DMA_SPACE;
    nx_av_test_begin(false);
    finish();
    expected_trials(142);
    assert(board.port_stops == TRIALS - 2 && board.dma_stops == TRIALS - 3);
    assert(strstr(board.log, "TEST cannot isolate producer\r\n"));
    assert(strstr(board.log, "TEST DMA failed profile=4"));
    assert(strstr(board.log, "TEST END selected=none\r\n"));
    nx_av_test_begin(true);
    assert(strstr(board.log, "TEST tone blocked: no verified profile") && !nx_av_test_busy());
}

static void cancel_suite(void)
{
    reset_board();
    nx_av_test_begin(false);
    step();
    step();
    assert(nx_av_test_busy() && board.av && board.dma && board.muted);
    nx_av_test_stop();
    finish();
    assert(board.gpio_checks == 2 && board.port_stops == 1 && board.dma_stops == 1);
    assert(strstr(board.log, "TEST cancelled\r\n") && !strstr(board.log, "TEST END"));
}

static void sweep_suite(void)
{
    reset_board();
    board.sweep = true;
    nx_av_test_sweep();
    while (board.profile_count < SWEEP_COUNT && board.now < 35000) step();
    board.verify = 1;
    finish();
    assert(board.profile_count == SWEEP_COUNT + 1 && board.dma_stops == SWEEP_COUNT &&
           board.port_stops == SWEEP_COUNT);
    assert(strstr(board.log, "TEST END selected=139\r\n"));
    assert(!board.unmutes && !board.tone_frames);
}

static void tune(void)
{
    reset_board();
    board.tuned = true;
    board.verify = 1;
    for (const char *k = "@102,100,750\r"; *k; ++k)
        assert(nx_av_test_command(*k));
    assert(!nx_av_test_busy() && strstr(board.log, "TEST timing invalid\r\n"));
    for (const char *k = "@102,250,750,10\r"; *k; ++k)
        assert(nx_av_test_command(*k));
    assert(!nx_av_test_busy());
    for (const char *k = "@102,250,750,1,10\r"; *k; ++k)
        assert(nx_av_test_command(*k));
    assert(!nx_av_test_busy());
    for (const char *k = "@138,250,750,1,3\r"; *k; ++k)
        assert(nx_av_test_command(*k));
    assert(nx_av_test_busy());
    finish();
    assert(strstr(board.log, "TEST selected format=1 ws_delay=3\r\nTEST END selected=138 qualified=1\r\n"));
    assert(board.port_variant == 17 && board.format == 1 && board.ws_delay == 3);

    reset_board();
    board.tuned = true;
    for (const char *k = "@138,250,750,1,3\r"; *k; ++k)
        assert(nx_av_test_command(*k));
    finish();
    assert(strstr(board.log, "TEST END selected=none\r\n"));
    assert(board.port_variant == NX_AV_PORT_OEM_OPEN_LOOP && board.format == 0 && board.ws_delay == 0 && !board.unmutes);

    reset_board();
    board.tuned = true;
    board.verify = 1;
    for (const char *k = "@141,250,2000,9,8\r"; *k; ++k)
        assert(nx_av_test_command(*k));
    finish();
    assert(strstr(board.log, "TEST selected format=9 ws_delay=8\r\nTEST END selected=141 qualified=1\r\n"));
    assert(board.port_variant == 14 && board.format == 9 && board.ws_delay == 8);

    reset_board();
    board.tuned = true;
    board.verify = 1;
    for (const char *k = "@143,250,2000,0,0\r"; *k; ++k)
        assert(nx_av_test_command(*k));
    finish();
    assert(strstr(board.log, "TEST END selected=143 qualified=1\r\n"));
    assert(board.port_variant == NX_AV_PORT_OEM_CSP);
}

int main(void)
{
    guarded_tone();
    mixed_suite();
    play_tone();
    stop_tone();
    repeated_suite();
    cancel_suite();
    sweep_suite();
    tune();
    puts("AV diagnostics, verified tone, failures and cleanup passed");
}
