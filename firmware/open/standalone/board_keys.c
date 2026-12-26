#include "board_keys.h"
#include "board.h"
#include "../platform/ir_frame.h"

static volatile uint32_t *const gpio = (volatile uint32_t *)UINT32_C(0xffff0400);
static volatile uint32_t *const counter_enable = (volatile uint32_t *)UINT32_C(0xffff0200);
static const volatile uint32_t *const counter = (volatile uint32_t *)UINT32_C(0xffff0230);

enum {
    GPIO_INPUT = 0, GPIO_OUTPUT = 1, GPIO_HIGH = 2, GPIO_LOW = 3,
    IR_PIN = 1u << 6, FRONT_DATA = 1u << 10,
    FRONT_CLOCK = 1u << 11, FRONT_LATCH = 1u << 12,
    FRONT_BITS = 24, AHB_HZ = 74956800, COUNTER_ENABLE = 0x1000,
    IR_RELEASE_MS = 180, KEY_HOLD_MS = 600, IR_REPEAT_MS = 110, IR_GAP_MS = 24,
    IR_NEW_TAP_MS = 135,
    IR_QUEUE_SIZE = 8, KEY_QUEUE_SIZE = 32,
};

enum front_phase { FRONT_IDLE, FRONT_LOAD, FRONT_LOW, FRONT_HIGH, FRONT_UNLOAD, FRONT_END };
enum ir_phase { IR_IDLE, IR_LEADER_MARK, IR_LEADER_SPACE, IR_MARK, IR_SPACE, IR_END, IR_REPEAT_END };

struct key_event {
    int code;
    enum nx_press type;
};

struct ir_frame {
    uint32_t bits;
    uint32_t tick;
    bool repeat;
};

static struct {
    bool initialized;
    struct {
        enum front_phase phase;
        uint32_t tick, bits, last, active, held;
        uint32_t pressed_at[FRONT_BITS];
        unsigned bit;
        bool have_last;
    } front;
    struct {
        bool ready, high, hold_sent, frame_seen, auto_repeat;
        enum ir_phase phase;
        uint32_t edge_tick, bits, received_at, pressed_at, repeated_at;
        uint32_t leader_mark, leader_space, mark_ticks;
        unsigned bit, edges;
        int key;
        struct ir_frame frames[IR_QUEUE_SIZE];
        unsigned head, tail;
    } ir;
    struct key_event events[KEY_QUEUE_SIZE];
    unsigned head, tail;
} keys;

#ifdef NX_BOARD_IR_DIAG
enum { IR_DIAG_THRESHOLD = AHB_HZ / 2000u }; /* rounded down from 500 us */

struct ir_gap_stats {
    uint32_t max_gap, over_threshold, mixed_over_threshold;
};

static struct {
    enum nx_keys_ir_phase phase;
    bool have_sample, mixed, mixed_group;
    uint32_t last_sample, segment_start, gaps;
    uint32_t elapsed[NX_KEYS_IR_PHASES];
    struct ir_gap_stats stats[NX_KEYS_IR_PHASES], wlan;
} ir_diag;

static enum nx_keys_ir_phase ir_phase_group(enum nx_keys_ir_phase phase)
{
    return phase >= NX_KEYS_IR_WLAN_RX ? NX_KEYS_IR_WLAN : phase;
}

enum nx_keys_ir_phase nx_keys_ir_phase_set(enum nx_keys_ir_phase phase)
{
    enum nx_keys_ir_phase previous = ir_diag.phase;
    if (previous != phase) {
        if (ir_diag.have_sample) {
            uint32_t now = *counter;
            ir_diag.elapsed[previous] += now - ir_diag.segment_start;
            ir_diag.segment_start = now;
            ir_diag.mixed = true;
            if (ir_phase_group(previous) != ir_phase_group(phase)) ir_diag.mixed_group = true;
        }
        ir_diag.phase = phase;
    }
    return previous;
}

static enum nx_keys_ir_phase dominant_ir_phase(void)
{
    const uint32_t *elapsed = ir_diag.elapsed;
    enum nx_keys_ir_phase group = ir_phase_group(ir_diag.phase);
    uint32_t wlan_ticks = elapsed[NX_KEYS_IR_WLAN];
    for (unsigned i = NX_KEYS_IR_WLAN_RX; i < NX_KEYS_IR_PHASES; ++i)
        wlan_ticks += elapsed[i];

