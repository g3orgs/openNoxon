#include "board.h"
#include "../app/device.h"
#include "../network/standalone_net.h"
#include "../web/api.h"
#ifdef NX_BOARD_WEB
#include "../web/debug.h"
#include "../web/http_server.h"
extern const char nx_web_page_start[], nx_web_page_end[];
#endif
#ifdef NX_BOARD_SETTINGS
#include "board_settings.h"
#endif
#ifdef NX_BOARD_MQTT
#include "../app/mqtt_control.h"
#include "../network/mqtt_client.h"
#include <string.h>
#endif
#ifdef NX_BOARD_WPA2
#include "wlan_link.h"
#include "board_wlan.h"
#include "mp3_buffer.h"
#include <string.h>
enum wifi_phase { WIFI_IDLE, WIFI_PREPARE, WIFI_ASSOCIATE, WIFI_ADDRESS, WIFI_READY };
enum access_point_phase {
    AP_IDLE, AP_QUEUE_SCAN, AP_QUEUE_SWITCH, AP_REJOIN_SCAN,
    AP_JOIN_SELECTED, AP_RESTORE, AP_REJOIN_ANY, AP_REJOIN_ANY_SCAN
};
enum { AUDIO_RX_INTERVAL_MS = 100 };
#endif
#ifdef NX_BOARD_TLS
#include "bearssl.h"
static uint32_t tls_ticks(void)
{
#ifdef __arm__
    return *(const volatile uint32_t *)UINT32_C(0xffff0230);
#else
    return 0;
#endif
}
#endif
#ifdef NX_BOARD_LCD_GRAPHICS
#include "board_eth.h"
#include "../platform/lcd_view.h"
#endif
#ifdef NX_BOARD_AUDIO
#include "av_test.h"
#endif
#ifdef NX_BOARD_KEYS
#include "board_keys.h"
#endif
#if defined(NX_BOARD_IR_DIAG) && defined(NOXON_OPUS)
extern void nx_opus_silk_service_enable(bool enabled) __attribute__((weak));
#endif

/* A linked station owns the only radio. Keep off-channel retuning out
 * of normal releases until the experimental scheduler is field-tested. */
#if defined(NX_EXPERIMENTAL_LIVE_SCAN) && defined(NX_BOARD_WPA2) && defined(NX_BOARD_WLAN_FW_DIAG)
#define NX_LIVE_SCAN
#endif

#ifdef NX_BOARD_LCD_GRAPHICS
enum { BOOT_LOGO_DURATION_MS = 3000 };
#endif
enum { LCD_RETRY_DELAY_MS = 50 };
#ifdef NX_BOARD_AUDIO
enum { ALARM_PCM_STALL_MS = 5000 };
#endif

struct standalone_radio {
    struct nx_device device;
    struct nx_standalone_audio audio;
    const struct nx_board *board;
    uint32_t audio_token, link_poll_at, stream_bytes;
    uint32_t received, key_events;
    unsigned player_request;
    bool player_announced, net_ready, lan_selected, ui_pending;
#ifdef NOXON_AAC
    bool aac_force_core;
#endif
#ifdef NX_BOARD_WEB
    struct {
        unsigned request;
        uint32_t at, bytes, input_kbps;
        bool rate_sample;
#if defined(NX_BOARD_AUDIO) && defined(__arm__)
        uint64_t decode_ticks;
        uint32_t decode_frames, decoder_us;
#ifdef NX_BOARD_WPA2
        uint64_t wifi_ticks, net_ticks, audio_ticks;
        uint32_t cpu_wlan_pct, cpu_net_pct, cpu_audio_pct;
        bool cpu_sample;
#endif
#endif
    } debug;
#endif
#ifdef NX_BOARD_AUDIO
    bool alarm_pcm_stalled;
    uint32_t alarm_pcm_stall_at;
#endif
    bool lcd_retry_pending;
    uint32_t lcd_retry_at;
    bool settings_ready;
#ifdef NX_BOARD_MQTT
    enum nx_mqtt_status mqtt_status;
    unsigned mqtt_revision;
    uint32_t mqtt_state_at;
    char mqtt_last_state[NX_MQTT_STATE_BYTES];
#endif
#ifdef NX_BOARD_LCD_FINE
    bool fine_brightness;
#endif

#ifdef NX_BOARD_SETTINGS
    unsigned save_seen;
    uint32_t save_at;
#endif
#ifdef NX_BOARD_WPA2
    enum wifi_phase wifi;
    unsigned wifi_config;
    uint32_t wifi_deadline, wifi_attempt, wifi_rx_at;
    uint8_t wifi_first[6], wifi_retry_seed[NX_WLAN_SEED_BYTES];
    bool wifi_unicast_dhcp, wifi_basic_rates, wifi_second, wifi_fresh;
    bool wifi_cck, wifi_retry_address, stream_uses_wlan;
    unsigned rate_profile, buffer_profile;
    struct {
        enum access_point_phase phase;
        unsigned request, count;
        struct nx_wlan_access_point original, target, list[NX_WLAN_AP_MAX];
    } wlan_ap;
#if defined(NX_BOARD_AUDIO) && defined(__arm__)
    uint64_t wifi_ticks, net_ticks, audio_ticks;
#endif
#endif
#ifdef NX_BOARD_WLAN_FW_DIAG
    unsigned wlan_request;
#ifdef NX_LIVE_SCAN
    unsigned scan_channel;
    uint32_t scan_at, scan_deadline, scan_guard_until;
    bool scan_guard;
#endif
#endif
#ifdef NX_BOARD_LCD_GRAPHICS
    bool boot_logo;
    uint32_t boot_logo_until;
    uint32_t buffer_sample_at;
    unsigned buffer_sample;
    char displayed_time[6];
#endif
    uint8_t framebuffer[NX_LCD_BYTES];
    uint8_t receive[1514];
#ifdef NX_BOARD_AUDIO
    char override_url[192];
    char pending_url[192];
    unsigned url_length;
    bool url_edit, url_invalid;
    bool cache_selected;
#endif
};

static struct standalone_radio radio;
#ifdef NX_BOARD_WPA2
/* Keep the large sequential network reserve outside the cached decoder region. */
static struct nx_mp3_buffer compressed __attribute__((section(".stream_buffer"), aligned(32)));
#endif
static volatile uint32_t startup_cookie = UINT32_C(0x4f4e5802);

#ifdef NX_BOARD_MQTT
static const char *mqtt_status_name(enum nx_mqtt_status status)
{
    switch (status) {
    case NX_MQTT_WAIT_NETWORK: return "waiting";
    case NX_MQTT_CONNECTING: return "connecting";
    case NX_MQTT_ONLINE: return "connected";
    case NX_MQTT_UNREACHABLE: return "unreachable";
    case NX_MQTT_AUTH_FAILED: return "auth_failed";
    default: return "off";
    }
}

static void report_mqtt(struct standalone_radio *r)
{
    nx_board_log("MQTT ");
    nx_board_log(mqtt_status_name(r->mqtt_status));
    nx_board_log("\r\n");
}

static enum nx_web_mqtt_state mqtt_web_status(enum nx_mqtt_status status)
{
    switch (status) {
    case NX_MQTT_WAIT_NETWORK: return NX_WEB_MQTT_WAITING;
    case NX_MQTT_CONNECTING: return NX_WEB_MQTT_CONNECTING;
    case NX_MQTT_ONLINE: return NX_WEB_MQTT_CONNECTED;
    case NX_MQTT_UNREACHABLE: return NX_WEB_MQTT_UNREACHABLE;
    case NX_MQTT_AUTH_FAILED: return NX_WEB_MQTT_AUTH_FAILED;
    default: return NX_WEB_MQTT_OFF;
    }
}

static void service_mqtt(struct standalone_radio *r)
{
    uint32_t now = nx_board_millis(NULL);
    unsigned revision = nx_mqtt_revision();
    if (r->mqtt_revision != revision) {
        r->mqtt_revision = revision;
        r->mqtt_last_state[0] = 0;
        nx_mqtt_app_reset();
    }
    const char *ip = nx_network_status() == NX_NET_UP ? nx_current_ip() : NULL;
    nx_mqtt_poll(nx_mqtt_config(), ip, (unsigned)nx_network_mode(), now);
    enum nx_mqtt_status status = nx_mqtt_status();
    if (status != r->mqtt_status) {
        r->mqtt_status = status;
        r->mqtt_last_state[0] = 0;
        r->mqtt_state_at = now;
        nx_web_set_mqtt_state(mqtt_web_status(status));
        report_mqtt(r);
    }
    nx_mqtt_app_tick();
    if (status != NX_MQTT_ONLINE) return;
    char payload[NX_MQTT_COMMAND_MAX + 1];
    size_t size = nx_mqtt_take(payload);
    if (size && nx_mqtt_app_receive(payload, size)) r->ui_pending = true;
    size = nx_mqtt_app_result(payload, sizeof payload);
    if (size && nx_mqtt_publish(NX_MQTT_RESULT, payload, size))
        nx_mqtt_app_result_sent();
    if ((int32_t)(now - r->mqtt_state_at) < 0) return;
    r->mqtt_state_at = now + 250;
    size = nx_mqtt_app_state(payload, NX_MQTT_STATE_BYTES);
    if (size && strcmp(payload, r->mqtt_last_state) &&
        nx_mqtt_publish(NX_MQTT_STATE, payload, size)) {
        memcpy(r->mqtt_last_state, payload, size + 1);
    }
}
#endif

#ifdef NX_BOARD_WPA2
#ifdef NX_BOARD_TLS
static int tls_seed(void *context, uint8_t seed[32])
{
    (void)context;
    uint8_t raw[NX_WLAN_ENTROPY_RAW_BYTES];
    enum nx_wlan_entropy_status status = nx_board_wlan_entropy_poll(raw);
    if (status != NX_WLAN_ENTROPY_READY)
        return status == NX_WLAN_ENTROPY_PENDING ? 0 : -1;
    br_sha256_context hash;
    br_sha256_init(&hash);
    br_sha256_update(&hash, raw, sizeof raw);
    br_sha256_out(&hash, seed);
    for (size_t i = 0; i < sizeof raw; ++i) ((volatile uint8_t *)raw)[i] = 0;
    for (size_t i = 0; i < sizeof hash; ++i) ((volatile uint8_t *)&hash)[i] = 0;
    return 1;
}

static void tls_seed_cancel(void *context)
{
    (void)context;
    nx_board_wlan_entropy_cancel();
}
#endif

static void clear_nonce(uint8_t *bytes)
{
    volatile uint8_t *out = bytes;
    for (unsigned i = 0; i < NX_WLAN_SEED_BYTES; ++i) out[i] = 0;
}

static void reset_candidates(struct standalone_radio *r)
{
    r->wifi_second = r->wifi_fresh = r->wifi_retry_address = false;
    clear_nonce(r->wifi_retry_seed);
}

static void report_wlan(enum nx_web_wlan_state state)
{
#ifdef NX_BOARD_WEB
    nx_web_set_wlan_state(state);
#else
    (void)state;
#endif
}

