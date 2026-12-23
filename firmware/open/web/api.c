#include "api.h"
#include "service.h"
#include "../ui/noxon_ui.h"
#include "../ui/version.h"

struct writer {
    char *start, *at, *end;
    int overflow;
};

static void byte(struct writer *out, char c)
{
    if (out->at < out->end) *out->at++ = c;
    else out->overflow = 1;
}

static void text(struct writer *out, const char *s)
{
    char *at = out->at;
    const char *end = out->end;
    while (*s && at < end) *at++ = *s++;
    out->at = at;
    if (*s) out->overflow = 1;
}

static void quote(struct writer *out, const char *s)
{
    static const char hex[] = "0123456789abcdef";
    byte(out, '"');
    for (; *s; ++s) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') byte(out, '\\');
        if (c < 32) {
            text(out, "\\u00");
            byte(out, hex[c >> 4]);
            byte(out, hex[c & 15u]);
        } else {
            byte(out, (char)c);
        }
    }
    byte(out, '"');
}

static void field(struct writer *out, const char *key, const char *value)
{
    quote(out, key);
    byte(out, ':');
    quote(out, value);
}

static void integer(struct writer *out, int value)
{
    if (value < 0) {
        byte(out, '-');
        value = -value;
    }
    if (value >= 10) integer(out, value / 10);
    byte(out, (char)('0' + value % 10));
}

#ifndef NX_WEB_FIRMWARE
#define NX_WEB_FIRMWARE NX_FIRMWARE_VERSION
#endif

static int storage_available, browser_seed;
static enum nx_web_wlan_state wlan_state;
static enum nx_web_mqtt_state mqtt_state;
static char mqtt_topic[sizeof "opennoxon/" + 32];
static unsigned char incoming_seed[NX_WLAN_SEED_BYTES], used_seed[NX_WLAN_SEED_BYTES];
static int seed_pending;

void nx_web_set_device_storage(int available, int seeds_wlan)
{
    storage_available = available != 0;
    browser_seed = seeds_wlan != 0;
}

void nx_web_set_wlan_state(enum nx_web_wlan_state state)
{
    wlan_state = state;
}

void nx_web_set_mqtt_available(const char *device_id)
{
    unsigned length = 0;
    for (; device_id && length < 32 && device_id[length]; ++length) {
        char c = device_id[length];
        if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&
            !(c >= '0' && c <= '9') && c != '-' && c != '_') break;
    }
    mqtt_topic[0] = 0;
    mqtt_state = NX_WEB_MQTT_OFF;
    if (!length || device_id[length]) return;
    static const char base[] = "opennoxon/";
    for (unsigned i = 0; i < sizeof base - 1; ++i) mqtt_topic[i] = base[i];
    for (unsigned i = 0; i <= length; ++i) mqtt_topic[sizeof base - 1 + i] = device_id[i];
}

void nx_web_set_mqtt_state(enum nx_web_mqtt_state state)
{
    mqtt_state = state;
}

int nx_web_take_wlan_seed(unsigned char *output, size_t size)
{
    if (!output || size != sizeof incoming_seed || !seed_pending) return 0;
    for (size_t i = 0; i < size; ++i) {
        output[i] = used_seed[i] = incoming_seed[i];
        ((volatile unsigned char *)incoming_seed)[i] = 0;
    }
    seed_pending = 0;
    return 1;
}

static void station_revision(char value[9])
{
    service_hardware();
    unsigned revision = nx_station_revision();
    service_hardware();
    for (unsigned i = 0; i < 8; ++i) {
        value[7 - i] = "0123456789abcdef"[revision & 15u];
        revision >>= 4;
    }
    value[8] = 0;
}

static void mqtt_fields(struct writer *out)
{
    if (!mqtt_topic[0]) return;
    static const char *const states[] = {
        "off", "waiting", "connecting", "connected", "unreachable", "auth_failed"
    };
    const struct nx_mqtt_config *config = nx_mqtt_config();
    int status = config->enabled ? mqtt_state : NX_WEB_MQTT_OFF;
    if (status < NX_WEB_MQTT_OFF || status > NX_WEB_MQTT_AUTH_FAILED) status = NX_WEB_MQTT_OFF;
    if (config->enabled && status == NX_WEB_MQTT_OFF) status = NX_WEB_MQTT_WAITING;
    text(out, config->enabled ? ",\"mqtt\":{\"enabled\":true," : ",\"mqtt\":{\"enabled\":false,");
    field(out, "host", config->host);
    text(out, ",\"port\":");
    integer(out, (int)config->port);
    byte(out, ',');
    field(out, "username", config->username);
    text(out, config->password[0] ? ",\"has_password\":true," : ",\"has_password\":false,");
    field(out, "status", states[status]);
    byte(out, ',');
    field(out, "topic", config->base_topic[0] ? config->base_topic : mqtt_topic);
    byte(out, ',');
    field(out, "base_topic", config->base_topic);
    text(out, config->discovery ? ",\"discovery\":true" : ",\"discovery\":false");
    byte(out, '}');
}

