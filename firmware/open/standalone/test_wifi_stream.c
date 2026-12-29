/* Use the production stream callbacks and audio service with a virtual
 * 44.1 kHz DMA clock. Each input byte is delivered in order, as with TCP. */
#define NX_BOARD_WPA2
#define NX_BOARD_WEB
#include "radio.c"
#include "av_port.h"
#include "av_dma.h"

#include <assert.h>
#include <stdio.h>

enum { RATE = 44100, SECONDS = 44, RUN_MS = 37000, FINGERPRINT_FRAMES = 400000 };

static uint8_t input[2 * 1024 * 1024];
static uint32_t now;
static unsigned due, audible_frames, gaps, reserve_at_gap;
static uint64_t fingerprint;
static bool dma_ready, muted, previously_audible, stereo_signal;
static bool lan_carrier;
static unsigned network_stream;
static enum nx_audio_codec codec;
static const struct nx_av_dma_stats dma_stats;
static const struct {
    const char *name;
    enum nx_web_debug_codec debug_codec;
    unsigned source_rate, dma_lead, priority_bytes;
} formats[] = {
    [NX_CODEC_MP3] = {"mp3", NX_WEB_DEBUG_MP3, RATE, 0, 64u * 1024u},
    [NX_CODEC_AAC] = {"aac", NX_WEB_DEBUG_AAC, 48000, 98304, 32u * 1024u},
    [NX_CODEC_OPUS] = {"opus", NX_WEB_DEBUG_OPUS, 48000, 98304, 32u * 1024u},
};

void nx_board_log(const char *text) { (void)text; }
uint32_t nx_board_millis(void *context) { (void)context; return now; }
void nx_board_service(void) { nx_board_audio_poll(); }

int nx_net_stream_is_aac(unsigned request) { assert(request); return codec == NX_CODEC_AAC; }
int nx_net_stream_is_opus(unsigned request) { assert(request); return codec == NX_CODEC_OPUS; }
enum nx_net_stream_transport nx_net_stream_transport(unsigned request)
{
    assert(request == radio.player_request);
    return NX_NET_STREAM_HTTP;
}
struct nx_net_stream_stats nx_net_stream_stats(void)
{
    return (struct nx_net_stream_stats){.ring_bytes = 1460, .window_resends = 2,
                                        .rx_pause_peak_ms = 115};
}
void nx_device_player(unsigned request, int state)
{
    assert(request && (state == NX_PLAYING || (lan_carrier && state == NX_STOPPED)));
    if (lan_carrier) nx_player_result_for(request, state);
}
void nx_net_play(unsigned request, const char *url)
{
    assert(lan_carrier && request && url[0] && !network_stream);
    network_stream = request;
}
void nx_net_stop(unsigned request)
{
    assert(lan_carrier && request);
    network_stream = 0;
}
bool nx_board_cache_profile(unsigned mode) { assert(mode == 1); return true; }
bool nx_board_cache_start(void) { return true; }

bool nx_av_init(unsigned rate) { assert(rate == RATE); return true; }
bool nx_av_synced(void) { return true; }
bool nx_av_release_dac(void) { return true; }
void nx_av_packet_ready(void) { assert(muted); }
void nx_av_report(void) {}
void nx_av_mute(bool value)
{
    if (value && !muted && previously_audible) {
        ++gaps;
        reserve_at_gap = compressed.size;
        stereo_signal = false;
    }
    muted = value;
}
void nx_av_stop(void) {}