    uint32_t longest = group == NX_KEYS_IR_WLAN ? wlan_ticks : elapsed[group];
    for (unsigned i = 0; i < NX_KEYS_IR_WLAN_RX; ++i) {
        uint32_t ticks = i == NX_KEYS_IR_WLAN ? wlan_ticks : elapsed[i];
        if (ticks > longest) {
            group = i;
            longest = ticks;
        }
    }
    if (group != NX_KEYS_IR_WLAN) return group;

    enum nx_keys_ir_phase phase = ir_phase_group(ir_diag.phase) == NX_KEYS_IR_WLAN
                                 ? ir_diag.phase : NX_KEYS_IR_WLAN;
    if (elapsed[NX_KEYS_IR_WLAN] > elapsed[phase]) phase = NX_KEYS_IR_WLAN;
    for (unsigned i = NX_KEYS_IR_WLAN_RX; i < NX_KEYS_IR_PHASES; ++i)
        if (elapsed[i] > elapsed[phase]) phase = i;
    return phase;
}

static void record_ir_gap(struct ir_gap_stats *stats, uint32_t gap, bool mixed)
{
    if (gap > stats->max_gap) stats->max_gap = gap;
    if (gap > IR_DIAG_THRESHOLD) {
        ++stats->over_threshold;
        if (mixed) ++stats->mixed_over_threshold;
    }
}

static void measure_ir_gap(uint32_t now)
{
    if (ir_diag.have_sample) {
        uint32_t gap = now - ir_diag.last_sample;
        enum nx_keys_ir_phase dominant = ir_diag.phase;
        if (ir_diag.mixed) {
            /* Attribute each GPIO gap to the largest coarse phase first.
             * If WLAN wins, assign that same gap to one WLAN subphase. */
            ir_diag.elapsed[dominant] += now - ir_diag.segment_start;
            dominant = dominant_ir_phase();
            for (unsigned i = 0; i < NX_KEYS_IR_PHASES; ++i) ir_diag.elapsed[i] = 0;
        }
        ++ir_diag.gaps;
        record_ir_gap(&ir_diag.stats[dominant], gap, ir_diag.mixed);
        if (ir_phase_group(dominant) == NX_KEYS_IR_WLAN)
            record_ir_gap(&ir_diag.wlan, gap, ir_diag.mixed_group);
    }
    ir_diag.last_sample = ir_diag.segment_start = now;
    ir_diag.have_sample = true;
    ir_diag.mixed = ir_diag.mixed_group = false;
}

void nx_keys_ir_diag_reset(void)
{
    ir_diag.have_sample = false;
    ir_diag.mixed = ir_diag.mixed_group = false;
    ir_diag.gaps = 0;
    ir_diag.wlan = (struct ir_gap_stats){0};
    for (unsigned i = 0; i < NX_KEYS_IR_PHASES; ++i) {
        ir_diag.elapsed[i] = 0;
        ir_diag.stats[i] = (struct ir_gap_stats){0};
    }
}

void nx_keys_ir_diag_report(void)
{
    static const struct {
        const char *max, *over, *mixed;
        const struct ir_gap_stats *stats;
    } reports[] = {
        {" other_max=", " other_over=", " other_mixed=", &ir_diag.stats[NX_KEYS_IR_OTHER]},
        {" opus_max=", " opus_over=", " opus_mixed=", &ir_diag.stats[NX_KEYS_IR_OPUS]},
        {" wlan_max=", " wlan_over=", " wlan_mixed=", &ir_diag.wlan},
        {" tls_max=", " tls_over=", " tls_mixed=", &ir_diag.stats[NX_KEYS_IR_TLS]},
        {" wlan_ctrl_max=", " wlan_ctrl_over=", " wlan_ctrl_mixed=", &ir_diag.stats[NX_KEYS_IR_WLAN]},
        {" wlan_rx_max=", " wlan_rx_over=", " wlan_rx_mixed=", &ir_diag.stats[NX_KEYS_IR_WLAN_RX]},
        {" wlan_frame_max=", " wlan_frame_over=", " wlan_frame_mixed=", &ir_diag.stats[NX_KEYS_IR_WLAN_FRAME]},
        {" wlan_tx_max=", " wlan_tx_over=", " wlan_tx_mixed=", &ir_diag.stats[NX_KEYS_IR_WLAN_TX]},
    };
    nx_board_uint("IRGAP hz=", AHB_HZ);
    nx_board_uint(" threshold=", IR_DIAG_THRESHOLD);
    nx_board_uint(" gaps=", ir_diag.gaps);
    for (unsigned i = 0; i < sizeof reports / sizeof reports[0]; ++i) {
        nx_board_uint(reports[i].max, reports[i].stats->max_gap);
        nx_board_uint(reports[i].over, reports[i].stats->over_threshold);
        nx_board_uint(reports[i].mixed, reports[i].stats->mixed_over_threshold);
    }
    nx_board_log("\r\n");
}
#endif

