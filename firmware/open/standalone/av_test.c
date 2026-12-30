#include "av_test.h"
#include "board.h"
#include "av_counter.h"
#include "av_dma.h"
#include "av_gpio_test.h"
#include "av_port.h"

/* J1 diagnostics use the normal AV path. The only writable parameters are
 * the fixed profiles below. No settings or test results are written to NOR. */
enum phase { IDLE, BEFORE, NEXT, FEED, AFTER, TONE };
static const struct trial {
    const char *name;
    unsigned profile;
    bool isolated;
} trials[] = {
    {"producer SDRAM", 0, true}, {"producer AHB1", 1, true},
    {"SDRAM", 0, false}, {"AHB1", 1, false}, {"FAST1", 2, false},
    {"ctrl5", 3, false}, {"lead2ms", 4, false}, {"eth-time", 5, false},
    {"short FIFO", 6, false}, {"AHB1 FIFO", 7, false}, {"AHB1 both", 8, false},
    {"common CU", 9, false}, {"PLL select 0", 10, false},
    {"activate first", 11, false},
    {"paced 1ms", 12, false}, {"paced 500us", 13, false},
    {"paced 2ms", 14, false}, {"paced 4ms", 15, false},
    {"paced 250us", 16, false}, {"paced 125us", 17, false},
    {"paced TS range 1", 18, false}, {"paced TS range 2", 19, false},
    {"paced TS range 3", 20, false}, {"paced preload", 21, false},
    {"paced clear on sync", 22, false}, {"paced DCO 256fs", 23, false},
    {"paced early reset", 24, false}, {"paced early reset preload", 25, false},
    {"paced H03 order", 26, false}, {"paced H03 preload", 27, false},
    {"paced H03 preload early reset", 28, false},
    {"digital PLL link4", 29, false}, {"digital PLL link1 preload", 30, false},
    {"digital PLL link0 preload early reset", 31, false},
    {"SDRAM restart", 0, false},
};
enum {
    NO_MATCH = 255, WINDOW = 300, VERIFY_MS = 2200, MAX_POLLS = 12000000,
    SWEEP_BASE = 32, DELAYS = 6, PORTS = 18, SWEEP_COUNT = DELAYS * PORTS,
    OEM_FIFO_EARLY_RESET = SWEEP_BASE + SWEEP_COUNT, OEM_FIFO_PORT_ORDER,
    OEM_ROUTE_OPEN_LOOP, OEM_ROUTE_CSP, TIMING_LIMIT,
};
struct timing {
    unsigned profile, first_us, steady_us, format, word_strobe_delay;
};
/* The five modes that obtained sync on hardware. Try the short capture
 * window first, then raise the steady lookahead without changing cadence. */
static const struct timing qualified_trials[] = {
    {OEM_ROUTE_OPEN_LOOP, 250, 2000, 0, 0},
    {102, 250, 2000, 0, 0}, {138, 250, 2000, 0, 0},
    {102, 250, 500, 0, 0}, {138, 250, 500, 0, 0}, {114, 250, 500, 0, 0}, {120, 250, 500, 0, 0},
    {102, 250, 750, 0, 0}, {138, 250, 750, 0, 0}, {114, 250, 750, 0, 0}, {120, 250, 750, 0, 0},
    {102, 250, 1000, 0, 0}, {138, 250, 1000, 0, 0}, {102, 250, 250, 0, 0}, {138, 250, 250, 0, 0},
    {114, 250, 250, 0, 0}, {120, 250, 250, 0, 0}, {78, 250, 250, 0, 0},
    {102, 225, 450, 0, 0}, {138, 225, 450, 0, 0}, {102, 275, 550, 0, 0}, {138, 275, 550, 0, 0},
};
static struct {
    enum phase phase;
    unsigned index, selected, score, fill, digital, dac, polls;
    uint32_t began, reset_at, synced_since, next_sample, base_frames, measured_at;
    bool released, measuring, dma, tone_enabled, sweep;
    bool verifying, verified, in_service, qualified_batch;
    struct timing candidate, chosen;
    unsigned lost, longest, last_poll, previous_tick, max_gap, audible_at;
} test = {.selected = NO_MATCH};
static const int16_t zeros[128 * 2];