bool nx_av_dma_init_with_lead(unsigned rate, unsigned lead)
{
    assert(rate == RATE && lead == formats[codec].dma_lead);
    due = 0;
    dma_ready = muted = true;
    return true;
}
bool nx_av_dma_poll(void) { return dma_ready; }
int nx_av_dma_writable(void) { return (int)due; }
int nx_av_dma_write(const int16_t *samples, unsigned frames)
{
    assert(muted && frames <= due);
    for (unsigned i = 0; i < frames * 2; ++i) assert(!samples[i]);
    due -= frames;
    return 1;
}
int nx_av_dma_write_pcm(const int16_t *samples, unsigned frames, unsigned gain, bool fine)
{
    assert(!muted && frames <= due && gain && fine);
    previously_audible = true;
    for (unsigned i = 0; i < frames * 2; i += 2)
        if (samples[i] > 100 && samples[i + 1] < -100) stereo_signal = true;
    for (unsigned i = 0; i < frames * 2; ++i) {
        if (audible_frames + i / 2 < FINGERPRINT_FRAMES)
            fingerprint = (fingerprint ^ (uint16_t)samples[i]) * UINT64_C(1099511628211);
    }
    audible_frames += frames;
    due -= frames;
    return 1;
}
int nx_av_dma_drained(void) { return 1; }
void nx_av_dma_stop(void) { dma_ready = false; }
const struct nx_av_dma_stats *nx_av_dma_metrics(void) { return &dma_stats; }

/* Time advances independently of the radio's main loop. */
static void clock_poll(void)
{
    if (dma_ready) {
        due += (now + 1) * RATE / 1000 - now * RATE / 1000;
        nx_board_audio_poll();
    }
}

static unsigned key_count, paint_count, key_ready_at, refill_before_rx;
static int queued_key;
static unsigned wlan_at, net_at;
static bool expect_refill_first;
static enum nx_wlan_receive *wlan_receive_probe;

bool nx_keys_poll(int *key, enum nx_press *type)
{
    if (!queued_key) return false;
    *key = queued_key;
    *type = NX_PRESS;
    queued_key = 0;
    return true;
}

void nx_device_key(int key, enum nx_press type)
{
    assert(type == NX_PRESS && now == key_ready_at);
    assert(key_count < 2 && key == (key_count ? NX_INFO_KEY : NX_HOME));
    ++key_count;
    nx_key(key);
}

int nx_device_step(struct nx_device *device)
{
    assert(device == &radio.device && now == key_ready_at);
    assert(paint_count < key_count);
    assert(nx_page() == (paint_count ? NX_CLOCK_INFO : NX_MENU));
    ++paint_count;
    return 1;
}

static void io_finish(unsigned delay, int key)
{
    assert(!queued_key);
    while (delay--) {
        ++now;
        clock_poll();
    }
    queued_key = key;
    key_ready_at = now;
}

enum nx_wlan_link_state nx_wlan_link_step(void (*receive)(const uint8_t *, size_t),
                                         enum nx_wlan_receive mode)
{
    assert(receive);
    if (wlan_receive_probe) {
        *wlan_receive_probe = mode;
        return NX_WLAN_LINK_UP;
    }
    assert(!wlan_at && !key_count && !paint_count);
    if (expect_refill_first) {
        assert(mode == NX_WLAN_RX_LIMITED);
        assert(nx_board_audio_queued() > refill_before_rx);
    } else {
        assert(mode == NX_WLAN_RX_NORMAL);
        assert(nx_board_audio_queued() == refill_before_rx);
    }
    wlan_at = now;
    io_finish(10, NX_HOME);
    return NX_WLAN_LINK_UP;
}

int nx_board_receive(uint8_t *frame, size_t capacity)
{
    assert(frame && capacity && wlan_at && !net_at);
    return 0;
}

void nx_net_run(void)
{
    assert(key_count == 1 && paint_count == 1 && now == wlan_at + 10);
    net_at = now;
    io_finish(15, NX_INFO_KEY);
}

bool nx_av_test_busy(void) { return false; }
void nx_av_test_stop(void) { assert(!"unexpected AV test"); }

/* Association paths are linked through the scheduler but the virtual
 * interface enters the test already connected. */