static void finish_access_point(struct standalone_radio *r, enum nx_wlan_ap_status status)
{
    unsigned request = r->wlan_ap.request;
    if (!request) return;
    r->wlan_ap.phase = AP_IDLE;
    r->wlan_ap.request = 0;
    if (status == NX_WLAN_AP_LIST) {
        nx_wlan_ap_result(request, status, r->wlan_ap.list, r->wlan_ap.count);
    } else {
        struct nx_wlan_access_point current;
        bool have_current = (status == NX_WLAN_AP_CONNECTED || status == NX_WLAN_AP_RESTORED) &&
                            nx_wlan_link_current_ap(&current);
        nx_wlan_ap_result(request, status, have_current ? &current : NULL, have_current);
    }
    r->ui_pending = true;
}

static void queue_access_point(void *context, unsigned request, int select)
{
    struct standalone_radio *r = context;
    if (!nx_wlan_ap_pending(request)) return;
    if (r->wlan_ap.phase != AP_IDLE) {
        nx_wlan_ap_result(request, NX_WLAN_AP_FAILED, NULL, 0);
        r->ui_pending = true;
        return;
    }
    if (select) {
        const struct nx_wlan_access_point *target = nx_wlan_ap_target(request);
        if (!target) return;
        r->wlan_ap.target = *target;
    }
    r->wlan_ap.request = request;
    r->wlan_ap.phase = select ? AP_QUEUE_SWITCH : AP_QUEUE_SCAN;
}
#endif

#ifdef NX_BOARD_WEB
static void web_changed(void *context)
{
    struct standalone_radio *r = context;
    r->ui_pending = true;
}
#endif

#ifdef NX_BOARD_WLAN_FW_DIAG
static void queue_wlan_scan(void *context, unsigned request)
{
    struct standalone_radio *r = context;
    r->wlan_request = request;
#ifdef NX_LIVE_SCAN
    r->scan_channel = 1;
    /* Let a web request finish sending its response first. */
    r->scan_at = nx_board_millis(NULL) + 150;
    r->scan_deadline = r->scan_at + 8500;
#endif
}

#ifdef NX_LIVE_SCAN
/* A failed retune leaves the state of D11 unknown. Release it before
 * doing a standalone scan and rejoin with freshly committed WPA2 state.
 * Neither the LAN interface nor the user's pending draft is selected. */
static void recover_scan(struct standalone_radio *r)
{
    unsigned request = r->wlan_request;
    r->wlan_request = 0;
    r->scan_guard = false;
    nx_net_link(0);
    nx_wlan_link_close();
    reset_candidates(r);
    nx_device_net(r->wifi_config, NX_NET_CONNECTING, "");
    report_wlan(NX_WEB_WLAN_CONNECTING);
    if (nx_wlan_scan_pending(request)) nx_board_wlan_scan(request);
    r->wifi = WIFI_PREPARE;
    r->ui_pending = true;
    nx_board_log("WLAN scan: rejoining previous WLAN\r\n");
}
#endif

static void service_wlan_scan(struct standalone_radio *r)
{
    if (!r->wlan_request) return;
    unsigned request = r->wlan_request;
    if (!nx_wlan_scan_pending(request)) {
        r->wlan_request = 0;
        nx_board_log("WLAN scan: cancelled\r\n");
        return;
    }
    if (r->player_request || r->audio_token) {
        nx_wlan_scan_busy(request, 1);
    }
#ifdef NX_LIVE_SCAN
    else if (!r->lan_selected && r->wifi == WIFI_READY) {
        uint32_t now = nx_board_millis(NULL);
        if ((int32_t)(now - r->scan_at) < 0) return;
        if ((int32_t)(now - r->scan_deadline) >= 0) {
            nx_wlan_scan_busy(request, 0);
        } else {
            int result = nx_board_wlan_scan_slice(request, r->scan_channel);
            if (result < 0) return; /* Keep polling the outstanding frame. */
            if (!result) {
                recover_scan(r);
                return;
            }
            if (r->scan_channel == 1) nx_board_log("WLAN scan: station active\r\n");
            /* Each slice ends on the original channel. The next loop can
             * service traffic, STOP/Back and the LCD before tuning again. */
            r->scan_guard = true;
            r->scan_at = nx_board_millis(NULL) + 60;
            r->scan_guard_until = r->scan_at + 5000;
            if (++r->scan_channel <= NX_WLAN_SCAN_CHANNELS) return;
            nx_board_log("WLAN scan: 13 channels, station restored\r\n");
        }
    }
#endif
#ifdef NX_BOARD_WPA2
    else if (r->wifi != WIFI_IDLE) nx_wlan_scan_busy(request, 0);
#endif
    else if (!r->lan_selected) nx_wlan_scan_busy(request, 0);
    else nx_board_wlan_scan(request);
    r->wlan_request = 0;
    r->ui_pending = true;
}
#endif

static const char *display_line(int row)
{
#if defined(NX_BOARD_KEYS) || defined(NX_BOARD_AUDIO) || defined(NX_BOARD_LCD_SELECT)
    nx_board_service();
#endif
    return radio.device.display[row];
}

static void display(void *context, const char *const *rows)
{
    struct standalone_radio *r = context;
    (void)rows;
    if (!r->board->lcd || (r->lcd_retry_pending &&
        (int32_t)(nx_board_millis(NULL) - r->lcd_retry_at) < 0)) return;
#ifdef NX_BOARD_LCD_GRAPHICS
    if (r->boot_logo) return;
    int page = nx_page();
    const char *time = page == NX_NOW_PLAYING || page == NX_CLOCK_INFO ? nx_clock_time() : NULL;
    if (time) nx_lcd_draw_ui_time(r->framebuffer, display_line, time);
    else nx_lcd_draw_ui(r->framebuffer, display_line);
#else
    nx_lcd_draw_text(r->framebuffer, display_line);
#endif
    if (!nx_lcd_present(r->board->lcd, false, r->framebuffer)) {
        r->lcd_retry_at = nx_board_millis(NULL) + LCD_RETRY_DELAY_MS;
        r->lcd_retry_pending = true;
        return;
    }
    r->lcd_retry_pending = false;
#ifdef NX_BOARD_LCD_GRAPHICS
    if (time) {
        for (unsigned i = 0; i < sizeof r->displayed_time; ++i) r->displayed_time[i] = time[i];
    }
#endif
}

static void brightness(void *context, unsigned percent)
{
    struct standalone_radio *r = context;
    if (r->board->lcd) nx_lcd_backlight(r->board->lcd, percent);
}

#ifdef NX_BOARD_LCD_FINE
static void check_brightness(struct standalone_radio *r)
{
    if (!r->fine_brightness || nx_board_lcd_fine_watch()) return;
    r->fine_brightness = false;
    nx_use_discrete_brightness();
    r->ui_pending = true;
}
#endif

/* The UI has already validated each nonempty IPv4 field. */
static void octets(uint8_t output[4], const char *text)
{
    for (unsigned i = 0; i < 4; ++i) {
        unsigned value = 0;
        while (*text >= '0' && *text <= '9') value = value * 10 + (unsigned)(*text++ - '0');
        output[i] = (uint8_t)value;
        if (*text == '.') ++text;
    }
}

static void configure_ip(unsigned request)
{
    struct nx_net_ipv4 ipv4;
    octets(ipv4.address, nx_config_text(NX_IP));
    octets(ipv4.mask, nx_config_text(NX_NETMASK));
    octets(ipv4.gateway, nx_config_text(NX_GATEWAY));
    octets(ipv4.dns, nx_config_text(NX_DNS));
    nx_net_configure(request, nx_dhcp(), &ipv4);
}

static void end_audio(struct standalone_radio *r, int state)
{
    unsigned request = r->player_request;
    nx_standalone_audio_stop(&r->audio);
    r->player_request = 0;
    r->audio_token = 0;
    r->player_announced = false;
#ifdef NX_BOARD_AUDIO
    r->alarm_pcm_stalled = false;
#endif
#ifdef NX_BOARD_WPA2
    r->stream_uses_wlan = false;
    nx_mp3_buffer_reset(&compressed, 0);
#endif
    if (request) {
        r->ui_pending = true;
        nx_device_player(request, state);
    }
}

static void configure(void *context, unsigned request)
{
    struct standalone_radio *r = context;
    if (!r->net_ready) {
        nx_device_net(request, NX_NET_ERROR, "");
        return;
    }
#ifdef NX_BOARD_WPA2
    finish_access_point(r, NX_WLAN_AP_FAILED);
    reset_candidates(r);
#ifdef NX_LIVE_SCAN
    r->scan_guard = false;
#endif
    if (r->wifi != WIFI_IDLE) {
        if (!r->lan_selected) nx_net_link(0);
        nx_wlan_link_close();
        r->wifi = WIFI_IDLE;
    }
    if (nx_network_mode() == NX_WLAN) {
        if (r->player_request && !r->audio.tone_active) {
            nx_net_stop(r->player_request);
            end_audio(r, NX_STOPPED);
        }
        r->wifi_config = request;
        r->wifi = WIFI_PREPARE;
        report_wlan(NX_WEB_WLAN_CONNECTING);
        return;
    }
    nx_net_dhcp_request_unicast(0);
    if (!r->lan_selected && !nx_net_use_mac(r->board->mac)) {
        nx_device_net(request, NX_NET_ERROR, "");
        return;
    }
#endif
    r->lan_selected = nx_network_mode() == NX_LAN;
    if (!r->lan_selected) {
        nx_net_link(0);
        nx_device_net(request, NX_NET_ERROR, "");
        return;
    }
    configure_ip(request);
    nx_net_link(nx_board_link());
}

static const char *codec_name(enum nx_audio_codec codec)
{
    switch (codec) {
    case NX_CODEC_AAC: return "AAC";
    case NX_CODEC_OPUS: return "Opus";
    default: return "MP3";
    }
}

#if defined(NX_BOARD_AUDIO) && defined(__arm__)
static void report_decode(const struct nx_audio *a)
{
    nx_board_log(codec_name(a->codec));
    nx_board_uint(" perf frames=", a->decode_frames);
    uint32_t average = a->decode_frames ? (uint32_t)(a->decode_ticks / a->decode_frames) : 0;
    nx_board_uint(" avg_ahb_ticks=", average);
    nx_board_uint(" peak_ahb_ticks=", a->decode_peak_ticks);
    nx_board_uint(" cache=", nx_board_cache_mode());
    nx_board_log("\r\n");
    struct nx_net_stream_stats net = nx_net_stream_stats();
    nx_board_uint("MP3 buffers input=", (unsigned)a->input_size);
    nx_board_uint(" TCP=", net.ring_bytes);
    nx_board_uint(" TCP_peak=", net.ring_peak);
    nx_board_uint(" TCP_refused=", net.refused_bytes);
    nx_board_uint(" decoder_blocked=", net.blocked_calls);
    nx_board_uint(" TCP_received=", net.tcp_input_calls);
    nx_board_uint(" TCP_credited=", net.credit_bytes);
    nx_board_uint(" rx_pause_ms=", net.rx_pause_peak_ms);
    nx_board_uint(" window_resends=", net.window_resends);
    nx_board_uint(" net_rx_rejected=", net.ingress_rejected);
#ifdef NX_BOARD_TLS
    nx_board_uint(" TLS_record_us=", net.tls_record_peak_us);
#endif
#ifdef NX_BOARD_WPA2
    nx_board_uint(" prefetch=", compressed.size);
    nx_board_uint(" primed=", compressed.primed);
    /* Each interval includes the hardware service callbacks it invoked.
     * Decoder time above is a subset of audio_ms. */
    nx_board_uint("\r\nMP3 work wifi_ms=", (uint32_t)(radio.wifi_ticks / 74957u));
    nx_board_uint(" net_ms=", (uint32_t)(radio.net_ticks / 74957u));
    nx_board_uint(" audio_ms=", (uint32_t)(radio.audio_ticks / 74957u));
#endif
    nx_board_log("\r\n");
}
#endif
static bool prepare_playback(struct standalone_radio *r)
{
#ifdef NX_BOARD_AUDIO
    nx_board_audio_long_lead(false);
    if (!r->cache_selected) {
        /* 11:46 passed sustained LAN playback with CPU SDRAM cached.
         * Configure it after the bootloader, Ethernet and GUI are ready. */
        r->cache_selected = nx_board_cache_profile(1);
        nx_board_log(r->cache_selected ? "CACHE enabled for playback\r\n" :
                                          "CACHE using flat playback mode\r\n");
    }
    if (!nx_board_cache_start()) {
        nx_board_log("ARM926 instruction cache unavailable\r\n");
        return false;
    }
    nx_board_log("ARM926 I-cache active, DMA uncached\r\n");
#else
    (void)r;
#endif
    return true;
}