static struct trial current_trial(void)
{
    if (test.verifying) return (struct trial){"continuous", test.candidate.profile, false};
    if (!test.sweep) return trials[test.index];
    return (struct trial){"port x delay", SWEEP_BASE + test.index, false};
}

static bool select_profile(unsigned id)
{
    if (id == OEM_FIFO_EARLY_RESET || id == OEM_FIFO_PORT_ORDER)
        return nx_av_port_profile(id == OEM_FIFO_EARLY_RESET ? 11 : 14) &&
               nx_av_dma_profile(NX_AV_DMA_OEM_FIFO);
    if (id == OEM_ROUTE_OPEN_LOOP || id == OEM_ROUTE_CSP)
        return nx_av_port_profile(id == OEM_ROUTE_OPEN_LOOP ? NX_AV_PORT_OEM_OPEN_LOOP : NX_AV_PORT_OEM_CSP) &&
               nx_av_dma_profile(NX_AV_DMA_PACED_250US);
    if (id >= SWEEP_BASE && id < SWEEP_BASE + SWEEP_COUNT) {
        unsigned pair = id - SWEEP_BASE;
        return nx_av_port_profile(pair / DELAYS) &&
               nx_av_dma_profile(NX_AV_DMA_PACED_1MS + pair % DELAYS);
    }
    if (id >= SWEEP_BASE) return false;
    unsigned port = 0, dma = id;
    if (id >= 18) {
        port = id - 14;
        dma = NX_AV_DMA_PACED_1MS;
    } else if (id >= 12) {
        dma = id - 3;
    } else if (id >= 9) {
        port = id - 8;
        dma = NX_AV_DMA_STANDARD;
    }
    return nx_av_port_profile(port) && nx_av_dma_profile(dma);
}

static bool apply_timing(struct timing t)
{
    return nx_av_port_format(t.format) && nx_av_word_strobe_delay(t.word_strobe_delay) &&
           select_profile(t.profile) &&
           (!t.first_us || nx_av_dma_timing(t.first_us * 3072u / 125u, t.steady_us * 3072u / 125u));
}

void nx_av_test_default(void)
{
    /* The 6921 AV4 route restored the measured level transfer on V1.4. */
    apply_timing(qualified_trials[0]);
}

static void restore_selected(void)
{
    if (test.selected == NO_MATCH || !apply_timing(test.chosen))
        nx_av_test_default();
}

static void word(const char *label, uint32_t value)
{
    char digits[9];
    for (unsigned i = 0; i < 8; ++i) {
        digits[7-i] = "0123456789abcdef"[value & 15u];
        value >>= 4;
    }
    digits[8] = 0;
    nx_board_log(label);
    nx_board_log(digits);
}

static void close_port(void)
{
    nx_av_mute(true);
    if (test.dma) nx_av_dma_stop();
    nx_av_stop();
    test.dma = false;
}

static void snapshot_report(struct nx_av_snapshot s)
{
    word("LIVE ctl=", s.control);
    word(" sync=", s.sync);
    word(" ts_error=", s.ts_error);
    word(" fill=", s.fill);
    word(" gpio=", s.gpio);
    word(" ctr=", s.counter);
    nx_board_uint(" max_poll_gap_ticks=", test.max_gap);
    nx_board_log("\r\n");
}

static void poll_interval(void)
{
#ifdef __arm__
    uint32_t tick = *(volatile uint32_t *)UINT32_C(0xffff0230);
    if (test.polls && tick - test.previous_tick > test.max_gap)
        test.max_gap = tick - test.previous_tick;
    test.previous_tick = tick;
#endif
}