void nx_net_receive(const uint8_t *frame, size_t size) { (void)frame; (void)size; }
void nx_net_link(int up) { (void)up; assert(!"changed link"); }
bool nx_board_link(void) { return lan_carrier; }
int nx_net_use_mac(const uint8_t mac[6]) { (void)mac; return 0; }
void nx_net_dhcp_request_unicast(int enabled) { (void)enabled; }
void nx_net_configure(unsigned request, int dhcp, const struct nx_net_ipv4 *settings)
{
    (void)request; (void)dhcp; (void)settings;
    assert(!"unexpected interface configuration");
}
int nx_net_ntp_set_server(const char *host) { (void)host; return 1; }
void nx_device_net(unsigned request, int state, const char *address)
{
    (void)request; (void)state; (void)address;
    assert(!"unexpected network state");
}
int nx_device_save(struct nx_device *device) { (void)device; return 0; }
bool nx_board_wlan_set_cck_tx(bool enabled) { (void)enabled; return false; }
bool nx_wlan_link_find(const char *ssid, const uint8_t exclude[6], struct nx_wpa2_ap *ap)
{
    (void)ssid; (void)exclude; (void)ap;
    return false;
}
unsigned nx_wlan_link_scan_aps(const char *ssid, struct nx_wlan_access_point *aps, unsigned capacity)
{
    (void)ssid; (void)aps; (void)capacity;
    assert(!"unexpected access point scan");
    return 0;
}
bool nx_wlan_link_find_ap(const char *ssid, const struct nx_wlan_access_point *target,
                         struct nx_wpa2_ap *ap)
{
    (void)ssid; (void)target; (void)ap;
    assert(!"unexpected access point search");
    return false;
}
bool nx_wlan_link_current_ap(struct nx_wlan_access_point *ap)
{
    (void)ap;
    assert(!"unexpected access point query");
    return false;
}
bool nx_wlan_link_open(const struct nx_wpa2_ap *ap, const char *psk, const uint8_t snonce[32])
{
    (void)ap; (void)psk; (void)snonce;
    return false;
}
void nx_wlan_link_close(void) { assert(!"closed virtual WLAN"); }
const uint8_t *nx_wlan_link_address(void) { return NULL; }
void nx_wpa2_prefer_basic_rates(struct nx_wpa2_ap *ap) { (void)ap; }
bool nx_wpa2_nonce_step(const uint8_t seed[32], uint8_t snonce[32], uint8_t next_seed[32])
{
    (void)seed; (void)snonce; (void)next_seed;
    return false;
}
int nx_web_take_wlan_seed(unsigned char *output, size_t size)
{
    (void)output; (void)size;
    assert(!"unexpected browser seed request");
    return 0;
}
bool nx_wpa2_browser_nonce(const uint8_t seed[32], uint32_t attempt, uint32_t tick,
                          uint8_t snonce[32], uint8_t next_seed[32])
{
    (void)seed; (void)attempt; (void)tick; (void)snonce; (void)next_seed;
    assert(!"unexpected browser nonce derivation");
    return false;
}

enum scenario { DIRECT, BURSTS, OUTAGE, DECODER_DELAY, SCHEDULER, SCHEDULER_LOW };
struct result {
    unsigned gaps, reserve_at_gap, frames;
    uint64_t fingerprint;
};

struct tone_settings {
    unsigned char bytes[NX_SNAPSHOT_BYTES];
    int size;
};

static void dispatch_tone_actions(struct tone_settings *saved)
{
    for (int action; (action = nx_poll()) != NX_NONE;) {
        switch (action) {
        case NX_SET_TONE: tone(&radio, nx_bass(), nx_treble()); break;
        case NX_OPEN_STREAM: play(&radio, nx_action_id(), nx_action_url()); break;
        case NX_STOP_STREAM: stop(&radio, nx_action_id()); break;
        case NX_SAVE:
            saved->size = nx_config_snapshot(saved->bytes, sizeof saved->bytes);
            assert(saved->size > 0);
            break;
        case NX_APPLY_NETWORK:
            /* Model a ready interface without replacing the playback callbacks. */
            radio.lan_selected = nx_network_mode() == NX_LAN;
            radio.wifi = radio.lan_selected ? WIFI_IDLE : WIFI_READY;
            nx_network_result_for(nx_action_id(), NX_NET_UP, "192.0.2.1");
            break;
        case NX_SET_VOLUME: volume(&radio, nx_volume(), nx_muted()); break;
        case NX_SET_BRIGHTNESS: break;
        default: assert(!"unexpected UI action in tone test");
        }
    }
}

static void restore_tone_settings(struct tone_settings *saved)
{
    nx_init();
    nx_enable_wlan_assistant(1);
    nx_standalone_audio_init(&radio.audio, nx_board_audio_init());
    assert(saved->size > 0 && nx_config_restore(saved->bytes, (unsigned)saved->size));
    dispatch_tone_actions(saved);
}