static void tone(void *context, int bass, int treble)
{
    struct standalone_radio *r = context;
#ifdef NX_BOARD_WPA2
    if (r->stream_uses_wlan) {
        bass = 0;
        treble = 0;
    }
#endif
    nx_pcm_set_tone(&r->audio.pipeline.output, bass, treble);
}

static void play(void *context, unsigned request, const char *url)
{
    struct standalone_radio *r = context;
    if (r->net_ready) nx_net_stop(request);
    end_audio(r, NX_STOPPED);
    if (!prepare_playback(r)) {
        nx_device_player(request, NX_OUTPUT_ERROR);
        return;
    }
    bool link_ready = r->lan_selected;
#ifdef NX_BOARD_WPA2
    link_ready = link_ready || r->wifi == WIFI_READY;
#endif
    if (r->net_ready && link_ready) r->audio_token = nx_standalone_audio_open(&r->audio);
    if (!r->audio_token) {
        nx_board_log("MP3 sink or network unavailable\r\n");
        nx_device_player(request, r->board->audio ? NX_PLAY_ERROR : NX_OUTPUT_ERROR);
        return;
    }
    r->player_request = request;
    r->stream_bytes = 0;
#ifdef NX_BOARD_WPA2
    /* A stream keeps the transport selected when it opens, even if a
     * later network change leaves buffered data to play out. */
    r->stream_uses_wlan = !r->lan_selected;
    tone(r, nx_bass(), nx_treble());

    static const unsigned kib[] = {128, 256, 32, 0};
    nx_mp3_buffer_reset(&compressed, r->lan_selected ? 0 : kib[r->buffer_profile] * 1024u);
#ifdef NX_BOARD_AUDIO
    nx_board_audio_buffered(compressed.target != 0);
#ifdef __arm__
    r->wifi_ticks = r->net_ticks = r->audio_ticks = 0;
#endif
#endif
#endif
#ifdef NX_BOARD_AUDIO
    if (r->override_url[0]) {
        nx_board_log("LAN test URL active for this play\r\n");
        url = r->override_url;
    }
#endif
    nx_board_log("MP3 connecting\r\n");
    nx_net_play(request, url);
}

static void play_tone(void *context, unsigned request)
{
    struct standalone_radio *r = context;
    if (r->net_ready) nx_net_stop(request);
    end_audio(r, NX_STOPPED);
    if (!prepare_playback(r) || !nx_standalone_audio_open_tone(&r->audio)) {
        nx_device_player(request, NX_OUTPUT_ERROR);
        return;
    }
#ifdef NX_BOARD_AUDIO
    nx_board_audio_buffered(false);
#endif
    r->player_request = request;
    r->stream_bytes = 0;
}

static void stop(void *context, unsigned request)
{
    struct standalone_radio *r = context;
    if (r->net_ready) nx_net_stop(request);
    end_audio(r, NX_STOPPED);
}

static void volume(void *context, int db, int mute)
{
    struct standalone_radio *r = context;
    nx_standalone_audio_volume(&r->audio, db, mute);
#ifdef NX_BOARD_AUDIO
    nx_board_audio_mute(mute != 0);
#endif
}

static int settings_load(void *context, uint8_t data[NX_SNAPSHOT_BYTES])
{
#ifdef NX_BOARD_SETTINGS
    struct standalone_radio *r = context;
    size_t size = 0;
    if (r->settings_ready && nx_board_settings_load(data, NX_SNAPSHOT_BYTES, &size) == NX_STORE_OK)
        return (int)size;
#else
    (void)context;
    (void)data;
#endif
    return 0;
}

static int settings_save(void *context, const uint8_t data[NX_SNAPSHOT_BYTES], unsigned size)
{
    (void)size;
#ifdef NX_BOARD_SETTINGS
    struct standalone_radio *r = context;
    if (r->settings_ready) {
        bool writable = true;
#ifdef NX_BOARD_LCD_FINE
        /* Mask timer IRQs for the entire cache and NOR transaction. */
        nx_board_lcd_fine_pause();
#endif
#ifdef NX_BOARD_AUDIO
        bool cached = nx_board_cache_mode() != 0;
        if (cached) writable = nx_board_cache_profile(0);
#endif
        int saved = writable && nx_board_settings_save(data, size) == NX_STORE_OK;
#ifdef NX_BOARD_AUDIO
        if (cached && writable && !nx_board_cache_profile(1))
            nx_board_log("SETTINGS: CPU-Cache blieb im flachen Modus\r\n");
#endif
#ifdef NX_BOARD_LCD_FINE
        nx_board_lcd_fine_resume();
#endif
#ifdef NX_BOARD_WEB
        nx_web_set_device_storage(saved,
#ifdef NX_BOARD_WPA2
                                  1
#else
                                  0
#endif
        );
#endif
        return saved;
    }
#else
    (void)context;
    (void)data;
#endif
    return 0;
}

#ifdef NX_BOARD_SETTINGS
static void service_settings(struct standalone_radio *r)
{
    if (!r->settings_ready || !r->device.save_pending) return;
    uint32_t now = nx_board_millis(NULL);
    if (r->save_seen != r->device.save_revision) {
        r->save_seen = r->device.save_revision;
        r->save_at = now + 800;
    }
    if (r->player_request || (int32_t)(now - r->save_at) < 0) return;
#ifdef NX_BOARD_WPA2
    if (r->wifi == WIFI_PREPARE || r->wifi == WIFI_ASSOCIATE || r->wifi == WIFI_ADDRESS) return;
#endif
    int saved = nx_device_save(&r->device);
    nx_board_log(saved ? "SETTINGS gespeichert\r\n" : "SETTINGS Schreibfehler\r\n");
    if (!saved) r->save_at = now + 15000;
}
#endif

static void maintenance(void *context, const char *address)
{
    (void)context;
    (void)address;
    nx_board_log("Firmware-Wiederherstellung: Bootloader\r\n");
}

#ifdef NX_BOARD_WPA2
static void access_point_connected(struct standalone_radio *r)
{
    switch (r->wlan_ap.phase) {
    case AP_REJOIN_ANY_SCAN:
    case AP_REJOIN_SCAN: {
        struct nx_wlan_access_point current;
        if (nx_wlan_link_current_ap(&current)) {
            unsigned index = 0;
            while (index < r->wlan_ap.count && memcmp(r->wlan_ap.list[index].bssid, current.bssid, 6))
                ++index;
            if (index == NX_WLAN_AP_MAX) --index;
            if (index == r->wlan_ap.count) ++r->wlan_ap.count;
            current.current = 1;
            r->wlan_ap.list[index] = current;
        }
        finish_access_point(r, NX_WLAN_AP_LIST);
        break;
    }
    case AP_JOIN_SELECTED:
        finish_access_point(r, NX_WLAN_AP_CONNECTED);
        break;
    case AP_RESTORE:
    case AP_REJOIN_ANY:
        finish_access_point(r, NX_WLAN_AP_RESTORED);
        break;
    default: break;
    }
}
#endif

static void network_status(void *context, unsigned request, int state, const char *address)
{
    struct standalone_radio *r = context;
    r->ui_pending = true;
    nx_device_net(request, state, address);
    if (state == NX_NET_UP) {
        nx_board_log(r->lan_selected ? "LAN IPv4 " : "WLAN IPv4 ");
        nx_board_log(address);
        nx_board_log("\r\n");
#ifdef NX_BOARD_WPA2
        if (r->wifi == WIFI_ADDRESS && request == r->wifi_config) {
            r->wifi = WIFI_READY;
            reset_candidates(r);
            report_wlan(NX_WEB_WLAN_CONNECTED);
            access_point_connected(r);
        }
#endif
    }
}

#ifdef NX_BOARD_WPA2
/* One web request may supply two independent, single-use branches. Neither
 * branch is persisted. Each candidate gets its own SNonce and NOR successor,
 * even if the previous commit failed with an uncertain outcome. */
static bool candidate_seed(struct standalone_radio *r, uint8_t seed[32])
{
#ifdef NX_BOARD_WEB
    if (!r->wifi_second) {
        uint8_t input[32];
        if (nx_web_take_wlan_seed(input, sizeof input)) {
            r->wifi_fresh = nx_wpa2_browser_nonce(input, ++r->wifi_attempt,
                nx_board_millis(NULL), seed, r->wifi_retry_seed);
            clear_nonce(input);
            return r->wifi_fresh;
        }
    } else if (r->wifi_fresh) {
        memcpy(seed, r->wifi_retry_seed, NX_WLAN_SEED_BYTES);
        clear_nonce(r->wifi_retry_seed);
        return true;
    }
#else
    (void)r;
#endif
    return nx_wlan_get_seed(seed);
}

enum wpa_start_result { WPA_START_ERROR, WPA_START_OK, WPA_START_STORAGE, WPA_START_AP_FAILED };

/* Preserve every basic rate required by the BSS. A ceiling affects
 * optional rates only, and the 1 Mbps TX trial needs explicit AP support. */
static bool station_rates(struct standalone_radio *r, struct nx_wpa2_ap *ap)
{
    if (!ap->rate_count || ap->rate_count > sizeof ap->rates) return false;
    static const unsigned ceiling[] = {0, 12, 24, 48}; /* units of 500 kbit/s */
    unsigned limit = ceiling[r->rate_profile];
    if (r->wifi_basic_rates) nx_wpa2_prefer_basic_rates(ap);
    unsigned count = 0;
    bool can_cck = false;
    for (unsigned i = 0; i < ap->rate_count; ++i) {
        unsigned value = ap->rates[i] & 127;
        if (!limit || (ap->rates[i] & 128) || value <= limit) {
            if (value == 2) can_cck = true;
            ap->rates[count++] = ap->rates[i];
        }
    }
    if (count) ap->rate_count = count;
    return nx_board_wlan_set_cck_tx(r->wifi_cck && can_cck);
}