bool nx_av_test_busy(void) { return test.phase != IDLE; }

void nx_av_test_stop(void)
{
    if (!nx_av_test_busy()) return;
    close_port();
    test.verifying = false;
    restore_selected();
    test.phase = IDLE;
    nx_board_log("TEST cancelled\r\n");
}

static void setup_trial(void)
{
    const struct trial trial = current_trial();
    const struct trial *t = &trial;
    struct timing timing = test.verifying ? test.candidate : (struct timing){.profile = t->profile};
    nx_board_uint("TEST #", test.index);
    nx_board_uint(" profile=", t->profile);
    nx_board_log(" ");
    nx_board_log(t->name);
    if (timing.first_us) {
        nx_board_uint(" first_us=", timing.first_us);
        nx_board_uint(" steady_us=", timing.steady_us);
        nx_board_uint(" format=", timing.format);
        nx_board_uint(" ws_delay=", timing.word_strobe_delay);
    }
    if (test.sweep) {
        nx_board_uint(" port_mode=", test.index / DELAYS);
        nx_board_uint(" dma_mode=", NX_AV_DMA_PACED_1MS + test.index % DELAYS);
    }
    nx_board_log("\r\n");
    if (!apply_timing(timing) || !nx_av_init(44100)) {
        nx_board_log("TEST AV init failed\r\n");
        close_port();
        ++test.index;
        return;
    }
    if (test.index == 0) nx_av_counter_report();
    if (t->isolated && !nx_av_hold_output()) {
        nx_board_log("TEST cannot isolate producer\r\n");
        close_port();
        ++test.index;
        return;
    }
    test.dma = true;
    if (!nx_av_dma_init(44100)) {
        nx_board_log("TEST DMA init failed\r\n");
        nx_av_report();
        nx_board_dma_metrics_report();
        nx_board_dma_report();
        nx_board_log("\r\n");
        close_port();
        ++test.index;
        return;
    }
    test.began = nx_board_millis(NULL);
    test.digital = test.dac = test.fill = test.polls = test.next_sample = 0;
    test.lost = test.longest = test.last_poll = test.max_gap = 0;
    test.released = test.measuring = false;
    test.phase = FEED;
}

static void result(const char *reason, uint32_t elapsed)
{
    struct nx_av_snapshot live = nx_av_snapshot();
    const struct trial trial = current_trial();
    const struct trial *t = &trial;
    const struct nx_av_dma_stats *m = nx_av_dma_metrics();
    unsigned span = test.measuring ? elapsed - test.measured_at : 0;
    unsigned rate = span ? (m->frames - test.base_frames) * 1000u / span : 0;
    bool header = m->first_header == 0x26000044 && m->first_timestamp == m->first_expected &&
                  m->first_sample == 0x40000000;
    bool ok = header && !t->isolated && t->profile != NX_AV_DMA_ETH && !m->errors && !m->stalls &&
              rate >= 42000 && rate <= 46200 && elapsed >= WINDOW &&
              test.dac >= 80 && nx_av_synced() && elapsed - test.synced_since >= 80 &&
              (live.control & (1u << 24)) && (live.sync & 1u) &&
              (live.gpio & 0x30u) == 0x10u && !(live.ts_error & 1u) && test.fill;
    if (test.verifying)
        ok = ok && elapsed >= VERIFY_MS && !test.lost && !m->slips && !m->underruns &&
             test.longest >= 2000;
    nx_board_log("TEST ");
    nx_board_log(reason);
    nx_board_uint(" profile=", t->profile);
    nx_board_uint(" ms=", elapsed);
    nx_board_uint(" fps=", rate);
    nx_board_uint(" sync_ms=", test.digital);
    nx_board_uint(" dac_ms=", test.dac);
    nx_board_uint(" maxfill=", test.fill);
    nx_board_uint(" losses=", test.lost);
    nx_board_uint(" continuous_ms=", test.longest);
    nx_board_log(ok ? " PASS\r\n" : " MUTED\r\n");
    snapshot_report(live);
    word("FIFO header=", m->first_header);
    word(" timestamp=", m->first_timestamp);
    word(" expected=", m->first_expected);
    word(" sample=", m->first_sample);
    word(" status=", m->first_status);
    word(" ptr=", m->first_ptr);
    word(" src=", m->first_source);
    nx_board_log(header ? " MATCH\r\n" : " UNCONFIRMED\r\n");
    nx_av_report();
    nx_board_dma_metrics_report();
    nx_board_dma_report();
    nx_board_log("\r\n");
    if (test.verifying) {
        test.verified = ok;
        if (ok) {
            test.selected = t->profile;
            test.chosen = test.candidate;
        }
    } else if (ok) {
        unsigned score = 1u + test.dac + (m->underruns == 0 ? 500 : 0) +
                         (t->profile == 0 ? 5 : 0);
        if (score > test.score) {
            test.selected = t->profile;
            test.chosen = (struct timing){.profile = t->profile};
            test.score = score;
        }
    }
    close_port();
    ++test.index;
    test.phase = NEXT;
}