static void check_pcm_tone(int bass, int treble)
{
    const struct nx_pcm *pcm = &radio.audio.pipeline.output;
    assert(pcm->sample_rate == RATE);
    assert(pcm->tone.bass_db == bass && pcm->tone.treble_db == treble);
    assert(!pcm->tone.ramp_left && pcm->tone.primed == (bass != 0 || treble != 0));
}

static void start_tone_stream(struct tone_settings *saved, size_t length)
{
    assert(nx_network_status() == NX_NET_UP && nx_play_station(0));
    dispatch_tone_actions(saved);
    assert(network_stream && radio.player_request == network_stream);

    size_t sent = 0;
    const uint32_t deadline = now + 7000;
    while (now < deadline && nx_player_status() != NX_PLAYING) {
        size_t chunk = length - sent;
        if (chunk > 1430) chunk = 1430;
        if (chunk) sent += mp3(&radio, network_stream, input + sent, chunk);
        service_audio(&radio);
        clock_poll();
        ++now;
    }
    assert(nx_player_status() == NX_PLAYING && nx_board_audio_state() == 1);
    assert(radio.audio.pipeline.codec == codec);
}

static void stop_tone_stream(struct tone_settings *saved)
{
    nx_stop_station();
    dispatch_tone_actions(saved);
    assert(nx_player_status() == NX_STOPPED && !network_stream && !radio.player_request);
}

static void check_tone_routes(size_t length)
{
    struct tone_settings saved = {0}, wlan_profile = {0};
    lan_carrier = radio.net_ready = true;
    nx_init();
    nx_enable_wlan_assistant(1);
    nx_standalone_audio_init(&radio.audio, nx_board_audio_init());
    assert(nx_apply_network(NX_WLAN, 1, "Test network", "", "", "", "", ""));
    assert(nx_set_tone(2, 3));
    dispatch_tone_actions(&saved);
    restore_tone_settings(&saved);
    assert(nx_bass() == 2 && nx_treble() == 3 && nx_board_link());

    start_tone_stream(&saved, length);
    check_pcm_tone(0, 0);
    assert(nx_set_tone(4, 2));
    dispatch_tone_actions(&wlan_profile);
    assert(wlan_profile.size > 0 && nx_bass() == 4 && nx_treble() == 2);
    check_pcm_tone(0, 0);

    /* A WLAN stream keeps producing PCM from its reserve after EOF. */
    stream_end(&radio, network_stream, 0);
    assert(nx_apply_network(NX_LAN, 1, "", "", "", "", "", ""));
    dispatch_tone_actions(&saved);
    assert(radio.lan_selected && nx_player_status() == NX_PLAYING);
    assert(nx_set_tone(-2, 1));
    dispatch_tone_actions(&saved);
    const unsigned before_tail = audible_frames;
    for (const uint32_t tail_until = now + 250; now < tail_until; ++now) {
        service_audio(&radio);
        clock_poll();
    }
    assert(audible_frames > before_tail);
    assert(nx_player_status() == NX_PLAYING && nx_bass() == -2 && nx_treble() == 1);
    check_pcm_tone(0, 0);
    stop_tone_stream(&saved);

    start_tone_stream(&saved, length);
    check_pcm_tone(-2, 1);
    stop_tone_stream(&saved);

    assert(nx_apply_network(NX_WLAN, 1, "Test network", "", "", "", "", ""));
    dispatch_tone_actions(&saved);
    assert(nx_bass() == -2 && nx_treble() == 1);
    start_tone_stream(&saved, length);
    check_pcm_tone(0, 0);
    stop_tone_stream(&saved);

    restore_tone_settings(&wlan_profile);
    assert(nx_network_mode() == NX_WLAN && nx_bass() == 4 && nx_treble() == 2);
    lan_carrier = radio.net_ready = false;
}