static bool find_candidate(struct standalone_radio *r, struct nx_wpa2_ap *ap)
{
    const char *ssid = nx_config_text(NX_SSID);
    if (r->wlan_ap.phase == AP_JOIN_SELECTED)
        return nx_wlan_link_find_ap(ssid, &r->wlan_ap.target, ap);
    if (r->wlan_ap.phase == AP_REJOIN_SCAN || r->wlan_ap.phase == AP_RESTORE)
        return nx_wlan_link_find_ap(ssid, &r->wlan_ap.original, ap);
    if (nx_wlan_link_find(ssid, r->wifi_second ? r->wifi_first : NULL, ap)) return true;
    /* A pinned channel may contain a single AP. If it already completed
     * WPA2, let it compete again after a pre-lease link failure. The fresh
     * scan must succeed and the second attempt still needs its own seed. */
    if (!r->wifi_second || !r->wifi_retry_address) return false;
    nx_board_log("WLAN: erneute Suche nach Ausfall vor IP-Zuweisung\r\n");
    return nx_wlan_link_find(ssid, NULL, ap);
}

static enum wpa_start_result wpa_start(struct standalone_radio *r)
{
    uint8_t seed[32], next_seed[32], snonce[32];
    struct nx_wpa2_ap ap;
    enum wpa_start_result result = WPA_START_ERROR;
    bool ready = candidate_seed(r, seed) && nx_wifi_key()[0] &&
                 nx_wpa2_nonce_step(seed, snonce, next_seed);
    clear_nonce(seed);
    if (!ready) {
        nx_board_log("WLAN: WPA2-Schluessel oder Zufallsdaten fehlen\r\n");
    } else if (find_candidate(r, &ap)) {
        if (!station_rates(r, &ap)) {
            clear_nonce(next_seed);
            clear_nonce(snonce);
            return WPA_START_ERROR;
        }
        if (!r->wifi_second) memcpy(r->wifi_first, ap.bssid, sizeof r->wifi_first);
        bool saved = false;
        if (r->settings_ready && nx_wlan_set_seed(next_seed)) {
            r->device.save_pending = 1;
            saved = nx_device_save(&r->device);
        }
        /* A seed read from settings is safe to use only after advancing it on NOR.
         * Fresh browser entropy is never persisted or reused for another attempt. */
        if (!saved) {
            nx_wlan_clear_seed();
            nx_board_log(r->wifi_fresh ? "WLAN: Verbindung mit einmaligen Browser-Zufallsdaten\r\n" :
                                        "WLAN: Zufallszustand konnte nicht gespeichert werden\r\n");
        }
        if (saved || r->wifi_fresh) {
            result = nx_wlan_link_open(&ap, nx_wifi_key(), snonce) ? WPA_START_OK : WPA_START_AP_FAILED;
        } else {
            result = WPA_START_STORAGE;
        }
    }
    clear_nonce(next_seed);
    clear_nonce(snonce);
    return result;
}

static void reconnect_access_point(struct standalone_radio *r, enum access_point_phase phase)
{
    nx_net_link(0);
    nx_wlan_link_close();
#ifdef NX_LIVE_SCAN
    r->scan_guard = false;
#endif
    reset_candidates(r);
    r->wlan_ap.phase = phase;
    r->wifi = WIFI_PREPARE;
    nx_device_net(r->wifi_config, NX_NET_CONNECTING, "");
    report_wlan(NX_WEB_WLAN_CONNECTING);
    r->ui_pending = true;
}

static void service_access_point(struct standalone_radio *r)
{
    enum access_point_phase phase = r->wlan_ap.phase;
    if (phase == AP_JOIN_SELECTED && !nx_wlan_ap_pending(r->wlan_ap.request)) {
        reconnect_access_point(r, AP_RESTORE);
        return;
    }
    if (phase != AP_QUEUE_SCAN && phase != AP_QUEUE_SWITCH) return;
    if (!nx_wlan_ap_pending(r->wlan_ap.request)) {
        finish_access_point(r, NX_WLAN_AP_FAILED);
        return;
    }
    if (r->player_request || r->audio_token) {
        finish_access_point(r, NX_WLAN_AP_STOP_FIRST);
        return;
    }
    if (r->lan_selected || r->wifi != WIFI_READY ||
        !nx_wlan_link_current_ap(&r->wlan_ap.original)) {
        finish_access_point(r, NX_WLAN_AP_FAILED);
        return;
    }
    if (phase == AP_QUEUE_SWITCH) {
        if (!memcmp(r->wlan_ap.target.bssid, r->wlan_ap.original.bssid, 6)) {
            finish_access_point(r, NX_WLAN_AP_CONNECTED);
            return;
        }
        reconnect_access_point(r, AP_JOIN_SELECTED);
        return;
    }
    reconnect_access_point(r, AP_REJOIN_SCAN);
    r->wlan_ap.count = nx_wlan_link_scan_aps(nx_config_text(NX_SSID),
                                          r->wlan_ap.list, NX_WLAN_AP_MAX);
}

static void wifi_failed(struct standalone_radio *r, enum nx_web_wlan_state reason)
{
    if (reason != NX_WEB_WLAN_STORAGE_FAILED) {
        switch (r->wlan_ap.phase) {
        case AP_JOIN_SELECTED:
            reconnect_access_point(r, AP_RESTORE);
            return;
        case AP_REJOIN_SCAN:
            reconnect_access_point(r, AP_REJOIN_ANY_SCAN);
            return;
        case AP_RESTORE:
            reconnect_access_point(r, AP_REJOIN_ANY);
            return;
        default: break;
        }
    }
    finish_access_point(r, NX_WLAN_AP_FAILED);
    if (!r->lan_selected) nx_net_link(0);
    nx_wlan_link_close();
    r->wifi = WIFI_IDLE;
    reset_candidates(r);
    r->ui_pending = true;
    if (nx_wlan_restore_previous()) {
        nx_board_log("WLAN: Wechsel fehlgeschlagen, vorheriges WLAN verbinden\r\n");
        report_wlan(NX_WEB_WLAN_CONNECTING);
        return;
    }
    nx_wlan_fallback_to_lan();
    report_wlan(reason);
    nx_board_log("WLAN: LAN wird wiederhergestellt\r\n");
}

static void try_next_ap(struct standalone_radio *r)
{
    if (r->wifi_second || r->wifi == WIFI_READY || r->wlan_ap.phase == AP_JOIN_SELECTED ||
        r->wlan_ap.phase == AP_REJOIN_SCAN || r->wlan_ap.phase == AP_RESTORE) {
        wifi_failed(r, NX_WEB_WLAN_FAILED);
        return;
    }
    if (!r->lan_selected) nx_net_link(0);
    nx_wlan_link_close();
    r->wifi_retry_address = r->wifi == WIFI_ADDRESS;
    r->wifi_second = true;
    r->wifi = WIFI_PREPARE;
    report_wlan(NX_WEB_WLAN_CONNECTING);
    nx_device_net(r->wifi_config, NX_NET_CONNECTING, "");
    r->ui_pending = true;
    nx_board_log("WLAN: Suche nach weiterem Zugangspunkt\r\n");
}

static void receive_wlan(const uint8_t *data, size_t size)
{
    ++radio.received;
#ifdef NX_BOARD_IR_DIAG
    enum nx_keys_ir_phase phase = nx_keys_ir_phase_set(NX_KEYS_IR_OTHER);
#endif
    nx_net_receive(data, size);
#ifdef NX_BOARD_IR_DIAG
    nx_keys_ir_phase_set(phase);
#endif
}

#ifdef NX_BOARD_AUDIO
static bool wifi_audio_catchup(const struct standalone_radio *r)
{
    return r->wifi == WIFI_READY && !r->lan_selected && r->player_request &&
           compressed.primed && (r->audio.pipeline.codec == NX_CODEC_MP3 ||
                                 r->audio.pipeline.source_rate == 48000u);
}

static bool audio_priority(const struct standalone_radio *r)
{
    bool resampled = r->audio.pipeline.source_rate == 48000u;
    unsigned reserve = resampled ? 49152u : 32768u;
    /* Let the decoder catch up when it already has compressed data.
     * Keep the existing RX thresholds for native-rate and resampled audio. */
    unsigned input_reserve = resampled ? 32u * 1024u : 64u * 1024u;
    return r->wifi == WIFI_READY && !r->lan_selected && r->player_request &&
           compressed.primed && compressed.size >= input_reserve &&
           nx_board_audio_queued() < reserve;
}
#endif

static void service_wifi(struct standalone_radio *r)
{
    if (r->wlan_ap.request) service_access_point(r);
    if (r->wifi == WIFI_IDLE) return;
    if (r->wifi == WIFI_PREPARE) {
        enum wpa_start_result result = wpa_start(r);
        if (result == WPA_START_OK) r->wifi = WIFI_ASSOCIATE;
        else if (result == WPA_START_AP_FAILED) try_next_ap(r);
        else wifi_failed(r, result == WPA_START_STORAGE ? NX_WEB_WLAN_STORAGE_FAILED : NX_WEB_WLAN_FAILED);
        return;
    }
    enum nx_wlan_receive mode = NX_WLAN_RX_NORMAL;
#ifdef NX_BOARD_AUDIO
    /* With compressed data in reserve, give the decoder more turns to
     * refill the hardware PCM queue before draining another RX burst. */
    uint32_t now = nx_board_millis(NULL);
    bool refill = audio_priority(r);
    if (refill) mode = NX_WLAN_RX_LIMITED;
    /* A high-rate 48 kHz stream cannot refill its input reserve if we
     * limit it to two FIFO events per 100 ms. Keep small receive batches
     * in each turn until the start reserve has recovered. */
    if (refill && wifi_audio_catchup(r) &&
        (r->audio.pipeline.codec == NX_CODEC_MP3 || compressed.eof ||
         compressed.size >= compressed.target)) {
        if ((int32_t)(now - r->wifi_rx_at) >= 0)
            r->wifi_rx_at = now + AUDIO_RX_INTERVAL_MS;
        else mode = NX_WLAN_RX_DEFERRED;
    } else {
        r->wifi_rx_at = now;
    }
#endif
    enum nx_wlan_link_state state = nx_wlan_link_step(r->lan_selected ? NULL : receive_wlan, mode);
#ifdef NX_LIVE_SCAN
    if (r->scan_guard && (int32_t)(nx_board_millis(NULL) - r->scan_guard_until) >= 0)
        r->scan_guard = false;
    if (state == NX_WLAN_LINK_ERROR && r->wifi == WIFI_READY && r->scan_guard) {
        recover_scan(r);
        return;
    }
#endif
    if (state == NX_WLAN_LINK_ERROR ||
        (r->wifi == WIFI_ADDRESS && (int32_t)(nx_board_millis(NULL) - r->wifi_deadline) >= 0)) {
        try_next_ap(r);
        return;
    }
    if (r->wifi != WIFI_ASSOCIATE || state != NX_WLAN_LINK_UP) return;
    nx_net_link(0);
    r->lan_selected = false;
    if (!nx_net_use_mac(nx_wlan_link_address())) {
        wifi_failed(r, NX_WEB_WLAN_FAILED);
        return;
    }
    r->wifi = WIFI_ADDRESS;
    report_wlan(NX_WEB_WLAN_DHCP);
    r->wifi_deadline = nx_board_millis(NULL) + 16000;
    nx_net_dhcp_request_unicast(r->wifi_unicast_dhcp);
    configure_ip(r->wifi_config);
    nx_net_link(1);
}