static void feed(void)
{
    poll_interval();
    uint32_t elapsed = nx_board_millis(NULL) - test.began;
    const struct nx_av_dma_stats *m = nx_av_dma_metrics();
    if (++test.polls > MAX_POLLS) { result("timer timeout", elapsed); return; }
    if (!nx_av_dma_poll()) { result("poll failed", elapsed); return; }
    if (m->last_fill > test.fill) test.fill = m->last_fill;
    int space = nx_av_dma_writable();
    if (space < 0) { result("DMA failed", elapsed); return; }
    bool isolated = !test.verifying && !test.sweep && trials[test.index].isolated;
    if (isolated) {
        if (m->packets || elapsed >= 20) { result("producer", elapsed); return; }
        space = space < 8 ? 0 : 8;
    }
    if (space > 128) space = 128;
    if (space) {
        bool first = !m->packets;
        if (!nx_av_dma_write(zeros, (unsigned)space)) {
            result("write failed", elapsed);
            return;
        }
        if (first && !isolated) nx_av_packet_ready();
    }
    if (test.released && elapsed - test.reset_at > 20) {
        if (nx_av_synced()) {
            if (!test.last_poll) test.last_poll = elapsed;
            if (elapsed - test.last_poll > test.longest) test.longest = elapsed - test.last_poll;
        } else if (test.last_poll) {
            ++test.lost;
            test.last_poll = 0;
        }
    }
    if (elapsed < test.next_sample) return;
    test.next_sample = elapsed + 1;
    if (!test.measuring && elapsed >= 50) {
        test.base_frames = m->frames;
        test.measured_at = elapsed;
        test.measuring = true;
    }
    if (nx_av_digital_sync()) {
        ++test.digital;
        if (!test.released && elapsed >= 50 && m->frames >= 2208 && nx_av_release_dac()) {
            test.released = true;
            test.reset_at = elapsed;
        }
    }
    if (test.released && elapsed - test.reset_at > 20 && nx_av_synced()) ++test.dac;
    else test.synced_since = elapsed;
    if (test.verifying && elapsed >= WINDOW && (!test.released || test.lost || m->slips)) {
        result("early exit", elapsed);
    } else if (elapsed >= (test.verifying ? VERIFY_MS : WINDOW)) {
        result("window", elapsed);
    }
}

/* Triangle, 441 Hz, peak 300/32768. Ramp both ends. This separate test
 * never uses the speaker until the silent tests have selected a profile. */