static void check_debug_snapshot(bool saw_payload_rate)
{
    struct nx_web_debug snapshot = {0};
    web_debug(&radio, &snapshot);
    assert(snapshot.playing && !snapshot.buffering);
    assert(snapshot.codec == formats[codec].debug_codec);
    assert(snapshot.transport == NX_WEB_DEBUG_HTTP);
    assert(snapshot.source_hz == formats[codec].source_rate && snapshot.output_hz == RATE);
    assert(saw_payload_rate && snapshot.rate_sample && !snapshot.cpu_sample);
    assert(snapshot.compressed_bytes == compressed.size + radio.audio.pipeline.input_size);
    assert(snapshot.pcm_frames == nx_board_audio_queued());
    assert(snapshot.gaps == gaps && !snapshot.underruns);
    assert(snapshot.tcp_buffer_bytes == 1460 && snapshot.tcp_window_retries == 2 &&
           snapshot.tcp_pause_ms == 115);

    ++radio.player_request;
    snapshot = (struct nx_web_debug){0};
    web_debug(&radio, &snapshot);
    assert(!snapshot.rate_sample && !snapshot.input_kbps);

    radio.player_request = 0;
    snapshot = (struct nx_web_debug){0};
    web_debug(&radio, &snapshot);
    assert(!snapshot.playing && !snapshot.rate_sample && !snapshot.gaps &&
           snapshot.codec == NX_WEB_DEBUG_NONE && snapshot.transport == NX_WEB_DEBUG_TRANSPORT_NONE);
}

static struct result simulate(size_t length, enum scenario scenario)
{
    now = due = audible_frames = gaps = reserve_at_gap = 0;
    fingerprint = UINT64_C(14695981039346656037);
    dma_ready = previously_audible = stereo_signal = false;
    nx_standalone_audio_init(&radio.audio, nx_board_audio_init());
    radio.player_request = 1;
    radio.debug.request = 0;
    radio.player_announced = false;
    radio.audio_token = nx_standalone_audio_open(&radio.audio);
    radio.stream_bytes = 0;
    radio.lan_selected = scenario == DIRECT;
    radio.wifi = radio.lan_selected ? WIFI_IDLE : WIFI_READY;
    assert(radio.audio_token);

    const bool scheduler = scenario == SCHEDULER || scenario == SCHEDULER_LOW;
    const unsigned priority_bytes = formats[codec].priority_bytes;
    unsigned receive_cap = NX_MP3_BUFFER_CAPACITY;
    if (scheduler) {
        expect_refill_first = scenario == SCHEDULER;
        receive_cap = expect_refill_first ? priority_bytes + 16u * 1024u :
                                           priority_bytes - 8u * 1024u;
        queued_key = key_count = paint_count = wlan_at = net_at = 0;
        nx_init();
        nx_key(NX_PLAYER_KEY);
    }
    const unsigned reserve = radio.lan_selected ? 0 : (scheduler ? receive_cap : 128u * 1024u);
    nx_mp3_buffer_reset(&compressed, reserve);
    nx_board_audio_buffered(reserve != 0);

    size_t sent = 0;
    bool saw_payload_rate = false;
    for (now = 0; now < RUN_MS; ++now) {
        sample_debug(&radio, now);
        saw_payload_rate |= radio.debug.rate_sample && radio.debug.input_kbps > 0;
        /* Retain backpressured bytes. A burst makes all delayed bytes
         * available on the next receive opportunity. */
        const unsigned arrival = scenario == DIRECT ? now : now - now % 1000;
        size_t available = reserve + length * (arrival + 1800u) / (SECONDS * 1000u);
        if (available > length) available = length;
        if (!(scenario == OUTAGE && now >= 6000 && now < 28000)) {
            size_t chunk = available - sent;
            if (chunk > 1430) chunk = 1430;
            if (chunk > receive_cap - compressed.size) chunk = receive_cap - compressed.size;
            if (chunk) sent += mp3(&radio, radio.player_request, input + sent, chunk);
        }

        clock_poll();
        if (scheduler && now >= 7000 && !net_at) {
            /* MP3 must refill before the simulated 25 ms of I/O when
             * the board has only 17 ms of PCM remaining. */
            unsigned pcm_limit = codec == NX_CODEC_MP3 && expect_refill_first ? 768 : RATE / 2;
            if (nx_board_audio_queued() < pcm_limit) {
                refill_before_rx = nx_board_audio_queued();
                assert(refill_before_rx > 0);
                assert(compressed.size > NX_COMPRESSED_CAPACITY);
                assert((compressed.size >= priority_bytes) == expect_refill_first);
                assert(compressed.size <= receive_cap);
                radio.net_ready = true;
                radio.ui_pending = false;
                service_radio_turn(&radio);
                radio.net_ready = false;
                assert(net_at && now == net_at + 15);
                assert(key_count == 2 && paint_count == 2);
            }
        } else if (!(scenario == DECODER_DELAY && now >= 7000 && now < 10000)) {
            service_audio(&radio);
            service_audio(&radio);
        }
        assert(nx_board_audio_state() >= 0);
    }
    assert(radio.audio.pipeline.source_rate == formats[codec].source_rate);
    assert(nx_board_audio_state() == 1 && stereo_signal);
    check_debug_snapshot(saw_payload_rate);
    struct result result = {gaps, reserve_at_gap, audible_frames, fingerprint};
    nx_standalone_audio_stop(&radio.audio);
    return result;
}