static int send_network(void *context, const uint8_t *data, size_t size)
{
    struct standalone_radio *r = context;
    if (r->lan_selected) return nx_board_transmit(context, data, size);
#ifdef NX_BOARD_IR_DIAG
    enum nx_keys_ir_phase phase = nx_keys_ir_phase_set(NX_KEYS_IR_WLAN_TX);
#endif
    int result = nx_wlan_link_transmit(data, size);
#ifdef NX_BOARD_IR_DIAG
    nx_keys_ir_phase_set(phase);
#endif
    return result;
}

static void network_trace(const char *text)
{
    if (!radio.lan_selected && text[0] == 'L' && text[1] == 'A' && text[2] == 'N' && text[3] == ' ') {
        nx_board_log("WLAN");
        text += 3;
    }
    nx_board_log(text);
}
#ifdef NX_BOARD_AUDIO
static void wlan_diagnostics(void)
{
    struct nx_board_wlan_rx_stats rx = nx_board_wlan_rx_stats();
    struct nx_wlan_link_stats link = nx_wlan_link_stats();
    nx_board_uint("WLAN diag profile promisc=", rx.promiscuous);
    nx_board_uint(" selected=", rx.selected_promiscuous);
    nx_board_uint(" unicast_dhcp=", radio.wifi_unicast_dhcp);
    nx_board_uint(" basic_rates=", radio.wifi_basic_rates);
    nx_board_uint(" ofdm=", rx.ofdm);
    nx_board_uint(" selected_ofdm=", rx.selected_ofdm);
    nx_board_uint(" channel=", rx.channel);
    nx_board_uint(" selected_channel=", rx.selected_channel);
    nx_board_uint(" antenna=", rx.antenna);
    nx_board_uint(" selected_antenna=", rx.selected_antenna);
    nx_board_uint(" rf_init=", rx.rf_init);
    nx_board_uint(" selected_rf_init=", rx.selected_rf_init);
    nx_board_uint(" cck=", rx.cck_tx);
    nx_board_uint(" selected_cck=", radio.wifi_cck);
    nx_board_uint(" rates=", radio.rate_profile);
    nx_board_uint(" buffer=", radio.buffer_profile);
    nx_board_log("\r\n");
    nx_board_uint("WLAN diag TX data queued=", link.queued);
    nx_board_uint(" complete=", link.complete);
    nx_board_uint(" ack=", link.acked);
    nx_board_uint(" attempts=", link.attempts);
    nx_board_uint(" suppressed=", link.suppressed);
    nx_board_uint(" phy_error=", link.phy_error);
    nx_board_uint(" timeout=", link.timeout);
    nx_board_uint(" status_errors=", link.status_errors);
    nx_board_uint(" max_completed_ms=", link.max_completed_ms);
    nx_board_uint(" late_complete=", link.late_complete);
    nx_board_uint(" last_suppression=", link.last_suppression);
    nx_board_uint(" last_phy=", link.last_phy_status);
    nx_board_uint(" first_sequence=", link.first_sequence);
    nx_board_uint(" last_sequence=", link.last_sequence);
    nx_board_uint(" sequence_errors=", link.sequence_errors);
    nx_board_log("\r\n");
    nx_board_uint("WLAN diag PIO ready=", rx.pio.frame_ready);
    nx_board_uint(" data_ready=", rx.pio.data_ready);
    nx_board_uint(" frames=", rx.pio.frames);
    nx_board_uint(" timeouts=", rx.pio.timeouts);
    nx_board_uint(" io=", rx.pio.io_errors);
    nx_board_uint(" fcs_flag=", rx.pio.fcs_flag);
    nx_board_uint(" fcs_mismatch=", rx.pio.fcs_mismatch);
    nx_board_uint(" decrypt_attempted=", rx.pio.decrypt_attempted);
    nx_board_uint(" decrypt=", rx.pio.decrypt_error);
    nx_board_uint(" phy=", rx.pio.phy_error);
    nx_board_uint(" phy_status=", rx.pio.phy_status_error);
    nx_board_uint(" plcp_rate=", rx.pio.plcp_rate_error);
    nx_board_uint(" length=", rx.pio.length_error);
    nx_board_uint(" channel=", rx.pio.channel_error);
    nx_board_uint(" ofdm_headers=", rx.pio.ofdm_headers);
    nx_board_uint(" ofdm_frames=", rx.pio.ofdm_frames);
    nx_board_uint(" aux_headers=", rx.pio.aux_headers);
    nx_board_uint(" aux_frames=", rx.pio.aux_frames);
    nx_board_log("\r\n");
    nx_board_uint("WLAN diag RX filtered=", rx.filtered);
    nx_board_uint(" management=", rx.accepted_management);
    nx_board_uint(" data=", rx.accepted_data);
    nx_board_uint(" protected_unicast=", rx.protected_unicast);
    nx_board_uint(" protected_group=", rx.protected_group);
    nx_board_uint(" ofdm_data=", rx.ofdm_data);
    nx_board_uint(" bad_ap_data=", rx.bad_ap_data);
    nx_board_uint(" bad_ap_protected=", rx.bad_ap_protected);
    nx_board_log("\r\n");
    nx_board_uint("WLAN diag flow deferred=", link.deferred);
    nx_board_uint(" full=", link.full);
    nx_board_uint(" peak=", link.peak);
    nx_board_uint(" max_poll_ms=", link.max_poll_ms);
    nx_board_uint(" rx_limit=", link.rx_limit);
    nx_board_uint(" prefetch=", compressed.size);
    nx_board_uint(" target=", compressed.target);
    nx_board_log("\r\n");
    nx_board_uint("WLAN diag air retries=", rx.retries);
    nx_board_uint(" cck_data=", rx.cck_data);
    nx_board_uint(" low_ofdm=", rx.low_ofdm);
    nx_board_uint(" high_ofdm=", rx.high_ofdm);
    nx_board_uint(" plcp_crc_ok=", rx.pio.plcp_crc_ok);
    nx_board_uint(" plcp_bit1=", rx.pio.plcp_bit1);
    nx_board_uint(" phy_bit1_ok=", rx.pio.phy_bit1_frames);
    nx_board_uint(" plcp_phy=", rx.pio.plcp_last_phy);
    nx_board_uint(" plcp_signal=", rx.pio.plcp_last_signal);
    nx_board_uint(" plcp_length=", rx.pio.plcp_last_length);
    nx_board_log("\r\n");
    nx_board_uint("WLAN diag JSSI cck_n=", rx.jssi_cck.samples);
    nx_board_uint(" cck_raw=", rx.jssi_cck.last);
    nx_board_uint(" ofdm_n=", rx.jssi_ofdm.samples);
    nx_board_uint(" ofdm_raw=", rx.jssi_ofdm.last);
    nx_board_log("\r\n");
    nx_board_uint("WLAN diag CCMP pairwise=", link.receive.pairwise);
    nx_board_uint(" group=", link.receive.group);
    nx_board_uint(" replay=", link.receive.replay);
    nx_board_uint(" mic=", link.receive.mic);
    nx_board_uint(" format=", link.receive.format);
    nx_board_uint(" ethernet=", link.receive.ethernet);
    nx_board_uint(" other=", link.receive.other);
    nx_board_uint(" m3_retries=", link.receive.m3_retries);
    nx_board_log("\r\n");
}
#endif
#endif

static size_t mp3(void *context, unsigned request, const uint8_t *bytes, size_t size)
{
    struct standalone_radio *r = context;
    if (request != r->player_request || r->audio.tone_active) return size;
#if defined(NOXON_AAC) || defined(NOXON_OPUS)
    if (!r->stream_bytes) {
#ifdef NOXON_AAC
        if (nx_net_stream_is_aac(request)) {
            nx_audio_select_aac(&r->audio.pipeline, r->audio_token);
            if (r->aac_force_core) noxon_aac_use_core(&r->audio.pipeline.aac);
        }
#endif
#ifdef NOXON_OPUS
        if (nx_net_stream_is_opus(request)) nx_audio_select_opus(&r->audio.pipeline, r->audio_token);
#endif
#ifdef NX_BOARD_AUDIO
        if (r->audio.pipeline.codec != NX_CODEC_MP3) {
            nx_board_audio_buffered(true);
            nx_board_audio_long_lead(true);
        }
#endif
    }
#endif
    size_t accepted;
#ifdef NX_BOARD_WPA2
    if (compressed.target) {
#ifdef NX_BOARD_AUDIO
        /* Credit only a small burst above the compressed startup reserve while
         * PCM is low. More TCP work at that point delays the next MP3 decode. */
        unsigned queued = nx_board_audio_queued();
        unsigned limit = compressed.target + 16u * 1024u;
        if (queued > 44100u) limit += (queued - 44100u) * 8u;
        unsigned room = compressed.size < limit ? limit - compressed.size : 0;
        if (size > room) size = room;
#endif
        accepted = nx_mp3_buffer_push(&compressed, bytes, size);
    } else
#endif
        accepted = nx_standalone_audio_push(&r->audio, r->audio_token, bytes, size);
    if (!r->stream_bytes && accepted) {
        nx_board_log(codec_name(r->audio.pipeline.codec));
        nx_board_log(" HTTP data\r\n");
    }
    r->stream_bytes += (uint32_t)accepted;
    return accepted;
}

static void stream_end(void *context, unsigned request, int error)
{
    struct standalone_radio *r = context;
    if (request != r->player_request || r->audio.tone_active) return;
    if (error) {
        nx_board_log("MP3 network error\r\n");
        end_audio(r, NX_PLAY_ERROR);
    }
    else {
        nx_board_log("MP3 source EOF\r\n");
#ifdef NX_BOARD_WPA2
        if (compressed.target) {
            compressed.eof = true;
            return;
        }
#endif
        nx_standalone_audio_eof(&r->audio, r->audio_token);
    }
}

#ifdef NX_BOARD_AUDIO
static bool read_test_url(struct standalone_radio *r, int byte)
{
    if (!r->url_edit) {
        if (byte != 'O') return false;
        if (!r->player_request && r->board->audio) {
            r->url_edit = true;
            r->url_length = 0;
            r->url_invalid = false;
        } else nx_board_log("LAN test URL requires stopped playback\r\n");
        return true;
    }
    if (byte == '\r' || byte == '\n') {
        bool http = r->url_length > 7;
        static const char scheme[] = "http://";
        for (unsigned i = 0; http && i < sizeof scheme - 1; ++i)
            if (r->pending_url[i] != scheme[i]) http = false;
        if (r->url_invalid || (r->url_length && !http)) {
            nx_board_log("LAN test URL invalid\r\n");
        } else {
            for (unsigned i = 0; i < r->url_length; ++i) r->override_url[i] = r->pending_url[i];
            r->override_url[r->url_length] = '\0';
            nx_board_log(http ? "LAN test URL set\r\n" : "LAN test URL cleared\r\n");
        }
        r->url_edit = false;
    } else if (byte < 33 || byte > 126 || r->url_length >= sizeof r->pending_url - 1) {
        r->url_invalid = true;
    } else r->pending_url[r->url_length++] = (char)byte;
    return true;
}
#endif