static void device_fields(struct writer *out)
{
    static const char *const states[] = {
        "Gestoppt", "Lädt", "Wiedergabe", "Streamfehler", "Audiofehler"
    };
    static const char *const languages[NX_LANGUAGE_COUNT] = {"de", "en", "es", "fr"};
    byte(out, ',');
    field(out, "language", languages[nx_language()]);
    const struct nx_clock_config *clock = nx_clock_config();
    text(out, ",\"clock\":{");
    field(out, "time", nx_clock_time());
    text(out, clock->ntp ? ",\"ntp\":true," : ",\"ntp\":false,");
    field(out, "server", clock->server);
    text(out, ",\"offset\":");
    integer(out, clock->offset);
    text(out, clock->dst ? ",\"dst\":true" : ",\"dst\":false");
    text(out, nx_clock_synced() ? ",\"synced\":true}" : ",\"synced\":false}");
    text(out, ",\"saver_seconds\":");
    integer(out, (int)nx_saver_seconds());
    text(out, ",\"saver_brightness\":");
    integer(out, (int)nx_saver_brightness());
    text(out, ",\"alarms\":[");
    for (unsigned i = 1; i <= NX_ALARM_COUNT; ++i) {
        const struct nx_alarm *alarm = nx_alarm_at(i);
        unsigned hour = alarm->minute / 60, minute = alarm->minute % 60;
        char time[] = {(char)('0' + hour / 10), (char)('0' + hour % 10), ':',
                       (char)('0' + minute / 10), (char)('0' + minute % 10), 0};
        if (i > 1) byte(out, ',');
        text(out, "{\"slot\":");
        integer(out, (int)i);
        text(out, alarm->enabled ? ",\"enabled\":true,\"time\":\"" : ",\"enabled\":false,\"time\":\"");
        text(out, time);
        text(out, "\",\"station\":");
        integer(out, alarm->station);
        text(out, ",\"volume\":");
        integer(out, (int)alarm->volume);
        text(out, ",\"brightness\":");
        integer(out, (int)alarm->brightness);
        text(out, ",\"duration\":");
        integer(out, (int)alarm->duration);
        byte(out, '}');
    }
    byte(out, ']');
    service_hardware();
    mqtt_fields(out);
    char revision[9];
    station_revision(revision);
    byte(out, ',');
    field(out, "station_revision", revision);
    text(out, ",\"station_limit\":");
    integer(out, NX_STATION_LIMIT);
    text(out, ",\"station_urls\":[");
    for (int i = 0; i < nx_station_count(); ++i) {
        if (i) byte(out, ',');
        quote(out, nx_station_saved_url(i));
        if ((i & 1) != 0) service_hardware();
    }
    text(out, "],\"lan_profile\":{\"dhcp\":");
    text(out, nx_lan_dhcp() ? "true," : "false,");
    field(out, "ip", nx_lan_text(NX_IP));
    byte(out, ',');
    field(out, "mask", nx_lan_text(NX_NETMASK));
    byte(out, ',');
    field(out, "gateway", nx_lan_text(NX_GATEWAY));
    byte(out, ',');
    field(out, "dns", nx_lan_text(NX_DNS));
    byte(out, '}');
    text(out, ",\"capabilities\":{\"network\":true,\"playback\":true,\"alarm_tone\":true,\"wlan_profile\":true,\"wlan\":");
    text(out, nx_wlan_ready() ? "true" : "false");
    text(out, ",\"wlan_scan\":");
    text(out, nx_wlan_scan_available() ? "true" : "false");
    text(out, ",\"brightness_discrete\":");
    text(out, nx_brightness_is_discrete() ? "true" : "false");
    text(out, storage_available ? ",\"durable_settings\":true" : ",\"durable_settings\":false");
    text(out, browser_seed ? ",\"wlan_seed\":true}" : ",\"wlan_seed\":false}");
    static const char *const connection[] = {
        "idle", "connecting", "dhcp", "connected", "failed", "storage_failed"
    };
    byte(out, ',');
    field(out, "wlan_connection", connection[wlan_state >= NX_WEB_WLAN_IDLE &&
          wlan_state <= NX_WEB_WLAN_STORAGE_FAILED ? wlan_state : NX_WEB_WLAN_IDLE]);
    text(out, ",\"player\":{");
    int player = nx_player_status();
    field(out, "status", states[player >= NX_STOPPED && player <= NX_OUTPUT_ERROR ? player : NX_STOPPED]);
    text(out, ",\"station\":");
    integer(out, nx_active_station());
    text(out, nx_alarm_tone_active() ? ",\"alarm_tone\":true" : ",\"alarm_tone\":false");
    text(out, ",\"volume\":");
    integer(out, nx_volume());
    text(out, ",\"bass\":");
    integer(out, nx_bass());
    text(out, ",\"treble\":");
    integer(out, nx_treble());
    text(out, nx_muted() ? ",\"muted\":true}" : ",\"muted\":false}");
    text(out, ",\"brightness\":");
    integer(out, nx_brightness());
    text(out, ",\"buffer_level\":");
    integer(out, (int)nx_stream_buffer_level());
    text(out, ",\"presets\":[");
    for (int i = 1; i <= NX_PRESET_COUNT; ++i) {
        if (i > 1) byte(out, ',');
        integer(out, nx_preset_station(i));
    }
    text(out, "],\"screen\":[");
    const char *rows[NX_ROWS];
    service_hardware();
    nx_lines(rows);
    for (int i = 0; i < NX_ROWS; ++i) {
        if (i) byte(out, ',');
        quote(out, rows[i]);
    }
    int current_page = nx_page();
    text(out, current_page == NX_CLOCK_INFO ? "],\"clock_view\":true" : "],\"clock_view\":false");
    text(out, current_page == NX_STANDBY ? ",\"standby\":true" : ",\"standby\":false");
    text(out, ",\"favorites\":[");
    int listed = 0;
    for (int i = 0; i < nx_station_count(); ++i) {
        if (!nx_favorite(i)) continue;
        if (listed++) byte(out, ',');
        integer(out, i);
    }
    text(out, "],\"scan\":{\"status\":");
    const char *const scan[] = {"idle", "running", "complete", "failed"};
    quote(out, scan[nx_wlan_scan_status()]);
    text(out, ",\"networks\":[");
    for (int i = 0; i < nx_wlan_scan_count(); ++i) {
        const struct nx_wlan_network *network = nx_wlan_scan_entry(i);
        if (i) byte(out, ',');
        byte(out, '{');
        field(out, "ssid", network->ssid);
        text(out, network->secured ? ",\"secured\":true}" : ",\"secured\":false}");
        if ((i & 3) == 3) service_hardware();
    }
    text(out, "]},");
    field(out, "firmware", NX_WEB_FIRMWARE);
    text(out, ",\"about\":{");
    field(out, "author", NX_FIRMWARE_AUTHOR);
    byte(out, ',');
    field(out, "build", NX_FIRMWARE_BUILD);
    byte(out, '}');
}