static enum nx_wlan_receive receive_at(uint32_t time)
{
    enum nx_wlan_receive observed = (enum nx_wlan_receive)-1;
    now = time;
    wlan_receive_probe = &observed;
    service_wifi(&radio);
    wlan_receive_probe = NULL;
    return observed;
}

static void check_receive_at(uint32_t time, enum nx_wlan_receive expected)
{
    assert(receive_at(time) == expected);
}

static void check_aac_receive_intake(uint32_t start)
{
    /* A 4 KiB paced TCP burst occupies three FIFO events. Include one
     * event for other traffic, which also counts against the RX budget. */
    static const unsigned payload[] = {1460, 0, 1460, 1176};
    unsigned events = 0, accepted = 0;
    for (unsigned elapsed = 0; elapsed < 4000; elapsed += 20) {
        unsigned offered = 4 * (elapsed / 160 + 1);
        enum nx_wlan_receive mode = receive_at(start + elapsed);
        if (mode == NX_WLAN_RX_DEFERRED) continue;
        assert(mode == NX_WLAN_RX_LIMITED);
        unsigned end = events + 2;
        if (end > offered) end = offered;
        while (events < end) accepted += payload[events++ % 4];
    }
    if (accepted != 25u * 4096u)
        fprintf(stderr, "AAC receive intake: accepted %u of %u bytes\n", accepted, 25u * 4096u);
    assert(accepted == 25u * 4096u);
}

static void check_receive_pacing(void)
{
    const uint32_t start = UINT32_MAX - 49u;
    const unsigned input_reserve = formats[codec].priority_bytes;
    radio.wifi = WIFI_READY;
    radio.lan_selected = false;
    radio.player_request = 1;
    radio.audio.pipeline.codec = codec;
    radio.audio.pipeline.source_rate = formats[codec].source_rate;
    nx_mp3_buffer_reset(&compressed, input_reserve);
    compressed.primed = true;
    compressed.size = input_reserve - 1;
    assert(!nx_board_audio_queued());

    check_receive_at(start, NX_WLAN_RX_NORMAL);
    ++compressed.size;
    check_receive_at(start, NX_WLAN_RX_LIMITED);
    check_receive_at(start + 1u, NX_WLAN_RX_DEFERRED);
    check_receive_at(start + 99u, NX_WLAN_RX_DEFERRED);
    check_receive_at(start + 100u, NX_WLAN_RX_LIMITED);

    --compressed.size;
    check_receive_at(start + 101u, NX_WLAN_RX_NORMAL);
    ++compressed.size;
    check_receive_at(start + 101u, NX_WLAN_RX_LIMITED);

    static const int16_t silence[2 * 512];
    const unsigned pcm_reserve = formats[codec].source_rate == 48000 ? 49152u : 32768u;
    const struct nx_audio_sink *sink = nx_board_audio_init();
    nx_board_audio_buffered(true);
    nx_board_audio_long_lead(formats[codec].dma_lead != 0);
    assert(sink->start(NULL, RATE));
    for (unsigned left = pcm_reserve - 1; left;) {
        unsigned frames = left < 512 ? left : 512;
        assert(sink->write(NULL, silence, frames));
        left -= frames;
    }
    check_receive_at(start + 102u, NX_WLAN_RX_DEFERRED);
    assert(sink->write(NULL, silence, 1));
    check_receive_at(start + 102u, NX_WLAN_RX_NORMAL);
    sink->stop(NULL);

    if (codec == NX_CODEC_MP3) return;
    const uint32_t ample = start + 113u;
    compressed.target = 128u * 1024u;
    compressed.size = input_reserve;
    check_receive_at(ample, NX_WLAN_RX_LIMITED);
    if (codec == NX_CODEC_AAC) check_aac_receive_intake(ample);
    else check_receive_at(ample + 1u, NX_WLAN_RX_LIMITED);

    const uint32_t edge = ample + 4000u;
    compressed.size = compressed.target - 1;
    check_receive_at(edge, NX_WLAN_RX_LIMITED);
    check_receive_at(edge + 1u, NX_WLAN_RX_LIMITED);
    ++compressed.size;
    check_receive_at(edge + 2u, NX_WLAN_RX_LIMITED);
    check_receive_at(edge + 3u, NX_WLAN_RX_DEFERRED);
    --compressed.size;
    check_receive_at(edge + 4u, NX_WLAN_RX_LIMITED);
    ++compressed.size;
    check_receive_at(edge + 5u, NX_WLAN_RX_LIMITED);
    --compressed.size;
    compressed.eof = true;
    check_receive_at(edge + 6u, NX_WLAN_RX_DEFERRED);
    check_receive_at(edge + 105u, NX_WLAN_RX_LIMITED);
}