#ifdef NX_BOARD_LCD_GRAPHICS
static void sample_stream_buffer(struct standalone_radio *r, uint32_t now)
{
    if ((int32_t)(now - r->buffer_sample_at) < 0) return;
    r->buffer_sample_at = now + 500;
    unsigned level = 0;
    if (r->player_request && !r->audio.tone_active) {
        unsigned filled = (unsigned)r->audio.pipeline.input_size + nx_net_stream_stats().ring_bytes;
        unsigned capacity = NX_COMPRESSED_CAPACITY + nx_net_stream_buffer_capacity();
#ifdef NX_BOARD_WPA2
        /* Past the WiFi priming target the stream already has its intended reserve. */
        filled += compressed.size;
        if (compressed.target) capacity += NX_MP3_BUFFER_CAPACITY;
#endif
        if (filled > capacity) filled = capacity;
        level = (filled * NX_BUFFER_LEVEL_MAX + capacity - 1) / capacity;
        /* Require two matching samples to avoid repainting through a burst. */
        if (r->buffer_sample != level) {
            r->buffer_sample = level;
            return;
        }
    }
    r->buffer_sample = level;
    if (nx_stream_buffer_update(level) &&
        (nx_page() == NX_MENU || nx_page() == NX_NOW_PLAYING)) {
        r->device.redraw = 1;
        r->ui_pending = true;
    }
}
#endif

#ifdef NX_BOARD_KEYS
static bool read_hardware_key(struct standalone_radio *r)
{
    int button;
    enum nx_press type;
    if (!nx_keys_poll(&button, &type)) return false;
#ifdef NX_BOARD_AUDIO
    ++r->key_events;
    if (nx_av_test_busy()) {
        if (type == NX_PRESS) nx_av_test_stop();
        return true;
    }
#endif
    int key_page = nx_page();
    nx_device_key(button, type);
    if (type != NX_RELEASE || key_page == NX_KEY_TEST ||
        (button >= NX_PRESET_1 && button <= NX_PRESET_5) ||
        (button >= NX_DIGIT_1 && button <= NX_DIGIT_9))
        r->ui_pending = true;
    return true;
}
#endif

#ifdef NX_BOARD_WEB
#if defined(NX_BOARD_AUDIO) && defined(__arm__) && defined(NX_BOARD_WPA2)
static uint32_t work_percent(uint64_t ticks, uint32_t elapsed_ms)
{
    uint64_t wall_ticks = (uint64_t)elapsed_ms * 74957u;
    if (ticks >= wall_ticks) return 100;
    return (uint32_t)((ticks * 100u + wall_ticks / 2u) / wall_ticks);
}
#endif

static void sample_debug(struct standalone_radio *r, uint32_t now)
{
    bool same_request = r->debug.request == r->player_request;
    uint32_t elapsed = now - r->debug.at;
    /* Update once per second, independently of how often the page polls. */
    if (same_request && (!r->player_request || elapsed < 1000u)) return;
    r->debug.rate_sample = same_request && !r->audio.tone_active;
    r->debug.input_kbps = r->debug.rate_sample ?
        (uint32_t)((uint64_t)(r->stream_bytes - r->debug.bytes) * 8u / elapsed) : 0;
    r->debug.bytes = r->stream_bytes;
    r->debug.at = now;
    r->debug.request = r->player_request;
#if defined(NX_BOARD_AUDIO) && defined(__arm__)
    const struct nx_audio *audio = &r->audio.pipeline;
    uint32_t frames = audio->decode_frames - r->debug.decode_frames;
    r->debug.decoder_us = same_request && frames ?
        (uint32_t)(((audio->decode_ticks - r->debug.decode_ticks) / frames) * 1000u / 74957u) : 0;
    r->debug.decode_ticks = audio->decode_ticks;
    r->debug.decode_frames = audio->decode_frames;
#ifdef NX_BOARD_WPA2
    r->debug.cpu_sample = same_request;
    if (same_request) {
        r->debug.cpu_audio_pct = work_percent(r->audio_ticks - r->debug.audio_ticks, elapsed);
        r->debug.cpu_net_pct = work_percent(r->net_ticks - r->debug.net_ticks, elapsed);
        r->debug.cpu_wlan_pct = work_percent(r->wifi_ticks - r->debug.wifi_ticks, elapsed);
    }
    r->debug.audio_ticks = r->audio_ticks;
    r->debug.net_ticks = r->net_ticks;
    r->debug.wifi_ticks = r->wifi_ticks;
#endif
#endif
}

static void web_debug(void *context, struct nx_web_debug *snapshot)
{
    const struct standalone_radio *r = context;
    if (r->net_ready && nx_network_status() == NX_NET_UP) {
        if (r->lan_selected) snapshot->link = NX_WEB_DEBUG_LAN;
#ifdef NX_BOARD_WPA2
        else if (r->wifi == WIFI_READY) snapshot->link = NX_WEB_DEBUG_WLAN;
#endif
    }
    snapshot->playing = r->player_request != 0;
    if (!snapshot->playing) return;
    snapshot->buffering = !r->player_announced;
    const struct nx_audio *audio = &r->audio.pipeline;
    if (r->audio.tone_active) {
        snapshot->codec = NX_WEB_DEBUG_TONE;
        snapshot->source_hz = snapshot->output_hz = 44100;
    } else {
        if (r->stream_bytes || audio->source_rate) {
            switch (audio->codec) {
            case NX_CODEC_MP3: snapshot->codec = NX_WEB_DEBUG_MP3; break;
            case NX_CODEC_AAC: snapshot->codec = NX_WEB_DEBUG_AAC; break;
            case NX_CODEC_OPUS: snapshot->codec = NX_WEB_DEBUG_OPUS; break;
            }
        }
        snapshot->source_hz = audio->source_rate;
        if (audio->source_rate) snapshot->output_hz = audio->output.sample_rate;
        snapshot->compressed_bytes = (uint32_t)audio->input_size;
#ifdef NX_BOARD_WPA2
        snapshot->compressed_bytes += compressed.size;
#endif
        struct nx_net_stream_stats net = nx_net_stream_stats();
        snapshot->tcp_buffer_bytes = net.ring_bytes;
        snapshot->tcp_window_retries = net.window_resends;
        snapshot->tcp_pause_ms = net.rx_pause_peak_ms;
        switch (nx_net_stream_transport(r->player_request)) {
        case NX_NET_STREAM_NONE: break;
        case NX_NET_STREAM_HTTP: snapshot->transport = NX_WEB_DEBUG_HTTP; break;
        case NX_NET_STREAM_HTTPS: snapshot->transport = NX_WEB_DEBUG_HTTPS; break;
        }
    }
#ifdef NX_BOARD_AUDIO
    if (r->audio.sink_started) {
        snapshot->pcm_frames = nx_board_audio_queued();
        snapshot->gaps = nx_board_audio_gaps();
        snapshot->underruns = nx_board_audio_underruns();
        snapshot->buffering = nx_board_audio_state() == 0;
    }
#endif
    if (r->debug.request != r->player_request) return;
    snapshot->rate_sample = r->debug.rate_sample;
    snapshot->input_kbps = r->debug.input_kbps;
#if defined(NX_BOARD_AUDIO) && defined(__arm__)
    snapshot->decoder_us = r->debug.decoder_us;
#ifdef NX_BOARD_WPA2
    snapshot->cpu_sample = r->debug.cpu_sample;
    if (snapshot->cpu_sample) {
        snapshot->cpu_audio_pct = r->debug.cpu_audio_pct;
        snapshot->cpu_net_pct = r->debug.cpu_net_pct;
        snapshot->cpu_wlan_pct = r->debug.cpu_wlan_pct;
    }
#endif
#endif
}
#endif