/* 13063 dispatcher at 0x600c0a90. Stock ID 10 is Power (bit 9)
 * and IDs 62–66 are the five front presets.
 * Raw diagnostics also report bits for functions outside the current UI. */
static const uint8_t front_key[FRONT_BITS] = {
    [0] = NX_LEFT, [1] = NX_UP, [2] = NX_RIGHT, [3] = NX_DOWN,
    [5] = NX_PREVIOUS, [8] = NX_NEXT, [9] = NXK_POWER, [10] = NX_PLAY, [11] = NX_STOP,
    [6] = NX_PRESET_1, [7] = NX_PRESET_2, [12] = NX_PRESET_3,
    [13] = NX_PRESET_4, [14] = NX_PRESET_5,
};

static void log_raw(const char *label, uint32_t value)
{
    /* A trace of the individual buttons also discloses a masked key. */
    if (nx_page() == NX_EDIT) return;
    const char digits[] = "0123456789abcdef";
    char hex[] = "0x00000000\r\n";
    for (unsigned i = 0; i < 8; ++i)
        hex[9 - i] = digits[(value >> (4 * i)) & 15u];
    nx_board_log(label);
    nx_board_log(hex);
}

static void enqueue(int code, enum nx_press type)
{
    unsigned next = (keys.head + 1) % KEY_QUEUE_SIZE;
    if (code && next != keys.tail) {
        keys.events[keys.head] = (struct key_event){code, type};
        keys.head = next;
    }
}

static bool counter_running(void)
{
    uint32_t first = *counter;
    for (unsigned attempt = 0; attempt < 64; ++attempt) {
        if (*counter != first) return true;
    }
    return false;
}

void nx_keys_init(void)
{
    if (keys.initialized) return;

    /* H03 SpiCommEmulation constructor 0x600bf4ec and IR control 0x600732b8. */
    gpio[GPIO_INPUT] = FRONT_DATA | IR_PIN;
    gpio[GPIO_LOW] = FRONT_CLOCK | FRONT_LATCH;
    gpio[GPIO_OUTPUT] = FRONT_CLOCK | FRONT_LATCH;
    gpio[GPIO_HIGH] = FRONT_CLOCK;

    /* The original IR interrupt timestamps from the same free-running
     * counter used by the board clock fallback. Never reset that counter. */
    if (!counter_running()) *counter_enable = COUNTER_ENABLE;
    keys.ir.ready = counter_running();
    keys.ir.high = (gpio[GPIO_HIGH] & IR_PIN) != 0;
    if (keys.ir.ready) keys.ir.edge_tick = *counter;
    keys.initialized = true;
    nx_board_log(keys.ir.ready ? "Keys: front GPIO10/11/12, IR GPIO6\r\n"
                               : "Keys: front ready, IR counter stalled\r\n");
    log_raw("Keys: GPIO levels ", gpio[GPIO_HIGH]);
}

static void front_frame(uint32_t now)
{
    uint32_t raw = keys.front.bits;
    uint32_t changed = keys.front.have_last ? keys.front.last ^ raw : 0;
    if (!keys.front.have_last || changed) log_raw("Keys: front raw ", raw);
    keys.front.have_last = true;
    keys.front.last = raw;
    /* Check changed buttons and those still eligible for a hold event.
     * Visit low bits first to preserve the order of simultaneous events. */
    uint32_t pending = changed | (keys.front.active & ~keys.front.held);
    while (pending) {
        unsigned i = (unsigned)__builtin_ctz(pending);
        int code = front_key[i];
        uint32_t mask = 1u << i;
        pending &= ~mask;
        if (!code) continue;
        if (changed & mask) {
            keys.front.held &= ~mask;
            /* The V1.4 shift register reports a set bit while held. */
            if (raw & mask) {
                keys.front.active |= mask;
                keys.front.pressed_at[i] = now;
                enqueue(code, NX_PRESS);
            } else if (keys.front.active & mask) {
                keys.front.active &= ~mask;
                enqueue(code, NX_RELEASE);
            }
        } else if (now - keys.front.pressed_at[i] >= KEY_HOLD_MS) {
            keys.front.held |= mask;
            enqueue(code, NX_HOLD);
        }
    }
}