int main(int argc, char **argv)
{
    assert(argc == 2 || (argc == 3 && !strcmp(argv[2], "steady")));
    unsigned index = 0;
    while (index < sizeof formats / sizeof *formats && strcmp(argv[1], formats[index].name))
        ++index;
    assert(index < sizeof formats / sizeof *formats);
    codec = (enum nx_audio_codec)index;

    size_t length = fread(input, 1, sizeof input, stdin);
    assert(length > 100000 && length < sizeof input && feof(stdin));

    check_tone_routes(length);
    printf("%s: WLAN tone bypass with LAN carrier, profile save/restore and transport changes passed\n",
           argv[1]);

    struct result direct = simulate(length, DIRECT);
    struct result bursts = simulate(length, BURSTS);
    assert(!direct.gaps && !bursts.gaps);
    assert(direct.frames > FINGERPRINT_FRAMES && bursts.frames > FINGERPRINT_FRAMES);
    assert(direct.fingerprint == bursts.fingerprint);
    if (argc == 3) {
        printf("%s: direct and WLAN bursts, zero gaps and identical PCM\n", argv[1]);
        return 0;
    }
    struct result outage = simulate(length, OUTAGE);
    struct result decoder = simulate(length, DECODER_DELAY);
    printf("%s: direct gaps=%u, WLAN burst gaps=%u, 22 s ingress pause gaps=%u (%u buffered bytes), "
           "3 s decoder pause gaps=%u (%u buffered bytes)\n",
           argv[1], direct.gaps, bursts.gaps, outage.gaps, outage.reserve_at_gap,
           decoder.gaps, decoder.reserve_at_gap);

    assert(outage.gaps == 1 && !outage.reserve_at_gap);
    assert(decoder.gaps == 1 && decoder.reserve_at_gap >= 64u * 1024u);

    struct result scheduler = simulate(length, SCHEDULER);
    assert(!scheduler.gaps && key_count == 2 && paint_count == 2);
    struct result low_reserve = simulate(length, SCHEDULER_LOW);
    assert(!low_reserve.gaps && key_count == 2 && paint_count == 2);
    check_receive_pacing();
    printf("%s: 100 ms WLAN RX pacing under PCM pressure passes its time and buffer limits\n", argv[1]);
    printf("%s: PCM priority at %u KiB of input, WLAN first below that threshold, "
           "Setup and i dispatched at I/O boundaries\n", argv[1], formats[codec].priority_bytes / 1024u);
    printf("%s: debug codec, transport, rate, buffers, gaps and request reset passed\n",
           argv[1]);
}