static void read_key(void)
{
    uint32_t now = nx_board_millis(NULL);
#ifdef NX_BOARD_WEB
    sample_debug(&radio, now);
#endif
#ifdef NX_BOARD_LCD_GRAPHICS
    sample_stream_buffer(&radio, now);
#endif
    if (nx_input_time(now)) {
        if (nx_page() == NX_NOW_PLAYING || nx_page() == NX_CLOCK_INFO) radio.device.redraw = 1;
        radio.ui_pending = true;
    }
#ifdef NX_BOARD_KEYS
    if (read_hardware_key(&radio)) return;
#endif
    const int key = nx_board_read_char();
#ifdef NX_BOARD_AUDIO
    if (key == 'V') {
        /* The first PHY check after a WLAN boot can log a link change.
         * Finish that line before starting the machine-readable reply. */
        bool carrier = nx_board_link();
        nx_board_uint("BOARD ms=", nx_board_millis(NULL));
        nx_board_uint(" player=", radio.player_request != 0);
        nx_board_uint(" test=", nx_av_test_busy());
        nx_board_uint(" lcd=", radio.board->lcd != NULL);
        nx_board_uint(" lan=", radio.lan_selected && radio.net_ready);
        nx_board_uint(" link=", carrier);
#ifdef NX_BOARD_WPA2
        nx_board_uint(" wifi=", radio.wifi);
#endif
        nx_board_uint(" store=", radio.settings_ready);
        nx_board_uint(" rx=", radio.received);
        nx_board_uint(" stream_bytes=", radio.stream_bytes);
        nx_board_uint(" keys=", radio.key_events);
        nx_board_uint(" cache=", nx_board_cache_mode());
        nx_board_uint(" uart_dropped=", nx_board_log_dropped());
        nx_board_log("\r\n");
        return;
    }
    if (nx_av_test_busy()) {
        if (key == 'x') nx_av_test_stop();
        return;
    }
#endif
#ifdef NX_BOARD_ETHERNET
    if (key >= 0 && nx_board_update_key(key, !radio.player_request)) return;
    if (key >= 0 && nx_board_restart_key(key, !radio.player_request &&
        (!radio.settings_ready || !radio.device.save_pending))) return;
#endif
#ifdef NX_BOARD_AUDIO
    if (key >= 0) {
        if (read_test_url(&radio, key)) return;
        if (!radio.player_request && radio.board->audio && nx_av_test_command(key)) return;
    }
#endif
    int code;
    switch (key) {
#ifdef NX_BOARD_IR_DIAG
    case '^':
        nx_keys_ir_diag_reset();
        return;
    case '|':
        nx_keys_ir_diag_report();
        return;
#ifdef NOXON_OPUS
    case '{':
    case '}':
        if (nx_opus_silk_service_enable) {
            bool enabled = key == '{';
            nx_opus_silk_service_enable(enabled);
            nx_board_uint("IRSILK enabled=", enabled);
            nx_board_log("\r\n");
        } else nx_board_log("IRSILK unavailable\r\n");
        return;
#endif
#endif
    case 'w': code = NX_UP; break;
    case 's': code = NX_DOWN; break;
    case 'a': code = NX_LEFT; break;
    case 'd': code = NX_RIGHT; break;
    case '\r': code = NX_OK; break;
    case 'h': code = NX_HOME; break;
    case 't': code = NX_STATIONS_KEY; break;
    case 'e': code = NX_SETTINGS_KEY; break;
    case 'l': code = NX_FAVORITES_KEY; break;
    case 'y': code = NX_FAVORITE_TOGGLE; break;
    case 'b': code = NX_FAVORITE_REMOVE; break;
    case 'D': code = NX_INFO_KEY; break;
    case 'o': code = NXK_POWER; break;
    case 'p': code = NX_PLAY; break;
    case 'x': code = NX_STOP; break;
#ifdef NOXON_AAC
    case 'u':
        if (radio.player_request) nx_board_log("AAC policy requires stopped playback\r\n");
        else {
            radio.aac_force_core = !radio.aac_force_core;
            nx_board_log(radio.aac_force_core ? "AAC policy: core\r\n" : "AAC policy: automatic\r\n");
        }
        return;
#endif
    case '+': code = NX_VOL_UP; break;
    case '-': code = NX_VOL_DOWN; break;
    case 'm': code = NX_MUTE; break;
    case '\b': case 127: code = NX_PREVIOUS; break;
    case '0': case '1': case '2': case '3': case '4':
    case '5': case '6': case '7': case '8': case '9':
        code = NX_DIGIT_0 + key - '0';
        break;
#if defined(NX_BOARD_WPA2) && defined(NX_BOARD_AUDIO)
    case 'J':
        wlan_diagnostics();
        return;
    case 'P':
        if (!radio.player_request) {
            radio.buffer_profile = (radio.buffer_profile + 1) % 4;
            nx_board_uint("WLAN diag buffer=", radio.buffer_profile);
            nx_board_log("\r\n");
        }
        return;
    case 'B':
    case 'C':
    case 'R':
    case 'E':
        if (radio.wifi != WIFI_IDLE) {
            nx_board_log("WLAN diag: aktiver WLAN-Link\r\n");
        } else if (key == 'C') {
            radio.wifi_cck = !radio.wifi_cck;
            nx_board_uint("WLAN diag cck=", radio.wifi_cck);
            nx_board_log("\r\n");
        } else if (key == 'R') {
            radio.rate_profile = (radio.rate_profile + 1) % 4;
            nx_board_uint("WLAN diag rates=", radio.rate_profile);
            nx_board_log("\r\n");
        } else if (key == 'B') {
            radio.wifi_basic_rates = !radio.wifi_basic_rates;
            nx_board_uint("WLAN diag basic_rates=", radio.wifi_basic_rates);
            nx_board_log("\r\n");
        } else {
            struct nx_board_wlan_rx_stats rx = nx_board_wlan_rx_stats();
            enum nx_board_wlan_antenna next = (rx.selected_antenna + 1) % (NX_WLAN_ANTENNA_AUX + 1);
            if (nx_board_wlan_set_rx_antenna(next)) {
                nx_board_uint("WLAN diag antenna=", next);
                nx_board_log("\r\n");
            }
        }
        return;
    case 'U':
    case 'I':
    case '[':
    case ']':
        if (radio.wifi != WIFI_IDLE) {
            nx_board_log("WLAN diag: aktiver WLAN-Link\r\n");
        } else {
            struct nx_board_wlan_rx_stats rx = nx_board_wlan_rx_stats();
            if (key == 'U') {
                if (!nx_board_wlan_set_ofdm(!rx.selected_ofdm)) return;
                nx_board_uint("WLAN diag OFDM=", !rx.selected_ofdm);
            } else if (key == 'I') {
                if (!nx_board_wlan_set_rf_init(!rx.selected_rf_init)) return;
                nx_board_uint("WLAN diag RF init=", !rx.selected_rf_init);
            } else {
                unsigned channel = (rx.selected_channel + (key == ']' ? 1u : 13u)) % 14u;
                if (!nx_board_wlan_set_station_channel(channel)) return;
                nx_board_uint("WLAN diag channel=", channel);
            }
            nx_board_log("\r\n");
        }
        return;
    case 'K':
        if (radio.wifi != WIFI_IDLE) {
            nx_board_log("WLAN diag: aktiver WLAN-Link\r\n");
        } else {
            struct nx_board_wlan_rx_stats rx = nx_board_wlan_rx_stats();
            if (nx_board_wlan_set_rx_promiscuous(!rx.selected_promiscuous))
                nx_board_log(rx.selected_promiscuous ? "WLAN diag RX standard\r\n" :
                                                      "WLAN diag RX mit Softwarefilter\r\n");
        }
        return;
    case 'L':
        if (radio.wifi != WIFI_IDLE) {
            nx_board_log("WLAN diag: aktiver WLAN-Link\r\n");
        } else {
            radio.wifi_unicast_dhcp = !radio.wifi_unicast_dhcp;
            nx_board_log(radio.wifi_unicast_dhcp ? "WLAN diag DHCP Unicast bevorzugt\r\n" :
                                                 "WLAN diag DHCP Broadcast angefordert\r\n");
        }
        return;
#endif
#ifdef NX_BOARD_LCD_FINE
    case 'F':
        nx_board_lcd_fine_report();
        return;
    case 'f':
        nx_board_lcd_fine_off();
        check_brightness(&radio);
        return;
    case 'g':
        if (radio.player_request || radio.audio_token || radio.fine_brightness) {
            nx_board_log("LCD probe requires STOP and static fallback\r\n");
        } else {
            radio.fine_brightness = nx_board_lcd_fine_enable();
            if (radio.fine_brightness) {
                nx_use_fine_brightness();
                radio.ui_pending = true;
            }
            nx_board_lcd_fine_report();
        }
        return;
#endif
#ifdef NX_BOARD_MQTT
    case 'M':
        report_mqtt(&radio);
        return;
#endif
#ifdef NX_BOARD_WLAN_DIAG
    case 'W':
#ifdef NX_BOARD_WLAN_FW_DIAG
    case 'Z':
    case 'N':
#endif
        if (radio.player_request || radio.audio_token
#ifdef NX_BOARD_WPA2
            || radio.wifi != WIFI_IDLE
#endif
        ) nx_board_log("WLAN probe requires STOP and no active WLAN link\r\n");
        else if (key == 'W') nx_board_wlan_probe();
#ifdef NX_BOARD_WLAN_FW_DIAG
        else if (key == 'Z') nx_board_wlan_start_test();
        else nx_board_wlan_scan(0);
#endif
        return;
#endif
#ifdef NX_BOARD_AUDIO
    case 'T':
    case 'G':
    case 'Y':
    case 'S':
    case 'Q':
        if (radio.player_request || radio.audio_token || !radio.board->audio) {
            nx_board_log("TEST blocked: stop playback, check audio board\r\n");
        } else if (key == 'Y') nx_av_test_sweep();
        else if (key == 'G') nx_av_test_qualify();
        else if (key == 'S') nx_av_test_verify();
        else nx_av_test_begin(key == 'Q');
        return;
    case 'v':
#ifdef __arm__
        report_decode(&radio.audio.pipeline);
#endif
        nx_board_audio_report();
        return;
    case 'i':
    case 'c':
        if (radio.player_request || radio.audio_token || !radio.board->audio) {
            nx_board_log("CACHE requires stopped playback\r\n");
        } else {
#ifdef NX_BOARD_LCD_FINE
            nx_board_lcd_fine_pause();
#endif
            if (nx_board_cache_profile(key == 'i' ? 0u : 1u)) {
                radio.cache_selected = true;
                nx_board_uint("CACHE selected=", nx_board_cache_mode());
                nx_board_log("\r\n");
            } else nx_board_log("CACHE selection failed\r\n");
#ifdef NX_BOARD_LCD_FINE
            nx_board_lcd_fine_resume();
#endif
        }
        return;
    case 'j':
    case 'k':
        nx_board_audio_precision(key == 'k');
        return;
    case 'z':
        nx_board_pcm_snapshot();
        return;
#endif
    case '?': {
        const char *rows[NX_ROWS];
        nx_lines(rows);
        for (int i = 0; i < NX_ROWS; ++i) {
#ifdef NX_BOARD_KEYS
            nx_keys_sample();
#endif
            nx_board_log(rows[i]);
            nx_board_log("\r\n");
        }
        return;
    }
    default: return;
    }
    nx_device_key(code, NX_PRESS);
    nx_device_key(code, NX_RELEASE);
    radio.ui_pending = true;
}

static void service_network(struct standalone_radio *r)
{
    if (!r->net_ready) return;
    uint32_t now = nx_board_millis(NULL);
    if ((int32_t)(now - r->link_poll_at) >= 0) {
        r->link_poll_at = now + 250;
        if (r->lan_selected) nx_net_link(nx_board_link());
    }
    for (unsigned i = 0; i < 8; ++i) {
        int size = nx_board_receive(r->receive, sizeof r->receive);
        if (!size) break;
        if (size > 0 && r->lan_selected) {
#if defined(NX_BOARD_KEYS) || defined(NX_BOARD_AUDIO) || defined(NX_BOARD_LCD_SELECT)
            nx_board_service();
#endif
            ++r->received;
            nx_net_receive(r->receive, (size_t)size);
        }
#if defined(NX_BOARD_KEYS) || defined(NX_BOARD_AUDIO) || defined(NX_BOARD_LCD_SELECT)
        nx_board_service();
#endif
    }
    nx_net_run();
}

static void service_audio(struct standalone_radio *r)
{
    if (!r->player_request) return;
#ifdef NX_BOARD_WPA2
    if (compressed.target) {
        const uint8_t *input;
        size_t count = nx_mp3_buffer_peek(&compressed, &input);
        if (!compressed.primed) return;
        /* Refill in batches for MP3. Refill earlier when the decoder
         * needs the rest of a larger frame, including at a ring wrap. */
        struct nx_audio *pipeline = &r->audio.pipeline;
        if (count && (pipeline->input_size < 1536u || pipeline->awaiting_input)) {
            size_t used = nx_standalone_audio_push(&r->audio, r->audio_token, input, count);
            nx_mp3_buffer_consume(&compressed, used);
        }
        if (!compressed.size && compressed.eof) {
            nx_standalone_audio_eof(&r->audio, r->audio_token);
            compressed.target = 0;
        }
    }
#endif
    int tone = r->audio.tone_active;
    enum nx_audio_status status = nx_standalone_audio_step(&r->audio);
#ifdef NX_BOARD_AUDIO
    nx_board_audio_poll();
    int hardware = nx_board_audio_state();
    if (hardware < 0) status = NX_AUDIO_ERROR;
    if (!hardware && status == NX_AUDIO_RUNNING) {
        if (r->player_announced && nx_alarm_stream_request(r->player_request)) {
            uint32_t now = nx_board_millis(NULL);
            if (!r->alarm_pcm_stalled) {
                r->alarm_pcm_stalled = true;
                r->alarm_pcm_stall_at = now;
            } else if (now - r->alarm_pcm_stall_at >= ALARM_PCM_STALL_MS) {
                nx_board_log("Alarm MP3 PCM stalled\r\n");
                nx_net_stop(r->player_request);
                end_audio(r, NX_PLAY_ERROR);
            }
        }
        return;
    }
    r->alarm_pcm_stalled = false;
#endif
    if (status == NX_AUDIO_RUNNING && !r->player_announced) {
        r->player_announced = true;
        r->ui_pending = true;
        nx_device_player(r->player_request, NX_PLAYING);
        if (tone) nx_board_log("Alarm tone PCM output\r\n");
        else {
            nx_board_log(codec_name(r->audio.pipeline.codec));
            nx_board_log(" PCM output\r\n");
        }
    } else if (status == NX_AUDIO_ENDED || status == NX_AUDIO_ERROR) {
        if (status == NX_AUDIO_ERROR)
            nx_board_log(tone ? "Alarm tone output error\r\n" : "MP3 output error\r\n");
        nx_net_stop(r->player_request);
        end_audio(r, status == NX_AUDIO_ENDED ? NX_STOPPED : NX_OUTPUT_ERROR);
    }
}