static void tone_poll(void)
{
    poll_interval();
    uint32_t elapsed = nx_board_millis(NULL) - test.began;
    const char *reason = "timer";
    if (++test.polls > MAX_POLLS || elapsed > 2300) goto done;
    reason = "dma_poll";
    if (!nx_av_dma_poll()) goto done;
    int space = nx_av_dma_writable();
    reason = "dma_space";
    if (space < 0) goto done;
    if (elapsed >= 50 && !test.released && nx_av_dma_metrics()->frames >= 2208 &&
        nx_av_release_dac()) {
        test.reset_at = elapsed;
        test.released = true;
    }
    if (test.released && elapsed - test.reset_at > 20 && nx_av_synced()) {
        if (!test.tone_enabled) {
            nx_av_mute(false);
            test.tone_enabled = true;
            test.audible_at = elapsed + 500;
        }
    } else if (test.tone_enabled || elapsed > 400) {
        reason = "sync_or_dac";
        goto done;
    }
    if (space > 128) space = 128;
    if (!space) return;
    int16_t samples[256] = {0};
    if (test.tone_enabled && elapsed >= test.audible_at) {
        if (!test.next_sample) nx_board_log("TEST tone 441 Hz\r\n");
        for (int i = 0; i < space; ++i) {
            unsigned n = test.next_sample++;
            if (n >= 44100) continue;
            unsigned gain = n < 1000 ? n : (n >= 43100 ? 44100 - n : 1000);
            int p = (int)(n % 100);
            int triangle = p < 50 ? p - 25 : 75 - p;
            samples[2*i] = samples[2*i+1] = (int16_t)(12 * triangle * (int)gain / 1000);
        }
    }
    bool first = !nx_av_dma_metrics()->packets;
    reason = "dma_write";
    if (!nx_av_dma_write(samples, (unsigned)space)) goto done;
    if (first) nx_av_packet_ready();
    if (test.next_sample < 44544) return;
    reason = "complete";
done:
    {
        struct nx_av_snapshot live = nx_av_snapshot();
        nx_av_mute(true);
        nx_board_log("TEST tone reason=");
        nx_board_log(reason);
        nx_board_log("\r\n");
        snapshot_report(live);
        nx_board_log("DMA");
        nx_board_dma_metrics_report();
        nx_board_log("\r\n");
    }
    close_port();
    nx_board_uint("TEST tone end frames=", test.next_sample);
    nx_board_log("\r\n");
    test.phase = IDLE;
}

void nx_av_test_begin(bool tone)
{
    if (nx_av_test_busy() || !nx_board_cache_start()) return;
    if (tone) {
        if (test.selected == NO_MATCH || !test.verified) {
            nx_board_log("TEST tone blocked: no verified profile\r\n");
            return;
        }
        if (!apply_timing(test.chosen) || !nx_av_init(44100)) return;
        test.dma = true;
        if (!nx_av_dma_init(44100)) { close_port(); return; }
        test.began = nx_board_millis(NULL);
        test.polls = test.next_sample = test.max_gap = 0;
        test.released = test.tone_enabled = false;
        test.phase = TONE;
        return;
    }
    test.selected = NO_MATCH;
    test.sweep = test.verifying = test.verified = test.qualified_batch = false;
    test.index = test.score = 0;
    test.phase = BEFORE;
    nx_board_log("TEST BEGIN muted\r\n");
}

void nx_av_test_sweep(void)
{
    if (nx_av_test_busy()) return;
    nx_av_test_begin(false);
    if (test.phase == BEFORE) test.sweep = true;
}

static void begin_verify(struct timing timing, bool batch)
{
    if (nx_av_test_busy() || !nx_board_cache_start()) return;
    test.index = 0;
    test.candidate = timing;
    test.selected = NO_MATCH;
    test.sweep = test.verified = false;
    test.verifying = true;
    test.qualified_batch = batch;
    test.phase = NEXT;
    nx_board_log("TEST BEGIN muted verification\r\n");
}

void nx_av_test_verify(void)
{
    struct timing timing = test.selected == NO_MATCH ? qualified_trials[0] : test.chosen;
    begin_verify(timing, false);
}