static void front_poll(uint32_t now)
{
    if (now == keys.front.tick) return;
    keys.front.tick = now;

    /* H03 0x60017e5c reads three bytes LSB first. Keep each one-ms wait
     * between transitions, but leave the event loop free during the wait. */
    switch (keys.front.phase) {
    case FRONT_IDLE:
        gpio[GPIO_LOW] = FRONT_CLOCK;
        keys.front.phase = FRONT_LOAD;
        break;
    case FRONT_LOAD:
        gpio[GPIO_HIGH] = FRONT_LATCH;
        keys.front.bits = 0;
        keys.front.bit = 0;
        keys.front.phase = FRONT_LOW;
        break;
    case FRONT_LOW:
        if (gpio[GPIO_HIGH] & FRONT_DATA) keys.front.bits |= 1u << keys.front.bit;
        gpio[GPIO_HIGH] = FRONT_CLOCK;
        ++keys.front.bit;
        keys.front.phase = FRONT_HIGH;
        break;
    case FRONT_HIGH:
        gpio[GPIO_LOW] = FRONT_CLOCK;
        keys.front.phase = keys.front.bit < FRONT_BITS ? FRONT_LOW : FRONT_UNLOAD;
        break;
    case FRONT_UNLOAD:
        gpio[GPIO_LOW] = FRONT_LATCH;
        keys.front.phase = FRONT_END;
        break;
    case FRONT_END:
        gpio[GPIO_HIGH] = FRONT_CLOCK;
        front_frame(now);
        keys.front.phase = FRONT_IDLE;
        break;
    }
}

static uint32_t ticks_ms(unsigned ms)
{
    return ms * (AHB_HZ / 1000u);
}

static bool between_us(uint32_t ticks, unsigned low, unsigned high)
{
    const unsigned ticks_per_ms = AHB_HZ / 1000u;
    return ticks >= low * ticks_per_ms / 1000u && ticks <= high * ticks_per_ms / 1000u;
}

static void receive_ir(uint32_t tick, bool repeat)
{
    keys.ir.frame_seen = true;
    unsigned next = (keys.ir.head + 1) % IR_QUEUE_SIZE;
    if (next != keys.ir.tail) {
        keys.ir.frames[keys.ir.head] = (struct ir_frame){keys.ir.bits, tick, repeat};
        keys.ir.head = next;
    }
}

void nx_keys_sample(void)
{
    if (!keys.ir.ready) return;
    bool high = (gpio[GPIO_HIGH] & IR_PIN) != 0;
#ifdef NX_BOARD_IR_DIAG
    uint32_t now = *counter;
    measure_ir_gap(now);
#endif
    if (high == keys.ir.high) return;
    keys.ir.high = high;
#ifndef NX_BOARD_IR_DIAG
    uint32_t now = *counter;
#endif
    uint32_t elapsed = now - keys.ir.edge_tick;
    keys.ir.edge_tick = now;
    if (!high && (!keys.ir.edges || elapsed >= ticks_ms(IR_GAP_MS))) {
        keys.ir.edges = 1;
        keys.ir.leader_mark = 0;
        keys.ir.leader_space = 0;
        keys.ir.frame_seen = false;
    } else if (keys.ir.edges) {
        ++keys.ir.edges;
        if (keys.ir.edges == 2) keys.ir.leader_mark = elapsed;
        if (keys.ir.edges == 3) keys.ir.leader_space = elapsed;
    }

    /* Invalid pulses end the frame. A falling edge can start a new one. */
    enum ir_phase next = high ? IR_IDLE : IR_LEADER_MARK;
    switch (keys.ir.phase) {
    case IR_IDLE:
        break;
    case IR_LEADER_MARK:
        if (between_us(elapsed, 7800, 10500)) next = IR_LEADER_SPACE;
        break;
    case IR_LEADER_SPACE:
        if (between_us(elapsed, 3600, 5400)) {
            keys.ir.bits = 0;
            keys.ir.bit = 0;
            next = IR_MARK;
        } else if (between_us(elapsed, 1700, 2800)) {
            next = IR_REPEAT_END;
        }
        break;
    case IR_MARK:
        if (between_us(elapsed, 120, 1100)) {
            keys.ir.mark_ticks = elapsed;
            next = IR_SPACE;
        }
        break;
    case IR_SPACE: {
        /* Successive falling edges are 1.125 or 2.25 ms apart. A late
         * rising-edge sample lengthens the mark but shortens its space
         * by exactly the same amount. Reject implausible pulses first. */
        if (!between_us(elapsed, 120, 2400)) break;
        uint32_t period = keys.ir.mark_ticks + elapsed;
        if (between_us(period, 1750, 2800)) {
            keys.ir.bits |= 1u << keys.ir.bit;
        } else if (!between_us(period, 650, 1600)) {
            break;
        }
        ++keys.ir.bit;
        next = keys.ir.bit == 32 ? IR_END : IR_MARK;
        break;
    }
    case IR_END:
    case IR_REPEAT_END:
        if (between_us(elapsed, 120, 1100)) receive_ir(now, keys.ir.phase == IR_REPEAT_END);
        break;
    }
    keys.ir.phase = next;
}

