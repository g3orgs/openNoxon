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
static enum nx_audio_codec codec;
static const struct nx_av_dma_stats dma_stats;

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
void nx_device_player(unsigned request, int state) { assert(request && state == NX_PLAYING); }
void nx_net_stop(unsigned request) { (void)request; assert(!"playback stopped"); }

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
    assert(rate == RATE && lead == 98304);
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
bool nx_board_link(void) { return false; }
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

static void check_debug_snapshot(bool saw_payload_rate)
{
    struct nx_web_debug snapshot = {0};
    web_debug(&radio, &snapshot);
    assert(snapshot.playing && !snapshot.buffering);
    assert(snapshot.codec == (codec == NX_CODEC_AAC ? NX_WEB_DEBUG_AAC : NX_WEB_DEBUG_OPUS));
    assert(snapshot.transport == NX_WEB_DEBUG_HTTP);
    assert(snapshot.source_hz == 48000 && snapshot.output_hz == RATE);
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
    /* Exercise the priority guard with compressed input on both sides
     * of the 32 KiB threshold; leave enough data for one decode turn. */
    unsigned receive_cap = NX_MP3_BUFFER_CAPACITY;
    if (scheduler) {
        expect_refill_first = scenario == SCHEDULER;
        receive_cap = (expect_refill_first ? 48u : 24u) * 1024u;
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
            if (nx_board_audio_queued() < RATE / 2) {
                refill_before_rx = nx_board_audio_queued();
                assert(refill_before_rx > 0);
                assert(compressed.size > NX_COMPRESSED_CAPACITY);
                assert((compressed.size >= 32u * 1024u) == expect_refill_first);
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
    assert(radio.audio.pipeline.source_rate == 48000);
    assert(nx_board_audio_state() == 1 && stereo_signal);
    check_debug_snapshot(saw_payload_rate);
    struct result result = {gaps, reserve_at_gap, audible_frames, fingerprint};
    nx_standalone_audio_stop(&radio.audio);
    return result;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if (!strcmp(argv[1], "aac")) codec = NX_CODEC_AAC;
    else if (!strcmp(argv[1], "opus")) codec = NX_CODEC_OPUS;
    else assert(!"unknown codec");

    size_t length = fread(input, 1, sizeof input, stdin);
    assert(length > 200000 && length < sizeof input && feof(stdin));

    struct result direct = simulate(length, DIRECT);
    struct result bursts = simulate(length, BURSTS);
    struct result outage = simulate(length, OUTAGE);
    struct result decoder = simulate(length, DECODER_DELAY);
    printf("%s: direct gaps=%u, WLAN burst gaps=%u, 22 s ingress pause gaps=%u (%u buffered bytes), "
           "3 s decoder pause gaps=%u (%u buffered bytes)\n",
           argv[1], direct.gaps, bursts.gaps, outage.gaps, outage.reserve_at_gap,
           decoder.gaps, decoder.reserve_at_gap);

    assert(!direct.gaps && !bursts.gaps);
    assert(direct.frames > FINGERPRINT_FRAMES && bursts.frames > FINGERPRINT_FRAMES);
    assert(direct.fingerprint == bursts.fingerprint);
    assert(outage.gaps == 1 && !outage.reserve_at_gap);
    assert(decoder.gaps == 1 && decoder.reserve_at_gap >= 64u * 1024u);

    struct result scheduler = simulate(length, SCHEDULER);
    assert(!scheduler.gaps && key_count == 2 && paint_count == 2);
    struct result low_reserve = simulate(length, SCHEDULER_LOW);
    assert(!low_reserve.gaps && key_count == 2 && paint_count == 2);
    printf("%s: PCM priority with 32–48 KiB of input, WLAN first below 32 KiB, "
           "Setup and i dispatched at I/O boundaries\n", argv[1]);
    printf("%s: debug codec, transport, rate, buffers, gaps and request reset passed\n",
           argv[1]);
}