void nx_av_test_qualify(void)
{
    begin_verify(qualified_trials[0], true);
}

bool nx_av_test_command(int byte)
{
    static unsigned fields[5], index, digits;
    static bool collecting, invalid;
    if (byte == '@') {
        collecting = true;
        invalid = false;
        index = digits = 0;
        for (unsigned i = 0; i < sizeof fields / sizeof fields[0]; ++i) fields[i] = 0;
        return true;
    }
    if (!collecting) return false;
    if (byte == 'x' || byte == '!') {
        collecting = false;
        return false;
    }
    if (byte >= '0' && byte <= '9' && digits < 4) {
        fields[index] = fields[index] * 10u + (unsigned)(byte - '0');
        ++digits;
    } else if (byte == ',' && index < 4 && digits) {
        ++index;
        digits = 0;
    } else if (byte == '\r' || byte == '\n') {
        collecting = false;
        if (invalid || index < 2 || !digits || fields[0] < SWEEP_BASE ||
            fields[0] >= TIMING_LIMIT || fields[1] < 125 ||
            fields[2] < fields[1] || fields[2] > 4000 || fields[3] >= NX_AV_I2S_FORMATS ||
            fields[4] >= NX_AV_WS_DELAYS) {
            nx_board_log("TEST timing invalid\r\n");
        } else begin_verify((struct timing){fields[0], fields[1], fields[2], fields[3], fields[4]}, false);
    } else invalid = true;
    return true;
}

/* Keep the diagnostic stack frame out of the regular hardware service path. */
static __attribute__((noinline)) void service_active_test(enum phase phase)
{
    test.in_service = true;
    if (phase == FEED) feed();
    else tone_poll();
    test.in_service = false;
}

void nx_av_test_realtime(void)
{
    enum phase phase = test.phase;
    if ((phase == FEED || phase == TONE) && !test.in_service)
        service_active_test(phase);
}

void nx_av_test_poll(void)
{
    if (test.phase == FEED || test.phase == TONE) { nx_av_test_realtime(); return; }
    if (test.phase == IDLE || !nx_board_log_idle()) return;
    if (test.phase == BEFORE) {
        nx_board_log("TEST GPIO before\r\n");
        nx_av_gpio_test();
        if (nx_av_matrix_prepare()) {
            nx_board_log("TEST GPIO after matrix\r\n");
            nx_av_gpio_test();
        }
        test.phase = NEXT;
    } else if (test.phase == NEXT) {
        if (test.verifying) {
            unsigned count = test.qualified_batch ? sizeof qualified_trials / sizeof qualified_trials[0] : 1;
            if (test.verified || test.index >= count) test.phase = AFTER;
            else {
                if (test.qualified_batch) test.candidate = qualified_trials[test.index];
                setup_trial();
            }
        } else if (test.index < (test.sweep ? SWEEP_COUNT : sizeof trials / sizeof trials[0])) {
            setup_trial();
        } else test.phase = AFTER;
    } else {
        nx_board_log("TEST GPIO after\r\n");
        nx_av_gpio_test();
        nx_av_counter_report();
        nx_board_uint("TEST UART dropped=", nx_board_log_dropped());
        nx_board_log("\r\n");
        if (test.selected != NO_MATCH && apply_timing(test.chosen)) {
            nx_board_uint("TEST selected format=", test.chosen.format);
            nx_board_uint(" ws_delay=", test.chosen.word_strobe_delay);
            nx_board_log("\r\n");
            nx_board_uint("TEST END selected=", test.selected);
            if (test.verified) nx_board_log(" qualified=1");
        } else {
            test.selected = NO_MATCH;
            test.verified = false;
            nx_av_test_default();
            nx_board_log("TEST END selected=none");
        }
        nx_board_log("\r\n");
        test.phase = IDLE;
        test.verifying = false;
    }
}