static bool repeat_key(int code)
{
    return code == NX_VOL_UP || code == NX_VOL_DOWN ||
           code == NX_UP || code == NX_DOWN || code == NX_LEFT || code == NX_RIGHT;
}

static bool editor_tap(int code)
{
    return (code >= NX_DIGIT_0 && code <= NX_DIGIT_9) ||
           code == NX_VOL_UP || code == NX_VOL_DOWN || code == NX_PREVIOUS || code == NX_RIGHT;
}

static void ir_release(void)
{
    enqueue(keys.ir.key, NX_RELEASE);
    keys.ir.key = 0;
}

static void ir_poll(void)
{
    if (!keys.ir.ready) return;
    while (keys.ir.head != keys.ir.tail) {
        /* Dispatch a queued press before logging or classifying the next
         * frame. It may have opened the password editor. */
        if (keys.head != keys.tail) return;
        struct ir_frame frame = keys.ir.frames[keys.ir.tail];
        bool editing = nx_page() == NX_EDIT;
        keys.ir.tail = (keys.ir.tail + 1) % IR_QUEUE_SIZE;
        if (keys.ir.key && frame.tick - keys.ir.received_at >= ticks_ms(IR_RELEASE_MS))
            ir_release();
        if (!frame.repeat) {
            log_raw("Keys: NEC raw ", frame.bits);
            int code = nx_ir_key(frame.bits);
            if (!code) continue;
            /* This handset sends two or three full NEC frames ~108 ms
             * apart per tap. Measure from the latest frame, including
             * repeats. A fresh tap can still precede the release timeout. */
            if (code != keys.ir.key || (editing && editor_tap(code) &&
                frame.tick - keys.ir.received_at >= ticks_ms(IR_NEW_TAP_MS))) {
                ir_release();
                keys.ir.key = code;
                keys.ir.auto_repeat = repeat_key(code);
                keys.ir.pressed_at = frame.tick;
                keys.ir.repeated_at = frame.tick;
                keys.ir.hold_sent = false;
                enqueue(keys.ir.key, NX_PRESS);
            }
        }
        if (!keys.ir.key) continue;
        /* Right may open or close the editor. Suppress further repeats
         * until release, even if the accepting press changed pages. */
        if (editing && editor_tap(keys.ir.key)) keys.ir.auto_repeat = false;
        keys.ir.received_at = frame.tick;
        uint32_t duration = frame.tick - keys.ir.pressed_at;
        if (!keys.ir.hold_sent && duration >= ticks_ms(KEY_HOLD_MS)) {
            keys.ir.hold_sent = true;
            enqueue(keys.ir.key, NX_HOLD);
        }
        if (keys.ir.auto_repeat && duration >= ticks_ms(300) &&
            frame.tick - keys.ir.repeated_at >= ticks_ms(IR_REPEAT_MS)) {
            keys.ir.repeated_at = frame.tick;
            enqueue(keys.ir.key, NX_PRESS);
        }
    }
    if (!keys.ir.key && !keys.ir.edges) return;
    uint32_t now = *counter;
    if (keys.ir.key && now - keys.ir.received_at >= ticks_ms(IR_RELEASE_MS)) ir_release();
    if (keys.ir.edges && now - keys.ir.edge_tick >= ticks_ms(IR_GAP_MS)) {
        unsigned edges = keys.ir.edges;
        keys.ir.edges = 0;
        if (!keys.ir.frame_seen && edges >= 4) {
            uint32_t mark = keys.ir.leader_mark, space = keys.ir.leader_space;
            log_raw("Keys: IR unparsed edges ", edges);
            log_raw("Keys: IR first low ticks ", mark);
            log_raw("Keys: IR first high ticks ", space);
        }
    }
}

bool nx_keys_poll(int *code, enum nx_press *type)
{
    if (!keys.initialized) return false;
    nx_keys_sample();
    ir_poll();
    front_poll(nx_board_millis(NULL));
    if (keys.head == keys.tail) return false;
    *code = keys.events[keys.tail].code;
    *type = keys.events[keys.tail].type;
    keys.tail = (keys.tail + 1) % KEY_QUEUE_SIZE;
    return true;
}