static void service_ui(struct standalone_radio *r)
{
    if (!r->ui_pending) return;
    r->ui_pending = false;
#ifdef NX_BOARD_LCD_GRAPHICS
    /* A clock redraw cannot be inferred from the eight diagnostic lines. */
    if (nx_page() == NX_NOW_PLAYING || nx_page() == NX_CLOCK_INFO) {
        const char *time = nx_clock_time();
        for (unsigned i = 0; i < sizeof r->displayed_time; ++i)
            if (r->displayed_time[i] != time[i]) r->device.redraw = 1;
    }
#endif
    if (!nx_device_step(&r->device)) r->ui_pending = true;
    const struct nx_clock_config *clock = nx_clock_config();
    if (r->net_ready) nx_net_ntp_set_server(clock->ntp ? clock->server : "");
}

#if defined(NX_BOARD_WPA2) && defined(NX_BOARD_AUDIO)
#ifdef __arm__
static uint32_t service_ticks(void)
{
    return *(const volatile uint32_t *)UINT32_C(0xffff0230);
}
#endif

static void playback_key_checkpoint(struct standalone_radio *r)
{
#ifdef NX_BOARD_KEYS
    /* Decoder and RX callbacks may sample IR but cannot dispatch keys while
     * those stacks are active. Dispatch the queued key between service calls. */
    if (wifi_audio_catchup(r) && read_hardware_key(r)) service_ui(r);
#else
    (void)r;
#endif
}

static void service_audio_turn(struct standalone_radio *r)
{
#ifdef __arm__
    unsigned request = r->player_request;
    uint32_t start = request ? service_ticks() : 0;
#endif
    service_audio(r);
#ifdef __arm__
    if (request && r->player_request == request) r->audio_ticks += service_ticks() - start;
#endif
    playback_key_checkpoint(r);
}
#endif

static void service_radio_turn(struct standalone_radio *r)
{
#if defined(NX_BOARD_WPA2) && defined(NX_BOARD_AUDIO)
    /* Split the two catch-up turns across network service when the decoder
     * already has enough input and the PCM queue is below its reserve. */
    bool refill_first = wifi_audio_catchup(r) && audio_priority(r);
    if (refill_first) service_audio_turn(r);
#ifdef __arm__
    unsigned request = r->player_request;
    uint32_t start = request ? service_ticks() : 0;
#endif
#endif
#ifdef NX_BOARD_WPA2
#ifdef NX_BOARD_IR_DIAG
    enum nx_keys_ir_phase phase = nx_keys_ir_phase_set(NX_KEYS_IR_WLAN);
#endif
    service_wifi(r);
#ifdef NX_BOARD_IR_DIAG
    nx_keys_ir_phase_set(phase);
#endif
#endif
#if defined(NX_BOARD_WPA2) && defined(NX_BOARD_AUDIO)
#ifdef __arm__
    if (request && r->player_request == request) r->wifi_ticks += service_ticks() - start;
#endif
    playback_key_checkpoint(r);
#ifdef __arm__
    request = r->player_request;
    start = request ? service_ticks() : 0;
#endif
#endif
    service_network(r);
#if defined(NX_BOARD_WPA2) && defined(NX_BOARD_AUDIO)
#ifdef __arm__
    if (request && r->player_request == request) r->net_ticks += service_ticks() - start;
#endif
    playback_key_checkpoint(r);
    service_audio_turn(r);
    if (!refill_first && wifi_audio_catchup(r) && audio_priority(r))
        service_audio_turn(r);
#else
    service_audio(r);
#endif
}

void nx_standalone_main(void)
{
    nx_board_log("openNoxon standalone: SDRAM runtime\r\n");
    if (startup_cookie != UINT32_C(0x4f4e5802) || radio.board) {
        nx_board_log("openNoxon standalone: SDRAM startup data invalid\r\n");
        return;
    }
    radio.board = nx_board_init();
#ifdef NX_BOARD_SETTINGS
    radio.settings_ready = nx_board_settings_init();
    nx_board_log(radio.settings_ready ? "SETTINGS NOR ready\r\n" : "SETTINGS NOR unavailable\r\n");
#endif
#ifdef NX_BOARD_AUDIO
    if (radio.board->audio) nx_av_test_default();
#endif

    static const struct nx_ports ports = {
        .context = &radio, .display = display, .backlight = brightness,
        .network = configure, .play = play, .play_tone = play_tone, .stop = stop, .volume = volume,
        .tone = tone,
        .load_settings = settings_load, .save_settings = settings_save, .maintenance = maintenance,
#ifdef NX_BOARD_WLAN_FW_DIAG
        .scan_wlan = queue_wlan_scan,
#endif
#ifdef NX_BOARD_WPA2
        .wlan_ap = queue_access_point,
#endif
    };
    const struct nx_net_ops net = {
        .context = &radio, .millis = nx_board_millis, .random = nx_board_random,
        .network = network_status, .mp3 = mp3, .ended = stream_end,
#ifdef NX_BOARD_TLS
        .tls_seed = tls_seed,
        .tls_seed_cancel = tls_seed_cancel,
        .service = nx_board_service,
        .tls_ticks = tls_ticks,
#endif
#ifdef NX_BOARD_WPA2
        .transmit = send_network, .dhcp_log = network_trace, .stream_log = network_trace,
#else
        .transmit = nx_board_transmit,
        .dhcp_log = nx_board_log,
        .stream_log = nx_board_log,
#endif
    };
    radio.net_ready = radio.board->ethernet && nx_net_init(&net, radio.board->mac);
#ifdef NX_BOARD_WPA2
    nx_mp3_buffer_reset(&compressed, 0);
#endif
#ifdef NX_BOARD_MQTT
    if (radio.net_ready) {
        nx_mqtt_init(radio.board->mac);
        nx_web_set_mqtt_available(nx_mqtt_device_id());
    }
#endif
    nx_standalone_audio_init(&radio.audio, radio.board->audio);
    if (!nx_device_init(&radio.device, &ports)) return;
    nx_input_time(nx_board_millis(NULL));
    if (radio.net_ready && nx_clock_config()->ntp)
        nx_net_ntp_set_server(nx_clock_config()->server);
#ifdef NX_BOARD_WPA2
    nx_enable_wlan_assistant(1);
    nx_enable_wlan_ap_selection(1);
    radio.wifi_unicast_dhcp = true;
    nx_wpa2_set_service(nx_board_service);
#elif defined(NX_BOARD_WLAN_FW_DIAG)
    nx_enable_wlan_scan_only();
#else
    nx_enable_wlan_assistant(0);
#endif
#ifdef NX_BOARD_WEB
    nx_web_set_device_storage(radio.settings_ready,
#ifdef NX_BOARD_WPA2
                              1
#else
                              0
#endif
    );
    if (radio.net_ready) {
        size_t page_size = (uintptr_t)nx_web_page_end - (uintptr_t)nx_web_page_start;
        int listening = nx_web_http_start(nx_web_page_start, page_size, web_changed, &radio);
        if (listening) nx_web_http_set_debug(web_debug);
        nx_board_log(listening ? "LAN Web: port 80 ready\r\n" : "LAN Web: start failed\r\n");
    }
#endif
#if defined(NX_BOARD_KEYS) && defined(NX_BOARD_AUDIO)
    /* Finish the MMU transition before starting a saved PWM level. */
    if (radio.board->audio && !radio.cache_selected) {
        radio.cache_selected = nx_board_cache_profile(1);
        nx_board_log(radio.cache_selected ? "CACHE enabled for keys\r\n" :
                                            "CACHE keys flat fallback\r\n");
    }
#endif
#ifdef NX_BOARD_LCD_SELECT
#ifdef NX_BOARD_LCD_FINE
    radio.fine_brightness = radio.board->lcd && nx_board_lcd_fine_enable();
    if (radio.fine_brightness) nx_use_fine_brightness();
    else nx_use_discrete_brightness();
    nx_board_lcd_fine_report();
#else
    nx_use_discrete_brightness();
#endif
#endif
#ifdef NX_BOARD_LCD_GRAPHICS
    radio.boot_logo = radio.board->lcd && nx_board_clock_init();
#endif
    nx_device_step(&radio.device);
#ifdef NX_BOARD_LCD_GRAPHICS
    if (radio.boot_logo) {
        nx_lcd_draw_logo(radio.framebuffer);
        radio.boot_logo = nx_lcd_present(radio.board->lcd, false, radio.framebuffer);
        if (radio.boot_logo) {
            radio.boot_logo_until = nx_board_millis(NULL) + BOOT_LOGO_DURATION_MS;
        } else {
            radio.device.redraw = 1;
            radio.ui_pending = true;
        }
    }
#endif
    nx_board_log("openNoxon standalone: GUI ready\r\n");
    for (;;) {
#if defined(NX_BOARD_KEYS) || defined(NX_BOARD_AUDIO) || defined(NX_BOARD_LCD_SELECT)
        nx_board_flush_log();
#endif
#ifdef NX_BOARD_AUDIO
        nx_board_audio_poll();
#endif
        read_key();
#ifdef NX_BOARD_AUDIO
        nx_av_test_poll();
#endif
        service_radio_turn(&radio);
#ifdef NX_BOARD_MQTT
        if (radio.net_ready) service_mqtt(&radio);
#endif
#ifdef NX_BOARD_LCD_FINE
        check_brightness(&radio);
#endif
#ifdef NX_BOARD_WLAN_FW_DIAG
        service_wlan_scan(&radio);
#endif
#ifdef NX_BOARD_LCD_GRAPHICS
        if (radio.boot_logo && (int32_t)(nx_board_millis(NULL) - radio.boot_logo_until) >= 0) {
            radio.boot_logo = false;
            radio.device.redraw = 1;
            radio.ui_pending = true;
        }
#endif
        /* Rendering every line on idle iterations would delay IR edges. */
        uint32_t utc;
        if (radio.net_ready && nx_net_ntp_take(&utc) && nx_clock_sync(utc)) {
            nx_board_log("NTP sync ");
            nx_board_log(nx_clock_time());
            nx_board_log("\r\n");
            radio.ui_pending = true;
            if (nx_page() == NX_NOW_PLAYING || nx_page() == NX_CLOCK_MENU || nx_page() == NX_CLOCK_INFO) {
                radio.device.redraw = 1;
            }
        }
        /* LCD writes can time out even when no further UI update is pending. */
        if (radio.lcd_retry_pending && (int32_t)(nx_board_millis(NULL) - radio.lcd_retry_at) >= 0) {
            radio.device.redraw = 1;
            radio.ui_pending = true;
        }
        service_ui(&radio);
#ifdef NX_BOARD_SETTINGS
        service_settings(&radio);
#endif
    }
}