static size_t state(char *output, size_t capacity, int device)
{
    if (!output || !capacity) return 0;
    struct writer out = {output, output, output + capacity - 1, 0};
    static const char *const status[] = {"Getrennt", "Verbindet", "Verbunden", "Netzwerkfehler"};
    text(&out, "{\"network\":{");
    field(&out, "mode", nx_network_mode() == NX_WLAN ? "wlan" : "lan");
    text(&out, nx_dhcp() ? ",\"dhcp\":true," : ",\"dhcp\":false,");
    field(&out, "ssid", nx_config_text(NX_SSID));
    if (device) text(&out, nx_wifi_key()[0] ? ",\"has_key\":true" : ",\"has_key\":false");
    byte(&out, ',');
    field(&out, "ip", nx_config_text(NX_IP));
    byte(&out, ',');
    field(&out, "mask", nx_config_text(NX_NETMASK));
    byte(&out, ',');
    field(&out, "gateway", nx_config_text(NX_GATEWAY));
    byte(&out, ',');
    field(&out, "dns", nx_config_text(NX_DNS));
    text(&out, "},");
    field(&out, "connected_ip", nx_current_ip());
    byte(&out, ',');
    int current = nx_network_status();
    if (current < NX_NET_DOWN || current > NX_NET_ERROR) current = NX_NET_DOWN;
    field(&out, "network_status", status[current]);
    if (device) device_fields(&out);
    else text(&out, ",\"capabilities\":{\"network\":true,\"playback\":false}");
    service_hardware();
    text(&out, ",\"stations\":[");
    for (int i = 0; i < nx_station_count(); ++i) {
        if (i) byte(&out, ',');
        quote(&out, nx_station_name(i));
    }
    text(&out, "]}");
    *out.at = 0;
    return out.overflow ? 0 : (size_t)(out.at - out.start);
}

size_t nx_web_state(char *output, size_t capacity) { return state(output, capacity, 0); }
size_t nx_web_device_state(char *output, size_t capacity) { return state(output, capacity, 1); }

struct reader {
    const char *at, *end;
};

static void space(struct reader *in)
{
    while (in->at < in->end) {
        char c = *in->at;
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') break;
        ++in->at;
    }
}

static int take(struct reader *in, char c)
{
    space(in);
    if (in->at == in->end || *in->at != c) return 0;
    ++in->at;
    return 1;
}

static int digit(unsigned char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int escape(struct reader *in)
{
    if (in->at == in->end) return -1;
    unsigned char c = (unsigned char)*in->at++;
    if (c == '"' || c == '\\' || c == '/') return c;
    if (c != 'u' || in->end - in->at < 4) return -1;
    unsigned value = 0;
    for (unsigned i = 0; i < 4; ++i) {
        int n = digit((unsigned char)*in->at++);
        if (n < 0) return -1;
        value = (value << 4) | (unsigned)n;
    }
    return value <= 126 ? (int)value : -1;
}

static int string(struct reader *in, char *out, size_t capacity)
{
    if (!take(in, '"')) return 0;
    size_t size = 0;
    while (in->at < in->end) {
        int c = (unsigned char)*in->at++;
        if (c == '"') {
            out[size] = 0;
            return 1;
        }
        if (c == '\\') c = escape(in);
        /* The radio's network editor accepts printable ASCII. */
        if (c < 32 || c > 126 || size + 1 >= capacity) return 0;
        out[size++] = (char)c;
    }
    return 0;
}

static int prefix(struct reader *in, const char *s)
{
    const char *p = in->at;
    while (*s) {
        if (p == in->end || *p++ != *s++) return 0;
    }
    in->at = p;
    return 1;
}

static int same(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

enum property { MODE, DHCP, SSID, IP, MASK, GATEWAY, DNS, PSK, STAGE, SEED, COUNT };
static const char *const keys[COUNT] = {"mode", "dhcp", "ssid", "ip", "mask", "gateway", "dns", "psk", "stage", "seed"};
static const size_t widths[COUNT] = {5, 0, 33, 16, 16, 16, 16, 65, 0, 65};

static unsigned key_index(const char *name)
{
    for (unsigned i = 0; i < COUNT; ++i)
        if (same(name, keys[i])) return i;
    return COUNT;
}

static int parse(struct reader *in, char values[COUNT][65], unsigned *seen, int *dhcp, int *stage)
{
    if (!take(in, '{')) return 0;
    do {
        char key[12];
        if (!string(in, key, sizeof key) || !take(in, ':')) return 0;
        unsigned index = key_index(key);
        if (index >= COUNT || (*seen & (1u << index))) return 0;
        *seen |= 1u << index;
        if (index == DHCP || index == STAGE) {
            int *setting = index == DHCP ? dhcp : stage;
            space(in);
            if (prefix(in, "true")) *setting = 1;
            else if (prefix(in, "false")) *setting = 0;
            else return 0;
        } else if (!string(in, values[index], widths[index])) {
            return 0;
        }
    } while (take(in, ','));
    if (!take(in, '}')) return 0;
    space(in);
    return in->at == in->end && (*seen & 3u) == 3u;
}

static const char *value(const char *provided, unsigned seen, enum property prop, int inherited)
{
    return (seen & (1u << prop)) ? provided : nx_config_text(inherited);
}

static int parse_seed(const char *hex, unsigned char seed[NX_WLAN_SEED_BYTES])
{
    unsigned flags = 0;
    for (unsigned i = 0; i < NX_WLAN_SEED_BYTES; ++i) {
        int hi = digit((unsigned char)*hex++);
        if (hi < 0) return 0;
        int lo = digit((unsigned char)*hex++);
        if (lo < 0) return 0;
        seed[i] = (unsigned char)((hi << 4) | lo);
        flags |= seed[i];
    }
    return flags && !*hex;
}

static void scrub(void *data, size_t size)
{
    volatile unsigned char *bytes = data;
    while (size--) *bytes++ = 0;
}

static int fresh_seed(const unsigned char seed[NX_WLAN_SEED_BYTES])
{
    unsigned different = 0;
    for (size_t i = 0; i < sizeof used_seed; ++i) different |= seed[i] ^ used_seed[i];
    return different != 0;
}

static enum nx_web_result configure(const char *body, size_t size, int apply, int device)
{
    if (!body || !size || size > NX_WEB_REQUEST_LIMIT) return NX_WEB_BAD_REQUEST;
    struct reader in = {body, body + size};
    char values[COUNT][65];
    unsigned seen = 0;
    int dhcp = 0, stage = 0;
    enum nx_web_result result = NX_WEB_BAD_REQUEST;
    unsigned device_only = (1u << STAGE) | (1u << SEED);
    if (parse(&in, values, &seen, &dhcp, &stage) && (device || !(seen & device_only))) {
        int mode = same(values[MODE], "lan") ? NX_LAN : same(values[MODE], "wlan") ? NX_WLAN : -1;
        const char *secret = (seen & (1u << PSK)) ? values[PSK] : 0;
        unsigned char seed[NX_WLAN_SEED_BYTES];
        int has_seed = (seen & (1u << SEED)) != 0;
        int valid_seed = !has_seed || (device && browser_seed && mode == NX_WLAN &&
            parse_seed(values[SEED], seed) && (stage || fresh_seed(seed)));
        int key_available = secret ? *secret != 0 :
            same(value(values[SSID], seen, SSID, NX_SSID), nx_config_text(NX_SSID)) && nx_wifi_key()[0];
        int (*network)(int, int, const char *, const char *, const char *, const char *,
                       const char *, const char *) = apply ? nx_apply_network : nx_check_network;
        int ok = 0;
        if (valid_seed && stage) {
            unsigned required = (1u << MODE) | (1u << DHCP) | (1u << STAGE) | (1u << SSID);
            ok = mode == NX_WLAN && dhcp && (seen & ~((1u << PSK) | (1u << SEED))) == required &&
                 nx_wlan_profile(values[SSID], secret, apply);
        } else if (valid_seed && (!device || !browser_seed || mode != NX_WLAN ||
                   (key_available && (has_seed || nx_wlan_get_seed(0))))) {
            ok = mode >= 0 && (!device || mode != NX_WLAN || nx_wlan_ready()) && network(mode, dhcp,
            value(values[SSID], seen, SSID, NX_SSID), secret,
            value(values[IP], seen, IP, NX_IP), value(values[GATEWAY], seen, GATEWAY, NX_GATEWAY),
            value(values[MASK], seen, MASK, NX_NETMASK), value(values[DNS], seen, DNS, NX_DNS));
        }
        if (ok && apply && device) {
            scrub(incoming_seed, sizeof incoming_seed);
            seed_pending = has_seed && !stage;
            if (seed_pending)
                for (size_t i = 0; i < sizeof incoming_seed; ++i) incoming_seed[i] = seed[i];
        }
        scrub(seed, sizeof seed);
        result = ok ? NX_WEB_OK : NX_WEB_BAD_SETTINGS;
    }
    /* Clear the write-only input copy before returning to the HTTP server. */
    scrub(values[PSK], sizeof values[PSK]);
    scrub(values[SEED], sizeof values[SEED]);
    return result;
}

enum nx_web_result nx_web_configure(const char *body, size_t size)
{
    return configure(body, size, 1, 0);
}

enum nx_web_result nx_web_device_network(const char *body, size_t size, int apply)
{
    enum nx_web_result result = configure(body, size, apply != 0, 1);
    if (result == NX_WEB_OK) nx_user_activity();
    return result;
}

enum control_field {
    ACTION = 1 << 0, STATION = 1 << 1, SLOT = 1 << 2, VALUE = 1 << 3,
    NAME = 1 << 4, URL = 1 << 5, STATIONS = 1 << 6, REVISION = 1 << 7,
    CLOCK_TIME = 1 << 8, CLOCK_HOST = 1 << 9, CLOCK_OFFSET = 1 << 10,
    CLOCK_NTP = 1 << 11, CLOCK_DST = 1 << 12,
    MQTT_ENABLED = 1 << 13, MQTT_HOST = 1 << 14, MQTT_PORT = 1 << 15,
    MQTT_USERNAME = 1 << 16, MQTT_PASSWORD = 1 << 17,
    MQTT_BASE_TOPIC = 1 << 18, MQTT_DISCOVERY = 1 << 19, SAVER_SECONDS = 1 << 20,
    BASS = 1 << 21, TREBLE = 1 << 22,
    ALARM_ENABLED = 1 << 25, ALARM_VOLUME = 1 << 26, BRIGHTNESS = 1 << 27,
    ALARM_DURATION = 1 << 28
};

struct control {
    char action[16], name[33], url[192], revision[9];
    int station, slot, value, bass, treble;
    unsigned saver_seconds, alarm_duration;
    int alarm_enabled, alarm_volume, brightness;
    struct nx_clock_config clock;
    struct nx_mqtt_config mqtt;
    char time[6];
    struct nx_station_entry entries[NX_STATION_LIMIT];
    unsigned count;
};

static int read_stations(struct reader *in, struct control *request)
{
    if (!take(in, '[')) return 0;
    request->count = 0;
    if (take(in, ']')) return 1;
    do {
        if (request->count >= NX_STATION_LIMIT || !take(in, '[')) return 0;
        struct nx_station_entry *entry = &request->entries[request->count++];
        if (!string(in, entry->name, sizeof entry->name) || !take(in, ',') ||
            !string(in, entry->url, sizeof entry->url) || !take(in, ']')) return 0;
        service_hardware();
    } while (take(in, ','));
    return take(in, ']');
}

static int decimal(struct reader *in, int *output)
{
    int negative = take(in, '-');
    if (in->at == in->end || *in->at < '0' || *in->at > '9') return 0;
    int n = *in->at++ - '0';
    if (n != 0) {
        while (in->at != in->end && *in->at >= '0' && *in->at <= '9') {
            if (n >= 100) return 0;
            n = n * 10 + (*in->at++ - '0');
        }
    }
    *output = negative ? -n : n;
    return 1;
}

static int unsigned16(struct reader *in, unsigned *value)
{
    space(in);
    if (in->at == in->end || *in->at < '0' || *in->at > '9') return 0;
    unsigned result = (unsigned)(*in->at++ - '0');
    if (result != 0) {
        while (in->at < in->end && *in->at >= '0' && *in->at <= '9') {
            result = 10 * result + (unsigned)(*in->at++ - '0');
            if (result > 65535) return 0;
        }
    }
    *value = result;
    return 1;
}

static int boolean(struct reader *in, int *value)
{
    space(in);
    *value = prefix(in, "true");
    return *value || prefix(in, "false");
}

static unsigned read_control(struct reader *in, struct control *request)
{
    if (!take(in, '{')) return 0;
    unsigned seen = 0;
    do {
        char field_name[16];
        if (!string(in, field_name, sizeof field_name) || !take(in, ':')) return 0;
        unsigned field_mask;
        int valid;
        if (same(field_name, "action")) {
            field_mask = ACTION;
            valid = string(in, request->action, sizeof request->action);
        } else if (same(field_name, "revision")) {
            field_mask = REVISION;
            valid = string(in, request->revision, sizeof request->revision);
        } else if (same(field_name, "stations")) {
            field_mask = STATIONS;
            valid = read_stations(in, request);
        } else if (same(field_name, "station")) {
            field_mask = STATION;
            valid = decimal(in, &request->station);
        } else if (same(field_name, "slot")) {
            field_mask = SLOT;
            valid = decimal(in, &request->slot);
        } else if (same(field_name, "value")) {
            field_mask = VALUE;
            valid = decimal(in, &request->value);
        } else if (same(field_name, "bass")) {
            field_mask = BASS;
            valid = decimal(in, &request->bass);
        } else if (same(field_name, "treble")) {
            field_mask = TREBLE;
            valid = decimal(in, &request->treble);
        } else if (same(field_name, "seconds")) {
            field_mask = SAVER_SECONDS;
            valid = unsigned16(in, &request->saver_seconds);
        } else if (same(field_name, "alarm_enabled")) {
            field_mask = ALARM_ENABLED;
            valid = boolean(in, &request->alarm_enabled);
        } else if (same(field_name, "duration")) {
            field_mask = ALARM_DURATION;
            valid = unsigned16(in, &request->alarm_duration);
        } else if (same(field_name, "volume")) {
            field_mask = ALARM_VOLUME;
            valid = decimal(in, &request->alarm_volume);
        } else if (same(field_name, "brightness")) {
            field_mask = BRIGHTNESS;
            valid = decimal(in, &request->brightness);
        } else if (same(field_name, "time")) {
            field_mask = CLOCK_TIME;
            valid = string(in, request->time, sizeof request->time);
        } else if (same(field_name, "server")) {
            field_mask = CLOCK_HOST;
            valid = string(in, request->clock.server, sizeof request->clock.server);
        } else if (same(field_name, "offset")) {
            field_mask = CLOCK_OFFSET;
            valid = decimal(in, &request->clock.offset);
        } else if (same(field_name, "ntp") || same(field_name, "dst")) {
            field_mask = same(field_name, "ntp") ? CLOCK_NTP : CLOCK_DST;
            valid = boolean(in, field_mask == CLOCK_NTP ? &request->clock.ntp : &request->clock.dst);
        } else if (same(field_name, "enabled")) {
            field_mask = MQTT_ENABLED;
            valid = boolean(in, &request->mqtt.enabled);
        } else if (same(field_name, "host")) {
            field_mask = MQTT_HOST;
            valid = string(in, request->mqtt.host, sizeof request->mqtt.host);
        } else if (same(field_name, "port")) {
            field_mask = MQTT_PORT;
            valid = unsigned16(in, &request->mqtt.port);
        } else if (same(field_name, "username")) {
            field_mask = MQTT_USERNAME;
            valid = string(in, request->mqtt.username, sizeof request->mqtt.username);
        } else if (same(field_name, "password")) {
            field_mask = MQTT_PASSWORD;
            valid = string(in, request->mqtt.password, sizeof request->mqtt.password);
        } else if (same(field_name, "base_topic")) {
            field_mask = MQTT_BASE_TOPIC;
            valid = string(in, request->mqtt.base_topic, sizeof request->mqtt.base_topic);
        } else if (same(field_name, "discovery")) {
            field_mask = MQTT_DISCOVERY;
            valid = boolean(in, &request->mqtt.discovery);
        } else if (same(field_name, "name")) {
            field_mask = NAME;
            valid = string(in, request->name, sizeof request->name);
        } else if (same(field_name, "url")) {
            field_mask = URL;
            valid = string(in, request->url, sizeof request->url);
        } else return 0;
        if (!valid || (seen & field_mask)) return 0;
        seen |= field_mask;
    } while (take(in, ','));
    if (!take(in, '}')) return 0;
    space(in);
    return in->at == in->end ? seen : 0;
}

static int configure_mqtt(struct nx_mqtt_config *config, unsigned fields)
{
    if (!mqtt_topic[0]) return 0;
    const struct nx_mqtt_config *previous = nx_mqtt_config();
    unsigned port = config->port ? config->port : NX_MQTT_DEFAULT_PORT;
    if (!(fields & MQTT_BASE_TOPIC))
        for (size_t i = 0; i < sizeof config->base_topic; ++i) config->base_topic[i] = previous->base_topic[i];
    if (!(fields & MQTT_DISCOVERY)) config->discovery = previous->discovery;
    if (!(fields & MQTT_PASSWORD) && previous->password[0]) {
        /* A saved password belongs to its broker, port and account. */
        if (port != previous->port || !same(config->host, previous->host) ||
            !same(config->username, previous->username)) return 0;
        for (size_t i = 0; i < sizeof config->password; ++i)
            config->password[i] = previous->password[i];
    }
    int reconnect = config->enabled != previous->enabled || port != previous->port ||
        !same(config->host, previous->host) || !same(config->username, previous->username) ||
        !same(config->password, previous->password) || !same(config->base_topic, previous->base_topic);
    int ok = nx_mqtt_configure(config);
    if (ok && reconnect)
        nx_web_set_mqtt_state(config->enabled ? NX_WEB_MQTT_WAITING : NX_WEB_MQTT_OFF);
    return ok;
}

static int remote_key(int key, int held)
{
    if (held) {
        if ((key < NX_PRESET_1 || key > NX_PRESET_5) &&
            (key < NX_DIGIT_1 || key > NX_DIGIT_9)) return 0;
        nx_key_long(key);
        nx_key_up(key);
    } else {
        if (key < NX_UP || key >= NX_KEY_COUNT) return 0;
        nx_key(key);
        nx_key_up(key);
    }
    return 1;
}

static int configure_alarm(const struct control *request, int has_duration)
{
    unsigned slot = (unsigned)request->slot;
    const struct nx_alarm *previous = nx_alarm_at(slot);
    if (!previous) return 0;
    const char *time = request->time;
    if (time[2] != ':' || time[5]) return 0;
    for (unsigned i = 0; i < 5; ++i)
        if (i != 2 && (time[i] < '0' || time[i] > '9')) return 0;
    unsigned hour = (unsigned)((time[0] - '0') * 10 + time[1] - '0');
    unsigned minute = (unsigned)((time[3] - '0') * 10 + time[4] - '0');
    if (hour >= 24 || minute >= 60) return 0;
    const struct nx_alarm alarm = {
        .station = request->station, .enabled = request->alarm_enabled,
        .minute = hour * 60 + minute, .volume = (unsigned)request->alarm_volume,
        .brightness = (unsigned)request->brightness,
        .duration = has_duration ? request->alarm_duration : previous->duration
    };
    return nx_alarm_configure(slot, &alarm);
}

static enum nx_web_result execute_control(struct control *request, size_t size, unsigned fields)
{
    if (!(fields & ACTION)) return NX_WEB_BAD_REQUEST;
    if (fields & REVISION) {
        char current[9];
        station_revision(current);
        if (!same(request->revision, current)) return NX_WEB_BAD_SETTINGS;
        fields &= ~REVISION;
    }
    if (same(request->action, "station_import") && fields == (ACTION | STATIONS))
        return nx_station_import(request->entries, request->count) ? NX_WEB_OK : NX_WEB_BAD_SETTINGS;
    if (size > NX_WEB_REQUEST_LIMIT) return NX_WEB_BAD_REQUEST;
    int ok;
    if (same(request->action, "play") && fields == (ACTION | STATION))
        ok = nx_play_station(request->station);
    else if (same(request->action, "stop") && fields == ACTION) {
        nx_stop_station();
        ok = 1;
    } else if (same(request->action, "volume") && fields == (ACTION | VALUE))
        ok = nx_set_volume(request->value);
    else if (same(request->action, "tone") && fields == (ACTION | BASS | TREBLE))
        ok = nx_set_tone(request->bass, request->treble);
    else if (same(request->action, "mute") && fields == (ACTION | VALUE))
        ok = nx_set_mute(request->value);
    else if (same(request->action, "brightness") && fields == (ACTION | VALUE))
        ok = nx_set_brightness(request->value);
    else if (same(request->action, "favorite") && fields == (ACTION | STATION | VALUE))
        ok = nx_favorite_set(request->station, request->value);
    else if (same(request->action, "key") && fields == (ACTION | VALUE))
        ok = remote_key(request->value, 0);
    else if (same(request->action, "key_hold") && fields == (ACTION | VALUE))
        ok = remote_key(request->value, 1);
    else if (same(request->action, "alarm") &&
             (fields & ~ALARM_DURATION) == (ACTION | SLOT | STATION | CLOCK_TIME | ALARM_ENABLED | ALARM_VOLUME | BRIGHTNESS))
        ok = configure_alarm(request, (fields & ALARM_DURATION) != 0);
    else if (same(request->action, "alarm_toggle") && fields == (ACTION | SLOT))
        ok = nx_alarm_toggle((unsigned)request->slot);
    else if (same(request->action, "preset_save") && fields == (ACTION | SLOT | STATION))
        ok = nx_preset_assign(request->slot, request->station);
    else if (same(request->action, "preset_play") && fields == (ACTION | SLOT))
        ok = nx_preset_play(request->slot);
    else if (same(request->action, "station_add") && fields == (ACTION | NAME | URL))
        ok = nx_station_add(request->name, request->url);
    else if (same(request->action, "station_edit") && fields == (ACTION | STATION | NAME | URL))
        ok = nx_station_edit(request->station, request->name, request->url);
    else if (same(request->action, "station_delete") && fields == (ACTION | STATION))
        ok = nx_station_delete(request->station);
    else if (same(request->action, "station_move") && fields == (ACTION | STATION | VALUE))
        ok = nx_station_move(request->station, request->value);
    else if (same(request->action, "language") && fields == (ACTION | VALUE))
        ok = nx_set_language(request->value);
    else if (same(request->action, "saver") && (fields & ~BRIGHTNESS) == (ACTION | SAVER_SECONDS)) {
        int set_brightness = (fields & BRIGHTNESS) != 0;
        ok = (!set_brightness || (request->brightness >= 0 && request->brightness <= 100)) &&
             nx_set_saver_seconds(request->saver_seconds) &&
             (!set_brightness || nx_set_saver_brightness((unsigned)request->brightness));
    }
    else if (same(request->action, "clock") &&
             fields == (ACTION | CLOCK_TIME | CLOCK_HOST | CLOCK_OFFSET | CLOCK_NTP | CLOCK_DST))
        ok = nx_clock_configure(&request->clock, request->time);
    else if (same(request->action, "mqtt") &&
             (fields & ~(MQTT_PORT | MQTT_PASSWORD | MQTT_BASE_TOPIC | MQTT_DISCOVERY)) ==
             (ACTION | MQTT_ENABLED | MQTT_HOST | MQTT_USERNAME))
        ok = configure_mqtt(&request->mqtt, fields);
    else if (same(request->action, "scan") && fields == ACTION)
        ok = nx_wlan_start_scan();
    else return NX_WEB_BAD_REQUEST;
    return ok ? NX_WEB_OK : NX_WEB_BAD_SETTINGS;
}

enum nx_web_result nx_web_control(const char *body, size_t size)
{
    if (!body || !size || size > NX_WEB_IMPORT_LIMIT) return NX_WEB_BAD_REQUEST;
    struct reader in = {body, body + size};
    struct control request;
    request.mqtt = (struct nx_mqtt_config){0};
    unsigned fields = read_control(&in, &request);
    enum nx_web_result result = execute_control(&request, size, fields);
    if (result == NX_WEB_OK) nx_user_activity();
    scrub(request.mqtt.password, sizeof request.mqtt.password);
    return result;
}
