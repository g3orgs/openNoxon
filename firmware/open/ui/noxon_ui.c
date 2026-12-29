#include "noxon_ui.h"
#include "labels.h"
#include "version.h"
#include <stdint.h>

enum { STORED_PRESETS_V1 = 5, LIST_ROWS = 5, EDIT_COLUMNS = 20 };
enum { TAP_MS = 1000 };
/* NX_SSID through NX_DNS occupy the six IDs after MODE_ROW. */
enum { MODE_ROW = 0, DHCP_ROW = NX_DNS + 1, APPLY_ROW, SCAN_ROW, AP_ROW, NETWORK_FIELDS };
enum { NX_SAVER_DEFAULT_BRIGHTNESS = 100 };
enum { PLAYBACK_SLOT, VOLUME_SLOT, TONE_SLOT, LIGHT_SLOT, NETWORK_SLOT, SAVE_SLOT, UPDATE_SLOT, SCAN_SLOT, SLOTS };
enum wlan_capability { WLAN_LEGACY, WLAN_UNAVAILABLE, WLAN_AVAILABLE, WLAN_SCAN_ONLY };
enum light_capability { LIGHT_GENERIC, LIGHT_STEADY, LIGHT_FINE };

#define STATION(name, url) {name, url},
static const struct nx_station_entry stations[] = {
#include "../../uart-smoke/t09_stations.inc"
};
#undef STATION
enum { STATION_COUNT = sizeof stations / sizeof stations[0], V2_CUSTOM_STATIONS = 8 };
_Static_assert(STATION_COUNT + V2_CUSTOM_STATIONS <= NX_STATION_LIMIT, "Legacy station list must fit");

struct network {
    int mode, dhcp;
    char ssid[33], psk[65], ip[16], netmask[16], gateway[16], dns[16];
};
struct config {
    struct network net;
    int brightness, volume, bass, treble;
    int preset[NX_PRESET_COUNT];
};
struct lan_config {
    int dhcp;
    char ipv4[4][16];
};
struct action {
    unsigned id;
    int kind, value;
};
struct radio {
    struct config config;
    struct network draft;
    struct network previous_wlan; /* NX_WLAN only until a switch succeeds or is cancelled. */
    struct lan_config lan;
    struct nx_clock_config clock, clock_draft;
    struct nx_alarm alarms[NX_ALARM_COUNT], alarm_draft;
    unsigned alarm_index, alarm_date, alarm_fired, alarm_editing, alarm_digits;
    unsigned alarm_changes, alarm_number;
    unsigned alarm_stream_request;
    uint32_t alarm_started_ms, alarm_duration_ms, alarm_changed_ms;
    int alarm_active, alarm_brightness;
    struct nx_mqtt_config mqtt;
    unsigned mqtt_revision;
    uint32_t clock_seconds, clock_ms, idle_since;
    unsigned saver_seconds, saver_brightness, saver_draft_seconds, saver_draft_brightness;
    int idle_started, saver_active, saver_adjust, saver_digits;
    int clock_valid, clock_started, clock_adjust, clock_digits;
    unsigned clock_hour, clock_minute;
    char hhmm[6];
    unsigned char wlan_seed[NX_WLAN_SEED_BYTES];
    struct nx_station_entry list[NX_STATION_LIMIT];
    int count, sunshine; /* Index of the factory stream with a WLAN simulcast, or -1. */
    unsigned favorites;
    uint32_t station_revision;
    int station_revision_valid;
    struct {
        struct nx_wlan_network networks[NX_WLAN_SCAN_MAX];
        unsigned request;
        int count;
        enum nx_label_id failure;
    } scan;
    struct {
        struct nx_wlan_access_point entries[NX_WLAN_AP_MAX];
        unsigned request;
        int count;
        enum nx_action operation;
        enum nx_label_id notice;
    } ap;
    struct action pending[SLOTS], action;
    unsigned next_id, network_request, stream_request, key_count;
    int page, row, station, active_station, playing, network;
    int clock_return_page, clock_return_row;
    int volume, brightness, scene_start, tone_adjust;
    int muted, arm_preset, editing, edit_parent, caret, last_key, held;
    unsigned preset_pressed, preset_pending;
    unsigned input_ms, typed_ms;
    int tap_key, tap_index, uppercase, replace_secret, show_new_key;
    int draft_requires_psk;
    enum light_capability light;
    enum wlan_capability wlan;
    int wlan_ap_available;
    enum nx_label_id message;
    int language;
    char ip[16], edit[65], lines[NX_ROWS][NX_COLUMNS + 1];
};
static struct radio radio;
static unsigned stream_buffer_level;
static const struct config defaults = {
    .net = {.mode = NX_LAN, .dhcp = 1},
    .brightness = 60,
    .volume = -35,
    .preset = {-1, -1, -1, -1, -1, -1, -1, -1, -1}
};
struct menu_item {
    int page;
    enum nx_label_id label;
};

static const struct menu_item main_items[] = {
    {NX_ALARMS, NXL_ALARMS},
    {NX_STATIONS, NXL_RADIO},
    {NX_NOW_PLAYING, NXL_PLAYBACK},
    {NX_SETTINGS, NXL_SETTINGS}
};

static const struct menu_item settings_items[] = {
    {NX_NETWORK_MENU, NXL_NETWORK},
    {NX_BRIGHTNESS_MENU, NXL_BRIGHTNESS},
    {NX_KEY_TEST, NXL_KEY_TEST},
    {NX_UPDATE_MENU, NXL_FIRMWARE},
    {NX_CLOCK_MENU, NXL_CLOCK},
    {NX_LANGUAGE_MENU, NXL_LANGUAGE},
    {NX_SAVER_MENU, NXL_SAVER},
    {NX_ABOUT, NXL_ABOUT},
    {NX_TONE_MENU, NXL_SOUND}
};
static const struct nx_clock_config default_clock = {"pool.ntp.org", 1, 60, 1};
static const struct nx_mqtt_config default_mqtt = {.port = NX_MQTT_DEFAULT_PORT};
static const struct nx_alarm default_alarm = {.station = -1, .minute = 7 * 60, .volume = 40, .brightness = 20};
enum { ALARM_ENABLE, ALARM_HOUR, ALARM_MINUTE, ALARM_STATION, ALARM_VOLUME,
       ALARM_BRIGHTNESS, ALARM_DURATION, ALARM_ITEMS };
enum {
    MAIN_ITEMS = sizeof main_items / sizeof main_items[0],
    SETTINGS_ITEMS = sizeof settings_items / sizeof settings_items[0],
    ALARM_STREAM_START_MS = 20000,
};
static const char *const languages[NX_LANGUAGE_COUNT] = {"Deutsch", "English", "Espanol", "Francais"};

#define NX_LABEL(id, de, en, es, fr) \
    _Static_assert(sizeof(de) <= NX_COLUMNS + 1 && sizeof(en) <= NX_COLUMNS + 1 && \
                   sizeof(es) <= NX_COLUMNS + 1 && sizeof(fr) <= NX_COLUMNS + 1, #id " too long");
#include "labels.inc"
#undef NX_LABEL

const char *nx_label(enum nx_label_id id)
{
    static const char *const labels[][NX_LANGUAGE_COUNT] = {
#define NX_LABEL(id, de, en, es, fr) [NXL_##id] = {de, en, es, fr},
#include "labels.inc"
#undef NX_LABEL
    };
    return labels[id][radio.language];
}

static void page(int next);
static void open_clock_view(void);
static void remember_lan(const struct network *c);
static int alarm_check(void);
static int alarm_expire(uint32_t now);
static int alarm_edit_idle(uint32_t now);
static void alarm_edit_save(void);
static void dismiss_alarm(void);
static void play_alarm_tone(void);

static void byte_copy(void *dest, const void *source, unsigned size)
{
    unsigned char *out = dest;
    const unsigned char *in = source;
    while (size--) *out++ = *in++;
}

static void byte_clear(void *dest, unsigned size)
{
    unsigned char *out = dest;
    while (size--) *out++ = 0;
}

static unsigned length(const char *text)
{
    unsigned i = 0;
    while (text[i]) ++i;
    return i;
}

static int same_text(const char *a, const char *b)
{
    while (*a == *b) {
        if (!*a) return 1;
        ++a;
        ++b;
    }
    return 0;
}

static int copy_text(char *dest, unsigned size, const char *source)
{
    if (!source) return 0;
    for (unsigned i = 0; i < size; ++i) {
        unsigned char c = (unsigned char)source[i];
        if (!c) {
            byte_clear(dest + i, size - i);
            return 1;
        }
        if (c < 32 || c > 126) return 0;
        dest[i] = (char)c;
    }
    return 0;
}

static int active_playback(void)
{
    return radio.playing == NX_OPENING || radio.playing == NX_PLAYING;
}

static unsigned queue(int slot, int kind, int value)
{
    if (++radio.next_id == 0) ++radio.next_id;
    struct action *a = &radio.pending[slot];
    a->id = radio.next_id;
    a->kind = kind;
    a->value = value;
    return a->id;
}

static void save(void)
{
    queue(SAVE_SLOT, NX_SAVE, 0);
}

int nx_language(void) { return radio.language; }

int nx_set_language(int language)
{
    if (language < 0 || language >= NX_LANGUAGE_COUNT) return 0;
    if (radio.language != language) {
        radio.language = language;
        if (radio.page == NX_LANGUAGE_MENU) radio.row = language;
        save();
    }
    return 1;
}

static void apply_volume(void)
{
    queue(VOLUME_SLOT, NX_SET_VOLUME, radio.muted ? -120 : radio.volume);
}

static void apply_tone(void)
{
    queue(TONE_SLOT, NX_SET_TONE, 0);
}

static void apply_brightness(void)
{
    queue(LIGHT_SLOT, NX_SET_BRIGHTNESS, nx_backlight_level());
}

static void request_network(void)
{
    radio.network = NX_NET_CONNECTING;
    byte_clear(radio.ip, sizeof radio.ip);
    radio.network_request = queue(NETWORK_SLOT, NX_APPLY_NETWORK, radio.config.net.mode);
}

static const char sunshine_url[] = "http://stream.sunshine-live.de/live/mp3-192";

static void factory_stations(void)
{
    byte_copy(radio.list, stations, sizeof stations);
    radio.count = STATION_COUNT;
    radio.favorites = 0;
    radio.station_revision_valid = 0;
    radio.sunshine = -1;
    for (int i = 0; i < STATION_COUNT; ++i)
        if (same_text(stations[i].url, sunshine_url)) radio.sunshine = i;
}

void nx_init(void)
{
    byte_clear(&radio, sizeof radio);
    stream_buffer_level = 0;
    radio.clock = default_clock;
    radio.mqtt = default_mqtt;
    radio.saver_brightness = NX_SAVER_DEFAULT_BRIGHTNESS;
    for (unsigned i = 0; i < NX_ALARM_COUNT; ++i) radio.alarms[i] = default_alarm;
    byte_copy(radio.hhmm, "--:--", 6);
    byte_copy(&radio.config, &defaults, sizeof defaults);
    radio.volume = defaults.volume;
    radio.brightness = defaults.brightness;
    remember_lan(&radio.config.net);
    factory_stations();
    radio.active_station = -1;
    apply_volume();
    apply_brightness();
    request_network();
}

static int wlan_allowed(void)
{
    return radio.wlan == WLAN_LEGACY || radio.wlan == WLAN_AVAILABLE;
}

int nx_wlan_scan_available(void)
{
    return radio.wlan == WLAN_AVAILABLE || radio.wlan == WLAN_SCAN_ONLY;
}

static int wlan_ap_available(void)
{
    return radio.wlan_ap_available && radio.wlan == WLAN_AVAILABLE &&
           radio.config.net.mode == NX_WLAN && radio.network == NX_NET_UP &&
           radio.config.net.ssid[0] && radio.config.net.psk[0];
}

void nx_enable_wlan_ap_selection(int available)
{
    radio.wlan_ap_available = available != 0;
    if (!available && radio.page == NX_WLAN_AP_MENU) page(NX_NETWORK_MENU);
}

static int take_previous_wlan(void)
{
    if (radio.previous_wlan.mode != NX_WLAN) return 0;
    byte_copy(&radio.config.net, &radio.previous_wlan, sizeof radio.previous_wlan);
    byte_clear(&radio.previous_wlan, sizeof radio.previous_wlan);
    return 1;
}

void nx_enable_wlan_assistant(int available)
{
    radio.wlan = available ? WLAN_AVAILABLE : WLAN_UNAVAILABLE;
    if (!wlan_allowed() && radio.config.net.mode == NX_WLAN) {
        take_previous_wlan();
        radio.config.net.mode = NX_LAN;
        radio.config.net.dhcp = 1;
        request_network();
    }
    if (!available && (radio.page == NX_WLAN_SCAN || radio.page == NX_WLAN_AP_MENU ||
                       (radio.draft.mode == NX_WLAN &&
                        (radio.page == NX_NETWORK_MENU || radio.page == NX_EDIT)))) {
        byte_clear(radio.edit, sizeof radio.edit);
        byte_copy(&radio.draft, &radio.config.net, sizeof radio.draft);
        radio.draft_requires_psk = 0;
        page(NX_NETWORK_MENU);
    }
}

void nx_enable_wlan_scan_only(void)
{
    nx_enable_wlan_assistant(0);
    radio.wlan = WLAN_SCAN_ONLY;
}

int nx_poll(void)
{
    int slot = 0;
    if (radio.scene_start) {
        if (radio.pending[VOLUME_SLOT].kind) slot = VOLUME_SLOT;
        else if (radio.pending[LIGHT_SLOT].kind) slot = LIGHT_SLOT;
        else radio.scene_start = 0;
    }
    while (slot < SLOTS && !radio.pending[slot].kind) ++slot;
    if (slot < SLOTS) {
        struct action *action = &radio.pending[slot];
        byte_copy(&radio.action, action, sizeof *action);
        action->kind = NX_NONE;
        return radio.action.kind;
    }
    radio.action.kind = NX_NONE;
    radio.action.value = 0;
    radio.action.id = 0;
    return NX_NONE;
}

int nx_action_value(void) { return radio.action.value; }
unsigned nx_action_id(void) { return radio.action.id; }
const char *nx_action_url(void)
{
    return radio.action.kind == NX_OPEN_STREAM ? nx_station_url(radio.action.value) : "";
}

int nx_station_count(void) { return radio.count; }
static int valid_index(int i) { return i >= 0 && i < radio.count; }
static int valid_alarm_source(int station, int count)
{
    return station == NX_ALARM_TONE_STATION || (station >= 0 && station < count);
}
unsigned nx_favorites(void) { return radio.favorites; }

int nx_favorite(int station)
{
    return valid_index(station) && (radio.favorites & (1u << station)) != 0;
}

int nx_favorite_count(void)
{
    int count = 0;
    for (unsigned bits = radio.favorites; bits; bits &= bits - 1) ++count;
    return count;
}

int nx_favorite_station(int position)
{
    if (position < 0) return -1;
    for (int station = 0; station < radio.count; ++station)
        if (nx_favorite(station) && position-- == 0) return station;
    return -1;
}

int nx_favorite_selected(void)
{
    int position = 0;
    if (!nx_favorite(radio.station)) return -1;
    for (int station = 0; station < radio.station; ++station)
        position += nx_favorite(station);
    return position;
}

static void select_visible_favorite(void)
{
    if (radio.page != NX_FAVORITES_VIEW || !radio.favorites || nx_favorite(radio.station))
        return;
    for (int station = radio.station + 1; station < radio.count; ++station) {
        if (nx_favorite(station)) {
            radio.station = station;
            return;
        }
    }
    radio.station = nx_favorite_station(0);
}

void nx_restore_favorites(unsigned mask)
{
    radio.favorites = mask & ((1u << radio.count) - 1u);
    select_visible_favorite();
}

int nx_favorite_set(int station, int enabled)
{
    if (!valid_index(station) || (unsigned)enabled > 1u) return 0;
    if (enabled != nx_favorite(station)) {
        radio.favorites ^= 1u << station;
        select_visible_favorite();
        save();
    }
    return 1;
}

const char *nx_station_name(int i) { return valid_index(i) ? radio.list[i].name : ""; }
const char *nx_station_saved_url(int i) { return valid_index(i) ? radio.list[i].url : ""; }
const char *nx_station_url(int i)
{
    /* Exports and the editor use the stored URL. Only playback of the original
     * factory station uses its lower-bitrate simulcast over WLAN. */
    if (i >= 0 && i == radio.sunshine && radio.config.net.mode == NX_WLAN)
        return "http://stream.sunshine-live.de/live/mp3-128";
    return nx_station_saved_url(i);
}

static int station_url_valid(const char *url)
{
    for (const char *scheme = "http"; *scheme; ++scheme) {
        char ch = *url++;
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 'a' - 'A');
        if (ch != *scheme) return 0;
    }
    if (*url == 's' || *url == 'S') ++url;
    if (*url++ != ':' || *url++ != '/' || *url++ != '/') return 0;
    const char *host = url;
    while ((*url >= 'a' && *url <= 'z') || (*url >= 'A' && *url <= 'Z') ||
           (*url >= '0' && *url <= '9') || *url == '-' || *url == '.') ++url;
    if (url == host) return 0;
    if (*url == ':') {
        unsigned port = 0;
        ++url;
        while (*url >= '0' && *url <= '9') {
            port = 10u * port + (unsigned)(*url++ - '0');
            if (port > 65535) return 0;
        }
        if (!port) return 0;
    }
    if (*url && *url != '/' && *url != '?' && *url != '#') return 0;
    while (*url) if (*url++ == ' ') return 0;
    return 1;
}

static int station_valid(const struct nx_station_entry *entry)
{
    const char *name = entry->name;
    while (*name == ' ') ++name;
    return *name && station_url_valid(entry->url);
}

static int make_station(struct nx_station_entry *entry, const char *name, const char *url)
{
    return copy_text(entry->name, sizeof entry->name, name) &&
        copy_text(entry->url, sizeof entry->url, url) && station_valid(entry);
}

static void save_stations(void)
{
    radio.station_revision_valid = 0;
    save();
}

int nx_station_add(const char *name, const char *url)
{
    if (radio.count >= NX_STATION_LIMIT || !make_station(&radio.list[radio.count], name, url))
        return 0;
    ++radio.count;
    save_stations();
    return 1;
}

int nx_station_edit(int index, const char *name, const char *url)
{
    struct nx_station_entry entry;
    if (!valid_index(index) || !make_station(&entry, name, url)) return 0;
    if (!same_text(radio.list[index].url, entry.url)) {
        if (index == radio.active_station) nx_stop_station();
        if (index == radio.sunshine) radio.sunshine = -1;
    }
    byte_copy(&radio.list[index], &entry, sizeof entry);
    save_stations();
    return 1;
}

/* old_index -> new_index or -1. Keep the stream request, selection, adaptive
 * Sunshine URL and the presets attached to the same station. */
static void remap_stations(const int *map, int count)
{
    int selected = valid_index(radio.station) ? map[radio.station] : -1;
    unsigned favorites = 0;
    for (int old = 0; old < radio.count; ++old)
        if (map[old] >= 0 && nx_favorite(old)) favorites |= 1u << map[old];
    for (unsigned i = 0; i < NX_ALARM_COUNT; ++i) {
        struct nx_alarm *alarm = &radio.alarms[i];
        if (alarm->station == NX_ALARM_TONE_STATION) continue;
        alarm->station = valid_index(alarm->station) ? map[alarm->station] : -1;
        if (alarm->station < 0) alarm->enabled = 0;
    }
    if ((radio.alarm_changes & (1u << ALARM_STATION)) &&
        radio.alarm_draft.station != NX_ALARM_TONE_STATION) {
        radio.alarm_draft.station = valid_index(radio.alarm_draft.station) ? map[radio.alarm_draft.station] : -1;
        if (radio.alarm_draft.station < 0) radio.alarm_changes &= ~(1u << ALARM_STATION);
    }
    for (int i = 0; i < NX_PRESET_COUNT; ++i) {
        int old = radio.config.preset[i];
        radio.config.preset[i] = valid_index(old) ? map[old] : -1;
    }
    if (valid_index(radio.sunshine)) radio.sunshine = map[radio.sunshine];
    if (valid_index(radio.active_station)) {
        radio.active_station = map[radio.active_station];
        if (radio.active_station < 0) nx_stop_station();
        else if (radio.pending[PLAYBACK_SLOT].kind == NX_OPEN_STREAM)
            radio.pending[PLAYBACK_SLOT].value = radio.active_station;
    }
    radio.count = count;
    if (selected >= 0) radio.station = selected;
    else if (!valid_index(radio.station)) radio.station = count ? count - 1 : 0;
    nx_restore_favorites(favorites);
    save_stations();
}

int nx_station_move(int from, int to)
{
    if (!valid_index(from) || !valid_index(to)) return 0;
    if (from == to) return 1;
    int map[NX_STATION_LIMIT];
    for (int i = 0; i < radio.count; ++i) map[i] = i;
    struct nx_station_entry entry;
    byte_copy(&entry, &radio.list[from], sizeof entry);
    int step = from < to ? 1 : -1;
    for (int i = from; i != to; i += step) {
        byte_copy(&radio.list[i], &radio.list[i + step], sizeof entry);
        map[i + step] = i;
    }
    byte_copy(&radio.list[to], &entry, sizeof entry);
    map[from] = to;
    remap_stations(map, radio.count);
    return 1;
}

int nx_station_delete(int index)
{
    if (!valid_index(index)) return 0;
    int map[NX_STATION_LIMIT];
    for (int i = 0; i < radio.count; ++i) {
        map[i] = i == index ? -1 : i - (i > index);
        if (i > index) byte_copy(&radio.list[i - 1], &radio.list[i], sizeof radio.list[i]);
    }
    byte_clear(&radio.list[radio.count - 1], sizeof radio.list[0]);
    remap_stations(map, radio.count - 1);
    return 1;
}

int nx_station_import(const struct nx_station_entry *entries, unsigned count)
{
    if (count > NX_STATION_LIMIT || (count && !entries)) return 0;
    struct nx_station_entry checked;
    for (unsigned j = 0; j < count; ++j)
        if (!make_station(&checked, entries[j].name, entries[j].url)) return 0;

    /* Prefer exact matches, then match renamed streams by URL. Never map
     * multiple old stations onto one new row, even with duplicate URLs. */
    int map[NX_STATION_LIMIT];
    unsigned used = 0;
    for (int i = 0; i < radio.count; ++i) map[i] = -1;
    for (int exact = 1; exact >= 0; --exact) {
        for (int i = 0; i < radio.count; ++i) {
            if (map[i] >= 0) continue;
            for (unsigned j = 0; j < count; ++j) {
                if ((used & (1u << j)) || !same_text(entries[j].url, radio.list[i].url) ||
                    (exact && !same_text(entries[j].name, radio.list[i].name))) continue;
                used |= 1u << j;
                map[i] = (int)j;
                break;
            }
        }
    }
    byte_clear(radio.list, sizeof radio.list);
    for (unsigned j = 0; j < count; ++j)
        make_station(&radio.list[j], entries[j].name, entries[j].url);
    remap_stations(map, (int)count);
    /* Importing the original CSV after deleting the factory row should
     * also restore its WLAN simulcast. Never substitute a custom namesake. */
    if (radio.sunshine < 0)
        for (int i = 0; i < radio.count; ++i)
            if (same_text(radio.list[i].url, sunshine_url) && same_text(radio.list[i].name, "Sunshine Live")) {
                radio.sunshine = i;
                break;
            }
    return 1;
}

int nx_settings_first(void) { return radio.row >= LIST_ROWS ? radio.row - LIST_ROWS + 1 : 0; }
int nx_settings_item(int index)
{
    return index >= 0 && index < SETTINGS_ITEMS ? settings_items[index].page : -1;
}
int nx_selected(void) { return radio.station; }
int nx_active_station(void)
{
    return active_playback() && valid_index(radio.active_station) ? radio.active_station : -1;
}

int nx_alarm_tone_active(void)
{
    return active_playback() && radio.active_station == NX_ALARM_TONE_STATION;
}

int nx_alarm_stream_request(unsigned request)
{
    return request && request == radio.stream_request && request == radio.alarm_stream_request &&
           radio.alarm_active && active_playback();
}
int nx_wlan_scan_count(void) { return radio.scan.count; }
int nx_wlan_scan_selected(void) { return radio.row; }
const struct nx_wlan_network *nx_wlan_scan_entry(int index)
{
    return index >= 0 && index < radio.scan.count ? &radio.scan.networks[index] : 0;
}
int nx_wlan_scan_status(void)
{
    if (radio.page != NX_WLAN_SCAN) return NX_SCAN_IDLE;
    if (radio.scan.request) return NX_SCAN_RUNNING;
    return radio.scan.failure ? NX_SCAN_FAILED : NX_SCAN_COMPLETE;
}
int nx_wlan_scan_pending(unsigned request)
{
    return request && request == radio.scan.request && radio.page == NX_WLAN_SCAN;
}
const char *nx_notice(void) { return radio.message ? nx_label(radio.message) : 0; }
int nx_page(void) { return radio.page; }
int nx_network_mode(void) { return radio.config.net.mode; }
unsigned nx_stream_buffer_level(void) { return stream_buffer_level; }

int nx_stream_buffer_update(unsigned level)
{
    if (level > NX_BUFFER_LEVEL_MAX || level == stream_buffer_level) return 0;
    stream_buffer_level = level;
    return 1;
}
int nx_dhcp(void) { return radio.config.net.dhcp; }
int nx_network_status(void) { return radio.network; }
int nx_player_status(void) { return radio.playing; }
unsigned nx_player_request(void) { return radio.stream_request; }
const char *nx_current_ip(void) { return radio.ip; }
int nx_brightness_is_discrete(void) { return radio.light == LIGHT_STEADY; }
int nx_wlan_ready(void) { return radio.wlan == WLAN_AVAILABLE; }
int nx_volume(void) { return radio.volume; }
int nx_bass(void) { return radio.config.bass; }
int nx_treble(void) { return radio.config.treble; }
unsigned nx_volume_percent(void) { return (unsigned)((radio.volume + 60) * 100 + 22) / 45u; }
int nx_muted(void) { return radio.muted; }
const char *nx_wifi_key(void) { return radio.config.net.psk; }

static int brightness_level(int value)
{
    if (radio.light == LIGHT_FINE) return (value + 5) / 10 * 10;
    if (radio.light == LIGHT_STEADY) return value < 25 ? 0 : value < 75 ? 50 : 100;
    return value;
}

int nx_brightness(void)
{
    return radio.alarm_active ? brightness_level(radio.alarm_brightness) : radio.brightness;
}

int nx_backlight_level(void)
{
    if (radio.page == NX_STANDBY) return 0;
    if (radio.alarm_active) return nx_brightness();
    if (!radio.saver_active) return radio.brightness;
    int limit = brightness_level((int)radio.saver_brightness);
    return limit < radio.brightness ? limit : radio.brightness;
}

static void set_brightness_capability(enum light_capability capability)
{
    radio.light = capability;
    radio.config.brightness = brightness_level(radio.config.brightness);
    radio.brightness = brightness_level(radio.brightness);
    apply_brightness();
}

void nx_use_discrete_brightness(void) { set_brightness_capability(LIGHT_STEADY); }
void nx_use_fine_brightness(void) { set_brightness_capability(LIGHT_FINE); }

static void set_runtime_brightness(int value)
{
    if (radio.brightness == value) return;
    int before = nx_backlight_level();
    radio.brightness = value;
    if (nx_backlight_level() != before) apply_brightness();
}

int nx_set_brightness(int value)
{
    if (value < 0 || value > 100) return 0;
    value = brightness_level(value);
    set_runtime_brightness(value);
    if (radio.config.brightness != value) {
        radio.config.brightness = value;
        save();
    }
    return 1;
}

static int ipv4(const char *text, uint32_t *address)
{
    uint32_t total = 0;
    for (unsigned part = 0; part < 4; ++part) {
        unsigned byte = 0, digits = 0;
        if (*text == '0' && text[1] >= '0' && text[1] <= '9') return 0;
        while (*text >= '0' && *text <= '9') {
            if (++digits > 3) return 0;
            byte = byte * 10 + (unsigned)(*text++ - '0');
        }
        if (!digits || byte > 255) return 0;
        total = (total << 8) | byte;
        if (part < 3 && *text++ != '.') return 0;
    }
    if (*text) return 0;
    *address = total;
    return 1;
}

static int host_valid(const char *text, unsigned capacity)
{
    unsigned label = 0;
    int numeric = 1;
    for (unsigned i = 0; i < capacity; ++i) {
        char c = text[i];
        if (!c || c == '.') {
            if (!label || text[i - 1] == '-') return 0;
            if (!c) {
                uint32_t ip;
                return !numeric || (ipv4(text, &ip) && (ip >> 24) && (ip >> 24) < 224);
            }
            label = 0;
        } else {
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c == '-' && label))
                numeric = 0;
            else if (c < '0' || c > '9') return 0;
            ++label;
        }
    }
    return 0;
}

#include "clock.inc"
#include "saver.inc"

const struct nx_mqtt_config *nx_mqtt_config(void) { return &radio.mqtt; }
unsigned nx_mqtt_revision(void) { return radio.mqtt_revision; }

static int mqtt_topic_valid(const char *topic)
{
    if (!topic[0]) return 1; /* Device-specific default. */
    int segment = 0;
    for (unsigned i = 0; i < NX_MQTT_BASE_BYTES; ++i) {
        char c = topic[i];
        if (!c) return segment;
        if (c == '/') {
            if (!segment) return 0;
            segment = 0;
        } else {
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) return 0;
            segment = 1;
        }
    }
    return 0;
}

static int mqtt_config_valid(const struct nx_mqtt_config *config)
{
    return (unsigned)config->enabled <= 1u && config->port && config->port <= 65535u &&
        (config->host[0] ? host_valid(config->host, sizeof config->host) : !config->enabled) &&
        (config->username[0] || !config->password[0]) &&
        (unsigned)config->discovery <= 1u && mqtt_topic_valid(config->base_topic);
}

static int mqtt_config_same(const struct nx_mqtt_config *a, const struct nx_mqtt_config *b)
{
    return a->enabled == b->enabled && a->port == b->port &&
        same_text(a->host, b->host) && same_text(a->username, b->username) &&
        same_text(a->password, b->password) && a->discovery == b->discovery &&
        same_text(a->base_topic, b->base_topic);
}

static int use_mqtt_config(const struct nx_mqtt_config *config)
{
    if (mqtt_config_same(&radio.mqtt, config)) return 0;
    radio.mqtt = *config;
    ++radio.mqtt_revision;
    return 1;
}

int nx_mqtt_configure(const struct nx_mqtt_config *config)
{
    if (!config) return 0;
    struct nx_mqtt_config next = {
        .port = config->port ? config->port : NX_MQTT_DEFAULT_PORT,
        .enabled = config->enabled,
        .discovery = config->discovery
    };
    int valid = copy_text(next.host, sizeof next.host, config->host) &&
        copy_text(next.username, sizeof next.username, config->username) &&
        copy_text(next.password, sizeof next.password, config->password) &&
        copy_text(next.base_topic, sizeof next.base_topic, config->base_topic) &&
        mqtt_config_valid(&next);
    if (valid && use_mqtt_config(&next)) save();
    byte_clear(&next, sizeof next);
    return valid;
}

enum { NX_MQTT_V6_BYTES = 1 + NX_MQTT_BASE_BYTES };

static int mqtt_v6_needed(void)
{
    return radio.mqtt.discovery || radio.mqtt.base_topic[0];
}

static void mqtt_v6_encode(unsigned char *out)
{
    out[0] = (unsigned char)radio.mqtt.discovery;
    byte_copy(out + 1, radio.mqtt.base_topic, length(radio.mqtt.base_topic) + 1);
}

static int mqtt_v6_decode(struct nx_mqtt_config *mqtt, const unsigned char *in)
{
    mqtt->discovery = in[0];
    return copy_text(mqtt->base_topic, sizeof mqtt->base_topic, (const char *)in + 1) &&
        mqtt_config_valid(mqtt);
}

static int valid_psk(const char *text)
{
    unsigned n = length(text);
    if (!n || (n >= 8 && n <= 63)) return 1;
    if (n != 64) return 0;
    while (*text) {
        char c = *text++;
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
              (c >= 'A' && c <= 'F'))) return 0;
    }
    return 1;
}

static int valid_network(const struct network *c)
{
    uint32_t ip = 0, mask = 0, ignored;
    if ((c->mode != NX_LAN && c->mode != NX_WLAN) ||
        (c->dhcp != 0 && c->dhcp != 1)) return 0;
    if (c->mode == NX_WLAN && !c->ssid[0]) return 0;
    if (!valid_psk(c->psk)) return 0;
    if ((c->ip[0] && !ipv4(c->ip, &ip)) ||
        (c->netmask[0] && (!ipv4(c->netmask, &mask) || !mask ||
                         (~mask & (~mask + 1u)))) ||
        (c->gateway[0] && !ipv4(c->gateway, &ignored)) ||
        (c->dns[0] && !ipv4(c->dns, &ignored))) return 0;
    return c->dhcp || (ip && ip != UINT32_MAX && mask);
}

static int build_network(struct network *next, int mode, int dhcp,
                         const char *ssid, const char *psk, const char *ip,
                         const char *gateway, const char *netmask, const char *dns)
{
    if (mode == NX_WLAN && !wlan_allowed()) return 0;
    next->mode = mode;
    next->dhcp = dhcp;
    if (!copy_text(next->ssid, sizeof next->ssid, ssid)) return 0;
    if (!psk) psk = same_text(next->ssid, radio.config.net.ssid) ? radio.config.net.psk : "";
    return copy_text(next->psk, sizeof next->psk, psk) &&
           copy_text(next->ip, sizeof next->ip, ip) &&
           copy_text(next->netmask, sizeof next->netmask, netmask) &&
           copy_text(next->gateway, sizeof next->gateway, gateway) &&
           copy_text(next->dns, sizeof next->dns, dns) && valid_network(next);
}

int nx_check_network(int mode, int dhcp, const char *ssid, const char *psk,
                     const char *ip, const char *gateway, const char *netmask,
                     const char *dns)
{
    struct network next;
    int valid = build_network(&next, mode, dhcp, ssid, psk, ip, gateway, netmask, dns);
    byte_clear(&next, sizeof next);
    return valid;
}

int nx_wlan_profile(const char *ssid, const char *psk, int apply)
{
    char name[sizeof radio.config.net.ssid], secret[sizeof radio.config.net.psk];
    if (radio.config.net.mode != NX_LAN || !copy_text(name, sizeof name, ssid) || !*name) return 0;
    if (!psk) psk = same_text(name, radio.config.net.ssid) ? radio.config.net.psk : "";
    int valid = copy_text(secret, sizeof secret, psk) && valid_psk(secret);
    if (valid && apply) {
        byte_copy(radio.config.net.ssid, name, sizeof name);
        byte_copy(radio.config.net.psk, secret, sizeof secret);
        save();
    }
    byte_clear(secret, sizeof secret);
    return valid;
}

static int has_seed(const unsigned char *seed)
{
    unsigned flags = 0;
    if (!seed) return 0;
    for (unsigned i = 0; i < NX_WLAN_SEED_BYTES; ++i) flags |= seed[i];
    return flags != 0;
}

int nx_wlan_get_seed(unsigned char output[NX_WLAN_SEED_BYTES])
{
    if (output) byte_copy(output, radio.wlan_seed, sizeof radio.wlan_seed);
    return has_seed(radio.wlan_seed);
}

int nx_wlan_set_seed(const unsigned char seed[NX_WLAN_SEED_BYTES])
{
    if (!has_seed(seed)) return 0;
    byte_copy(radio.wlan_seed, seed, sizeof radio.wlan_seed);
    save();
    return 1;
}

void nx_wlan_clear_seed(void)
{
    byte_clear(radio.wlan_seed, sizeof radio.wlan_seed);
}

static void remember_lan(const struct network *c)
{
    radio.lan.dhcp = c->dhcp;
    byte_copy(radio.lan.ipv4[0], c->ip, sizeof c->ip);
    byte_copy(radio.lan.ipv4[1], c->netmask, sizeof c->netmask);
    byte_copy(radio.lan.ipv4[2], c->gateway, sizeof c->gateway);
    byte_copy(radio.lan.ipv4[3], c->dns, sizeof c->dns);
}

int nx_lan_dhcp(void) { return radio.lan.dhcp; }
const char *nx_lan_text(int field)
{
    return field >= NX_IP && field <= NX_DNS ? radio.lan.ipv4[field - NX_IP] : "";
}

int nx_wlan_restore_previous(void)
{
    if (!take_previous_wlan()) return 0;
    if (radio.page == NX_NETWORK_MENU) {
        byte_copy(&radio.draft, &radio.config.net, sizeof radio.draft);
        radio.draft_requires_psk = 0;
        page(NX_NETWORK_MENU);
    }
    request_network();
    save();
    radio.message = NXL_RECONNECT;
    return 1;
}

void nx_wlan_fallback_to_lan(void)
{
    if (radio.config.net.mode != NX_WLAN) return;
    take_previous_wlan();
    struct network *c = &radio.config.net;
    c->mode = NX_LAN;
    c->dhcp = radio.lan.dhcp;
    byte_copy(c->ip, radio.lan.ipv4[0], sizeof c->ip);
    byte_copy(c->netmask, radio.lan.ipv4[1], sizeof c->netmask);
    byte_copy(c->gateway, radio.lan.ipv4[2], sizeof c->gateway);
    byte_copy(c->dns, radio.lan.ipv4[3], sizeof c->dns);
    request_network();
    save();
    radio.message = NXL_WLAN_FAILED;
}

/* Save the last working WLAN while the candidate is negotiating. The seed
 * and other settings must still advance on each persistent write. */
static const struct network *stored_network(void)
{
    return radio.previous_wlan.mode == NX_WLAN ? &radio.previous_wlan : &radio.config.net;
}

static void use_network(const struct network *c)
{
    if (c->mode == NX_LAN) {
        byte_clear(&radio.previous_wlan, sizeof radio.previous_wlan);
        remember_lan(c);
    } else if (radio.network == NX_NET_UP && radio.config.net.mode == NX_WLAN &&
               radio.previous_wlan.mode != NX_WLAN &&
               (!same_text(c->ssid, radio.config.net.ssid) ||
                !same_text(c->psk, radio.config.net.psk))) {
        byte_copy(&radio.previous_wlan, &radio.config.net, sizeof radio.previous_wlan);
    }
    byte_copy(&radio.config.net, c, sizeof *c);
    request_network();
    save();
}

int nx_apply_network(int mode, int dhcp, const char *ssid, const char *psk,
                     const char *ip, const char *gateway, const char *netmask,
                     const char *dns)
{
    struct network next;
    if (!build_network(&next, mode, dhcp, ssid, psk, ip, gateway, netmask, dns)) {
        byte_clear(&next, sizeof next);
        return 0;
    }
    use_network(&next);
    if (radio.page == NX_NETWORK_MENU || radio.page == NX_EDIT || radio.page == NX_WLAN_SCAN ||
        radio.page == NX_WLAN_AP_MENU) {
        byte_clear(radio.edit, sizeof radio.edit);
        byte_copy(&radio.draft, &next, sizeof next);
        radio.draft_requires_psk = 0;
        page(NX_NETWORK_MENU);
    }
    byte_clear(&next, sizeof next);
    return 1;
}

void nx_network_result_for(unsigned request, int state, const char *ip)
{
    uint32_t address;
    if (!request || request != radio.network_request || state < NX_NET_DOWN ||
        state > NX_NET_ERROR) return;
    if (state == NX_NET_UP && (!ip || !ipv4(ip, &address) || !address)) return;
    radio.network = state;
    if ((radio.message == NXL_START_LINK || radio.message == NXL_RECONNECT) && state != NX_NET_CONNECTING)
        radio.message = 0;
    if (state == NX_NET_UP) {
        copy_text(radio.ip, sizeof radio.ip, ip);
        if (radio.previous_wlan.mode == NX_WLAN) {
            byte_clear(&radio.previous_wlan, sizeof radio.previous_wlan);
            save();
        }
    } else byte_clear(radio.ip, sizeof radio.ip);
}

void nx_network_result(int state, const char *ip)
{
    nx_network_result_for(radio.network_request, state, ip);
}

void nx_wlan_scan_busy(unsigned request, int playing)
{
    if (!nx_wlan_scan_pending(request)) return;
    radio.scan.request = 0;
    radio.scan.failure = playing ? NXL_STOP_FIRST : NXL_LAN_FIRST;
}

void nx_wlan_scan_result(unsigned request, int success, const struct nx_wlan_network *networks,
                         unsigned count)
{
    if (!nx_wlan_scan_pending(request)) return;
    radio.scan.request = 0;
    if (!success || (count && !networks)) {
        radio.scan.failure = NXL_SCAN_FAILED;
        return;
    }
    if (count > NX_WLAN_SCAN_MAX) count = NX_WLAN_SCAN_MAX;
    for (unsigned i = 0; i < count; ++i) {
        struct nx_wlan_network entry;
        if (!networks[i].ssid[0] || !copy_text(entry.ssid, sizeof entry.ssid, networks[i].ssid))
            continue;
        entry.secured = networks[i].secured != 0;
        int index = 0;
        for (; index < radio.scan.count; ++index) {
            const struct nx_wlan_network *known = &radio.scan.networks[index];
            if (known->secured == entry.secured && same_text(known->ssid, entry.ssid)) break;
        }
        if (index == radio.scan.count) radio.scan.networks[radio.scan.count++] = entry;
    }
}

int nx_wlan_ap_pending(unsigned request)
{
    return request && request == radio.ap.request && radio.page == NX_WLAN_AP_MENU;
}

const struct nx_wlan_access_point *nx_wlan_ap_target(unsigned request)
{
    if (!nx_wlan_ap_pending(request) || radio.ap.operation != NX_SELECT_WLAN_AP ||
        radio.row >= radio.ap.count) return 0;
    return &radio.ap.entries[radio.row];
}

void nx_wlan_ap_result(unsigned request, enum nx_wlan_ap_status status,
                       const struct nx_wlan_access_point *aps, unsigned count)
{
    if (!nx_wlan_ap_pending(request)) return;
    int selecting = radio.ap.operation == NX_SELECT_WLAN_AP;
    if ((selecting && status == NX_WLAN_AP_LIST) ||
        (!selecting && (status == NX_WLAN_AP_CONNECTED || status == NX_WLAN_AP_RESTORED))) return;
    radio.ap.request = 0;
    switch (status) {
    case NX_WLAN_AP_LIST:
        radio.ap.notice = NXL_AP_NONE_FOUND;
        if (count && !aps) {
            radio.ap.notice = NXL_SCAN_FAILED;
            break;
        }
        if (count > NX_WLAN_AP_MAX) count = NX_WLAN_AP_MAX;
        for (unsigned i = 0; i < count; ++i) {
            if (!aps[i].channel || aps[i].channel > 14) continue;
            if (aps[i].current) radio.row = radio.ap.count;
            radio.ap.entries[radio.ap.count++] = aps[i];
        }
        if (radio.ap.count) radio.ap.notice = NXL_NONE;
        break;
    case NX_WLAN_AP_STOP_FIRST:
        radio.ap.notice = NXL_STOP_FIRST;
        break;
    case NX_WLAN_AP_FAILED:
        radio.ap.notice = selecting ? NXL_AP_SWITCH_FAILED : NXL_SCAN_FAILED;
        if (!wlan_ap_available()) {
            radio.ap.count = 0;
            radio.row = 0;
        }
        break;
    case NX_WLAN_AP_CONNECTED:
    case NX_WLAN_AP_RESTORED:
        for (int i = 0; i < radio.ap.count; ++i) {
            struct nx_wlan_access_point *entry = &radio.ap.entries[i];
            if (count && aps) {
                unsigned byte = 0;
                while (byte < sizeof entry->bssid && entry->bssid[byte] == aps[0].bssid[byte]) ++byte;
                entry->current = byte == sizeof entry->bssid;
                if (entry->current && aps[0].channel && aps[0].channel <= 14)
                    entry->channel = aps[0].channel;
            } else if (status == NX_WLAN_AP_CONNECTED) {
                entry->current = i == radio.row;
            }
        }
        radio.ap.notice = status == NX_WLAN_AP_CONNECTED ? NXL_AP_CONNECTED : NXL_AP_RESTORED;
        break;
    }
}

void nx_player_result_for(unsigned request, int state)
{
    if (!request || request != radio.stream_request || state < NX_STOPPED ||
        state > NX_OUTPUT_ERROR) return;
    if (!active_playback() && state != NX_STOPPED) return;
    if (nx_alarm_stream_request(request) &&
        (state == NX_PLAY_ERROR || state == NX_OUTPUT_ERROR || state == NX_STOPPED)) {
        play_alarm_tone();
        return;
    }
    radio.playing = state;
    if (!active_playback()) nx_stream_buffer_update(0);
}

void nx_player_result(int state)
{
    nx_player_result_for(radio.stream_request, state);
}

static const char *field_text(const struct network *config, int field)
{
    switch (field) {
    case NX_SSID: return config->ssid;
    case NX_PSK: return config->psk;
    case NX_IP: return config->ip;
    case NX_NETMASK: return config->netmask;
    case NX_GATEWAY: return config->gateway;
    case NX_DNS: return config->dns;
    default: return "";
    }
}

const char *nx_config_text(int field)
{
    return field == NX_PSK ? "" : field_text(&radio.config.net, field);
}

static int editor_capacity(int field)
{
    if (field == NX_NTP_SERVER) return (int)sizeof radio.clock_draft.server;
    return field == NX_SSID ? 33 : field == NX_PSK ? 65 : 16;
}

static int wlan_menu(void)
{
    return radio.draft.mode == NX_WLAN && nx_wlan_scan_available();
}

static int network_fields(int fields[NETWORK_FIELDS])
{
    int count = 0;
    fields[count++] = MODE_ROW;
    int wireless = wlan_menu();
    if (wireless) {
        fields[count++] = SCAN_ROW;
        if (wlan_ap_available() && same_text(radio.draft.ssid, radio.config.net.ssid))
            fields[count++] = AP_ROW;
    }
    else fields[count++] = DHCP_ROW;
    if (radio.draft.mode == NX_WLAN) {
        fields[count++] = NX_SSID;
        fields[count++] = NX_PSK;
    }
    if (wireless && radio.wlan == WLAN_SCAN_ONLY) {
        fields[count++] = APPLY_ROW;
        return count;
    }
    if (wireless) fields[count++] = DHCP_ROW;
    if (!radio.draft.dhcp) {
        fields[count++] = NX_IP;
        fields[count++] = NX_NETMASK;
        fields[count++] = NX_GATEWAY;
        fields[count++] = NX_DNS;
    }
    fields[count++] = APPLY_ROW;
    return count;
}

static void page(int next)
{
    int was_standby = radio.page == NX_STANDBY;
    if (radio.page == NX_ALARM_EDIT && next != NX_ALARM_EDIT) {
        alarm_edit_save();
        radio.alarm_editing = 0;
    }
    if (radio.page == NX_WLAN_SCAN) {
        radio.scan.request = 0;
        radio.scan.count = 0;
        radio.scan.failure = 0;
        radio.pending[SCAN_SLOT].kind = NX_NONE;
    }
    if (radio.page == NX_WLAN_AP_MENU && next != NX_WLAN_AP_MENU) {
        byte_clear(&radio.ap, sizeof radio.ap);
        radio.pending[SCAN_SLOT].kind = NX_NONE;
    }
    radio.page = next;
    radio.row = 0;
    radio.tone_adjust = 0;
    radio.arm_preset = 0;
    radio.preset_pending = 0;
    if (next == NX_FAVORITES_VIEW) select_visible_favorite();
    if (was_standby != (next == NX_STANDBY)) {
        apply_brightness();
        if (was_standby) nx_user_activity();
    }
}

static void open_clock_view(void)
{
    int wlan_page = radio.page == NX_WLAN_SCAN || radio.page == NX_WLAN_AP_MENU;
    radio.clock_return_page = wlan_page ? NX_NETWORK_MENU : radio.page;
    radio.clock_return_row = wlan_page ? 0 : radio.row;
    page(NX_CLOCK_INFO);
}

static void return_from_scan(int field)
{
    page(NX_NETWORK_MENU);
    int fields[NETWORK_FIELDS];
    int count = network_fields(fields);
    for (int i = 0; i < count; ++i)
        if (fields[i] == field) radio.row = i;
}

static int move(int value, int count, int key)
{
    if (key == NX_DOWN) return value + 1 == count ? 0 : value + 1;
    return value == 0 ? count - 1 : value - 1;
}

static void play(int index)
{
    if (!valid_index(index)) return;
    radio.alarm_stream_request = 0;
    radio.scene_start = 0;
    nx_stream_buffer_update(0);
    radio.station = radio.active_station = index;
    radio.playing = NX_OPENING;
    radio.stream_request = queue(PLAYBACK_SLOT, NX_OPEN_STREAM, index);
    page(NX_NOW_PLAYING);
}

static void play_alarm_tone(void)
{
    radio.alarm_stream_request = 0;
    nx_stream_buffer_update(0);
    radio.active_station = NX_ALARM_TONE_STATION;
    radio.playing = NX_OPENING;
    radio.stream_request = queue(PLAYBACK_SLOT, NX_OPEN_TONE, 0);
}

static void stop(void)
{
    radio.scene_start = 0;
    radio.alarm_stream_request = 0;
    if (radio.playing != NX_STOPPED) {
        radio.stream_request = queue(PLAYBACK_SLOT, NX_STOP_STREAM, 0);
        radio.playing = NX_STOPPED;
        nx_stream_buffer_update(0);
    }
}

static void play_keep_clock(int index)
{
    if (!valid_index(index)) return;
    int clock_view = radio.page == NX_CLOCK_INFO;
    play(index);
    if (clock_view) page(NX_CLOCK_INFO);
}

int nx_play_station(int station)
{
    if (station < 0 || station >= nx_station_count()) return 0;
    play(station);
    return 1;
}

void nx_stop_station(void) { stop(); }

int nx_preset_station(int slot)
{
    return slot >= 1 && slot <= NX_PRESET_COUNT ? radio.config.preset[slot - 1] : -1;
}

int nx_preset_assign(int slot, int station)
{
    if (slot < 1 || slot > NX_PRESET_COUNT || station < -1 || station >= nx_station_count()) return 0;
    radio.config.preset[slot - 1] = station;
    save();
    return 1;
}

int nx_preset_play(int slot)
{
    int station = nx_preset_station(slot);
    if (!valid_index(station)) return 0;
    play_keep_clock(station);
    return 1;
}

static void store_preset(int slot, int prefer_playing)
{
    int use_active = (prefer_playing && active_playback()) ||
                     radio.page == NX_NOW_PLAYING || radio.page == NX_CLOCK_INFO;
    int station = use_active && valid_index(radio.active_station) ? radio.active_station : radio.station;
    if (valid_index(station) && nx_preset_assign(slot, station))
        radio.message = NXL_SAVED;
}

static void open_editor(int field)
{
    copy_text(radio.edit, sizeof radio.edit, field == NX_NTP_SERVER ?
              radio.clock_draft.server : field_text(&radio.draft, field));
    radio.editing = field;
    radio.caret = 0;
    radio.tap_key = 0;
    radio.uppercase = 0;
    radio.replace_secret = field == NX_PSK && radio.edit[0];
    radio.show_new_key = field == NX_PSK && !radio.edit[0];
    radio.edit_parent = radio.page;
    radio.page = NX_EDIT;
}

int nx_edit_field(void)
{
    return radio.page == NX_EDIT ? radio.editing : 0;
}

/* A tap immediately writes the character at the cursor. Only advancing
 * the cursor is deferred, so accepting or deleting never needs a wait. */
static void finish_tap(void)
{
    if (radio.tap_key) ++radio.caret;
    radio.tap_key = 0;
}

int nx_input_time(unsigned now_ms)
{
    radio.input_ms = now_ms;
    int changed = alarm_edit_idle(now_ms);
    if (clock_tick(now_ms)) changed = 1;
    if (alarm_expire(now_ms)) changed = 1;
    if (radio.playing == NX_OPENING && nx_alarm_stream_request(radio.stream_request) &&
        now_ms - radio.alarm_started_ms >= ALARM_STREAM_START_MS) {
        play_alarm_tone();
        changed = 1;
    }
    if (saver_tick(now_ms)) changed = 1;
    if (radio.page != NX_EDIT || !radio.tap_key ||
        now_ms - radio.typed_ms < TAP_MS) return changed;
    finish_tap();
    return 1;
}

static void editor_digit(int key, int max)
{
    /* ASCII subset of the TerraTec 6921 matrix at 0x602fd49c.
     * The 90elf handset has punctuation on 1 and abc on 2. */
    static const char *const groups[10] = {
        "0 ", "1.,?!-&@*#_~", "abc2", "def3", "ghi4",
        "jkl5", "mno6", "pqrs7", "tuv8", "wxyz9"
    };
    int digit = key - NX_DIGIT_0;
    /* A replacement password can be shorter than the stored one. Explicit
     * cursor movement selects correction of the existing draft instead. */
    if (radio.replace_secret) {
        byte_clear(radio.edit, sizeof radio.edit);
        radio.replace_secret = 0;
    }
    if (key != radio.tap_key) finish_tap();
    if (radio.caret >= max) return;
    if (radio.editing != NX_SSID && radio.editing != NX_PSK && radio.editing != NX_NTP_SERVER) {
        radio.edit[radio.caret++] = (char)('0' + digit);
        return;
    }
    const char *group = groups[digit];
    if (radio.tap_key && group[radio.tap_index + 1]) ++radio.tap_index;
    else radio.tap_index = 0;
    char c = group[radio.tap_index];
    if (radio.uppercase && c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    radio.edit[radio.caret] = c;
    radio.tap_key = key;
    radio.typed_ms = radio.input_ms;
}

static void editor_key(int key)
{
    int field = radio.editing;
    int max = editor_capacity(field) - 1;
    if (key >= NX_DIGIT_0 && key <= NX_DIGIT_9) {
        editor_digit(key, max);
        return;
    }
    if (key == NX_VOL_DOWN) return;
    if (key == NX_VOL_UP) {
        if (field == NX_SSID || field == NX_PSK || field == NX_NTP_SERVER) {
            finish_tap();
            radio.uppercase ^= 1;
        }
        return;
    }
    if (key >= NX_PRESET_1 && key <= NX_PRESET_5) return;
    if (key == NX_LEFT || key == NX_RIGHT || key == NX_NEXT ||
        key == NX_PREVIOUS || key == NX_UP || key == NX_DOWN)
        radio.replace_secret = 0;
    int i = radio.caret;
    int n = (int)length(radio.edit);
    if (key == NX_PLAY || (key == NX_RIGHT && i == n)) key = NX_OK;
    if (key == NX_STOP) key = NX_BACK;
    radio.tap_key = 0;
    if (key == NX_BACK || key == NX_HOME) {
        byte_clear(radio.edit, sizeof radio.edit);
        radio.page = key == NX_HOME ? NX_MENU : radio.edit_parent;
        if (key == NX_HOME) {
            byte_clear(&radio.draft, sizeof radio.draft);
            radio.row = 0;
        }
    } else if (key == NX_OK) {
        char *destination;
        switch (field) {
        case NX_SSID:
            if (!same_text(radio.draft.ssid, radio.edit)) {
                byte_clear(radio.draft.psk, sizeof radio.draft.psk);
                radio.draft_requires_psk = 0;
            }
            destination = radio.draft.ssid;
            break;
        case NX_NTP_SERVER:
            if (!host_valid(radio.edit, sizeof radio.clock.server)) { radio.message = NXL_INVALID; return; }
            destination = radio.clock_draft.server;
            break;
        case NX_PSK: destination = radio.draft.psk; break;
        case NX_IP: destination = radio.draft.ip; break;
        case NX_NETMASK: destination = radio.draft.netmask; break;
        case NX_GATEWAY: destination = radio.draft.gateway; break;
        default: destination = radio.draft.dns; break;
        }
        copy_text(destination, (unsigned)max + 1, radio.edit);
        /* Stage the first complete profile without switching away from LAN.
         * Changes to a saved profile go through the normal Connect flow. */
        if (field == NX_PSK && radio.edit[0] && !radio.config.net.psk[0] &&
            (!radio.config.net.ssid[0] || same_text(radio.config.net.ssid, radio.draft.ssid)) &&
            nx_wlan_profile(radio.draft.ssid, radio.edit, 1))
            radio.message = NXL_STAGED;
        byte_clear(radio.edit, sizeof radio.edit);
        radio.page = radio.edit_parent;
    } else if (key == NX_LEFT && i > 0) {
        --radio.caret;
    } else if ((key == NX_RIGHT || key == NX_NEXT) && i < n && i < max) {
        ++radio.caret;
    } else if (key == NX_PREVIOUS && n) {
        if (i == n) --i;
        for (int j = i; j < n; ++j) radio.edit[j] = radio.edit[j + 1];
        radio.caret = i;
    } else if ((key == NX_UP || key == NX_DOWN) && i < max) {
        if (field == NX_SSID || field == NX_PSK || field == NX_NTP_SERVER) {
            int c = radio.edit[i] ? radio.edit[i] : (key == NX_UP ? '0' - 1 : 'z' + 1);
            c += key == NX_UP ? 1 : -1;
            radio.edit[i] = (char)(c > 126 ? 32 : c < 32 ? 126 : c);
        } else {
            int c = radio.edit[i];
            if (c == '.') c = key == NX_UP ? '0' : '9';
            else if (!c) c = key == NX_UP ? '0' : '9';
            else if ((c == '9' && key == NX_UP) || (c == '0' && key == NX_DOWN)) c = '.';
            else c += key == NX_UP ? 1 : -1;
            radio.edit[i] = (char)c;
        }
    }
}

static void start_wlan_scan(void)
{
    page(NX_WLAN_SCAN);
    radio.scan.request = queue(SCAN_SLOT, NX_SCAN_WLAN, 0);
}

int nx_wlan_start_scan(void)
{
    if (!nx_wlan_scan_available() || radio.page == NX_EDIT || radio.page == NX_STANDBY || radio.ap.request ||
        (radio.wlan == WLAN_SCAN_ONLY && active_playback())) return 0;
    if (radio.scan.request) return 1;
    if (radio.page != NX_WLAN_SCAN) {
        if (radio.page != NX_NETWORK_MENU) {
            byte_copy(&radio.draft, &radio.config.net, sizeof radio.draft);
            radio.draft_requires_psk = 0;
        }
        radio.draft.mode = NX_WLAN;
    }
    start_wlan_scan();
    return 1;
}

static void wlan_scan_key(int key)
{
    if (radio.scan.request) return;
    if (key == NX_UP || key == NX_DOWN) {
        radio.row = move(radio.row, radio.scan.count + 1, key);
    } else if (key == NX_OK || key == NX_RIGHT) {
        if (radio.row == radio.scan.count) {
            start_wlan_scan();
            return;
        }
        const struct nx_wlan_network *chosen = &radio.scan.networks[radio.row];
        if (!chosen->secured || !same_text(radio.draft.ssid, chosen->ssid))
            byte_clear(radio.draft.psk, sizeof radio.draft.psk);
        copy_text(radio.draft.ssid, sizeof radio.draft.ssid, chosen->ssid);
        radio.draft_requires_psk = chosen->secured;
        return_from_scan(radio.draft_requires_psk ? NX_PSK : APPLY_ROW);
        if (radio.draft_requires_psk && !radio.draft.psk[0]) open_editor(NX_PSK);
    }
}

static void wlan_ap_key(int key)
{
    if (radio.ap.request || !wlan_ap_available()) return;
    if (key == NX_UP || key == NX_DOWN) {
        radio.row = move(radio.row, radio.ap.count + 1, key);
        radio.ap.notice = NXL_NONE;
    } else if (key == NX_OK || key == NX_RIGHT) {
        int scanning = radio.row == radio.ap.count;
        if (!scanning && radio.ap.entries[radio.row].current) {
            radio.ap.notice = NXL_AP_CURRENT;
            return;
        }
        if (active_playback()) {
            radio.ap.notice = NXL_STOP_FIRST;
            return;
        }
        if (scanning) radio.row = radio.ap.count = 0;
        radio.ap.operation = scanning ? NX_SCAN_WLAN_APS : NX_SELECT_WLAN_AP;
        radio.ap.request = queue(SCAN_SLOT, radio.ap.operation, 0);
    }
}

static void network_key(int key)
{
    int fields[NETWORK_FIELDS];
    int count = network_fields(fields);
    if (radio.row >= count) radio.row = count - 1;
    if (key == NX_UP || key == NX_DOWN) {
        radio.row = move(radio.row, count, key);
    } else if (key == NX_OK || key == NX_RIGHT) {
        int field = fields[radio.row];
        if (field == SCAN_ROW) {
            if (radio.wlan == WLAN_SCAN_ONLY && active_playback())
                radio.message = NXL_STOP_FIRST;
            else start_wlan_scan();
        } else if (field == AP_ROW) {
            page(NX_WLAN_AP_MENU);
            radio.ap.notice = NXL_AP_BRIEF;
        } else if (field == MODE_ROW) {
            if (radio.draft.mode == NX_LAN && radio.wlan == WLAN_UNAVAILABLE)
                radio.message = NXL_NO_DRIVER;
            else radio.draft.mode = radio.draft.mode == NX_LAN ? NX_WLAN : NX_LAN;
        } else if (field == DHCP_ROW) {
            radio.draft.dhcp = !radio.draft.dhcp;
        } else if (field == APPLY_ROW) {
            /* LAN must not save or validate a half-entered, hidden WLAN draft. */
            if (radio.draft.mode == NX_LAN) {
                const struct network *saved = stored_network();
                copy_text(radio.draft.ssid, sizeof radio.draft.ssid, saved->ssid);
                copy_text(radio.draft.psk, sizeof radio.draft.psk, saved->psk);
                radio.draft_requires_psk = 0;
            }
            if (radio.draft.mode == NX_WLAN && radio.draft_requires_psk && !radio.draft.psk[0]) {
                radio.message = NXL_NEED_KEY;
            } else if (radio.draft.mode == NX_WLAN && radio.wlan == WLAN_SCAN_ONLY) {
                radio.message = nx_wlan_profile(radio.draft.ssid, radio.draft.psk, 1)
                    ? NXL_STAGED : NXL_INVALID;
            } else if (radio.draft.mode == NX_WLAN && !wlan_allowed()) {
                radio.message = NXL_NO_DRIVER;
            } else if (valid_network(&radio.draft)) {
                use_network(&radio.draft);
                radio.message = NXL_START_LINK;
            } else {
                radio.message = NXL_INVALID;
            }
        } else {
            open_editor(field);
        }
    }
}

static void cancel_current(void)
{
    switch (radio.page) {
    case NX_CLOCK_INFO:
        page(radio.clock_return_page);
        radio.row = radio.clock_return_row;
        break;
    case NX_WLAN_SCAN:
        return_from_scan(SCAN_ROW);
        break;
    case NX_WLAN_AP_MENU:
        return_from_scan(AP_ROW);
        break;
    case NX_CLOCK_MENU:
    case NX_TONE_MENU:
    case NX_SAVER_MENU:
    case NX_ABOUT:
    case NX_LANGUAGE_MENU: {
        int previous = radio.page;
        page(NX_SETTINGS);
        for (int i = 0; i < SETTINGS_ITEMS; ++i)
            if (settings_items[i].page == previous) radio.row = i;
        break;
    }
    case NX_ALARM_EDIT:
        page(NX_ALARMS);
        radio.row = (int)radio.alarm_index;
        break;
    case NX_NETWORK_MENU:
        byte_clear(&radio.draft, sizeof radio.draft);
        /* fall through */
    case NX_BRIGHTNESS_MENU:
    case NX_KEY_TEST:
    case NX_UPDATE_MENU:
        page(NX_SETTINGS);
        break;
    case NX_NOW_PLAYING:
        page(NX_STATIONS);
        break;
    default:
        page(NX_MENU);
        break;
    }
}

static void set_runtime_volume(int volume, int muted)
{
    if (radio.volume == volume && radio.muted == muted) return;
    radio.volume = volume;
    radio.muted = muted;
    apply_volume();
}

int nx_set_volume(int value)
{
    if (value < -60 || value > -15) return 0;
    set_runtime_volume(value, radio.muted);
    if (value != radio.config.volume) {
        radio.config.volume = value;
        save();
    }
    return 1;
}

int nx_set_tone(int bass, int treble)
{
    if (bass < -NX_TONE_LIMIT_DB || bass > NX_TONE_LIMIT_DB ||
        treble < -NX_TONE_LIMIT_DB || treble > NX_TONE_LIMIT_DB) return 0;
    if (bass == radio.config.bass && treble == radio.config.treble) return 1;
    radio.config.bass = bass;
    radio.config.treble = treble;
    apply_tone();
    save();
    return 1;
}

int nx_set_mute(int muted)
{
    if (muted != 0 && muted != 1) return 0;
    set_runtime_volume(radio.volume, muted);
    return 1;
}

enum nx_mqtt_control_result nx_mqtt_control(enum nx_mqtt_action action, int preset,
                                           int volume_percent, int brightness, int muted)
{
    if ((unsigned)action > NX_MQTT_STOP || volume_percent < -1 || volume_percent > 100 ||
        brightness < -1 || brightness > 100 || muted < -1 || muted > 1)
        return NX_MQTT_INVALID;

    int station = -1;
    if (action == NX_MQTT_PLAY) {
        if (preset < 1 || preset > NX_PRESET_COUNT) return NX_MQTT_INVALID;
        station = nx_preset_station(preset);
        if (!valid_index(station)) return NX_MQTT_EMPTY_PRESET;
    } else if (preset != -1 ||
               (action == NX_MQTT_SET && volume_percent == -1 && brightness == -1 && muted == -1)) {
        return NX_MQTT_INVALID;
    }

    if (action == NX_MQTT_PLAY) nx_user_activity();
    if (action == NX_MQTT_STOP) stop();
    set_runtime_volume(volume_percent == -1 ? radio.volume : (volume_percent * 45 + 50) / 100 - 60,
                       muted == -1 ? radio.muted : muted);
    if (brightness != -1) set_runtime_brightness(brightness_level(brightness));
    if (action == NX_MQTT_PLAY && (!active_playback() || radio.active_station != station)) {
        play_keep_clock(station);
        radio.scene_start = 1;
    }
    return NX_MQTT_OK;
}

static void volume_key(int key)
{
    int volume = radio.volume;
    if (key == NX_MUTE) nx_set_mute(!radio.muted);
    else nx_set_volume(volume + (key == NX_VOL_UP ? 1 : -1));
}

static int preset_slot(int key)
{
    if (key >= NX_PRESET_1 && key <= NX_PRESET_5) return key - NX_PRESET_1 + 1;
    if (key >= NX_DIGIT_1 && key <= NX_DIGIT_9) return key - NX_DIGIT_1 + 1;
    return 0;
}

/* Preserve the source key so the front panel and the handset can overlap. */
static unsigned preset_key_bit(int key)
{
    return 1u << (unsigned)(key - NX_PRESET_1);
}

static void clock_menu_open(void)
{
    radio.clock_draft = radio.clock;
    radio.clock_hour = radio.clock_valid ? (unsigned)clock_pair(radio.hhmm) : 0;
    radio.clock_minute = radio.clock_valid ? (unsigned)clock_pair(radio.hhmm + 3) : 0;
    radio.clock_adjust = radio.clock_digits = 0;
}

static void clock_menu_key(int key)
{
    struct nx_clock_config *draft = &radio.clock_draft;
    int row = radio.row;
    int choose = key == NX_RIGHT || key == NX_OK || key == NX_PLAY;
    int adjust = key == NX_UP ? 1 : key == NX_DOWN ? -1 : 0;
    if (key == NX_LEFT || key == NX_BACK) {
        if (radio.clock_adjust) radio.clock_adjust = 0;
        else cancel_current();
        return;
    }
    if (!draft->ntp && key >= NX_DIGIT_0 && key <= NX_DIGIT_9) {
        if (row != 1 && row != 2) return;
        unsigned *value = row == 1 ? &radio.clock_hour : &radio.clock_minute;
        unsigned digit = (unsigned)(key - NX_DIGIT_0);
        unsigned next = radio.clock_digits ? *value * 10 + digit : digit;
        if (next >= (row == 1 ? 24u : 60u)) {
            radio.message = NXL_INVALID;
            radio.clock_adjust = radio.clock_digits = 0;
            return;
        }
        *value = next;
        radio.clock_adjust = radio.clock_digits = !radio.clock_digits;
        if (!radio.clock_digits) ++radio.row;
        return;
    }
    radio.clock_digits = 0;
    if (radio.clock_adjust) {
        if (choose) radio.clock_adjust = 0;
        else if (adjust) {
            if (draft->ntp) {
                draft->offset += adjust * 15;
                if (draft->offset > 840) draft->offset = -720;
                if (draft->offset < -720) draft->offset = 840;
            } else if (row == 1) radio.clock_hour = (radio.clock_hour + 24 + adjust) % 24;
            else radio.clock_minute = (radio.clock_minute + 60 + adjust) % 60;
        }
    } else if (adjust) radio.row = move(row, draft->ntp ? 5 : 4, key);
    else if (choose) {
        if (!row) draft->ntp = !draft->ntp;
        else if (draft->ntp && row == 1) open_editor(NX_NTP_SERVER);
        else if (draft->ntp && row == 3) draft->dst = !draft->dst;
        else if (row == (draft->ntp ? 4 : 3)) {
            char time[6];
            format_time(time, radio.clock_hour, radio.clock_minute);
            if (nx_clock_configure(draft, time)) cancel_current();
            else radio.message = NXL_INVALID;
        } else radio.clock_adjust = 1;
    }
}

#include "alarm.inc"

static int preset_in_use(void)
{
    switch (radio.page) {
    case NX_EDIT:
    case NX_KEY_TEST:
    case NX_SAVER_MENU:
        return 1;
    case NX_CLOCK_MENU:
        return radio.clock_adjust || (!radio.clock_draft.ntp && (radio.row == 1 || radio.row == 2));
    case NX_TONE_MENU:
        return radio.tone_adjust;
    case NX_ALARM_EDIT:
        return radio.alarm_editing || radio.row == ALARM_HOUR || radio.row == ALARM_MINUTE ||
               radio.row == ALARM_DURATION;
    default:
        return 0;
    }
}

enum { TONE_PROFILE_ROW, TONE_BASS_ROW, TONE_TREBLE_ROW, TONE_ROWS };

static const struct {
    enum nx_label_id label;
    int bass, treble;
} tone_profiles[] = {
    {NXL_TONE_NORMAL, 0, 0},
    {NXL_TONE_TECHNO, 4, 2},
    {NXL_TONE_ROCK, 2, 3},
    {NXL_TONE_CLASSICAL, 0, 1}
};
enum { TONE_PROFILES = sizeof tone_profiles / sizeof tone_profiles[0] };

static int current_tone_profile(void)
{
    for (int i = 0; i < TONE_PROFILES; ++i)
        if (tone_profiles[i].bass == nx_bass() && tone_profiles[i].treble == nx_treble())
            return i;
    return -1;
}

static void tone_menu_key(int key)
{
    if (key == NX_LEFT || key == NX_BACK) {
        if (radio.tone_adjust) radio.tone_adjust = 0;
        else cancel_current();
    } else if (key == NX_RIGHT || key == NX_OK || key == NX_PLAY) {
        radio.tone_adjust = !radio.tone_adjust;
    } else if (key == NX_UP || key == NX_DOWN) {
        if (!radio.tone_adjust) {
            radio.row = move(radio.row, TONE_ROWS, key);
        } else if (radio.row == TONE_PROFILE_ROW) {
            int profile = current_tone_profile();
            if (profile < 0) profile = key == NX_DOWN ? 0 : TONE_PROFILES - 1;
            else profile = move(profile, TONE_PROFILES, key);
            (void)nx_set_tone(tone_profiles[profile].bass, tone_profiles[profile].treble);
        } else {
            int change = key == NX_UP ? 1 : -1;
            int bass = nx_bass(), treble = nx_treble();
            if (radio.row == TONE_BASS_ROW) bass += change;
            else treble += change;
            (void)nx_set_tone(bass, treble);
        }
    }
}

static void saver_menu_key(int key)
{
    int choose = key == NX_RIGHT || key == NX_OK;
    if (key == NX_LEFT || key == NX_BACK) {
        if (radio.saver_adjust) radio.saver_adjust = radio.saver_digits = 0;
        else cancel_current();
        return;
    }
    if (key == NX_PLAY || (choose && radio.row == SAVER_APPLY)) {
        nx_set_saver_seconds(radio.saver_draft_seconds);
        nx_set_saver_brightness(radio.saver_draft_brightness);
        cancel_current();
        return;
    }

    unsigned *value = radio.row == SAVER_DELAY ? &radio.saver_draft_seconds : &radio.saver_draft_brightness;
    unsigned limit = radio.row == SAVER_DELAY ? NX_SAVER_MAX_SECONDS : 100u;
    if (radio.row != SAVER_APPLY && key >= NX_DIGIT_0 && key <= NX_DIGIT_9) {
        unsigned next = (radio.saver_digits ? *value * 10 : 0) + (unsigned)(key - NX_DIGIT_0);
        if (next <= limit) {
            *value = next;
            radio.saver_digits = 1;
        } else radio.message = NXL_INVALID;
        return;
    }

    radio.saver_digits = 0;
    if (choose) radio.saver_adjust = !radio.saver_adjust;
    else if (key == NX_UP || key == NX_DOWN) {
        if (!radio.saver_adjust) radio.row = move(radio.row, SAVER_ITEMS, key);
        else {
            unsigned step = radio.row == SAVER_DELAY ? 1u : 10u;
            if (key == NX_UP) *value = *value > limit - step ? limit : *value + step;
            else *value = *value < step ? 0 : *value - step;
        }
    }
}

static void enter_standby(void)
{
    radio.alarm_active = 0;
    byte_clear(&radio.draft, sizeof radio.draft);
    byte_clear(radio.edit, sizeof radio.edit);
    stop();
    page(NX_STANDBY);
}

static void dismiss_alarm(void)
{
    int before = nx_backlight_level();
    nx_user_activity();
    radio.alarm_active = 0;
    stop();
    if (radio.page == NX_EDIT) editor_key(NX_HOME);
    if (radio.page != NX_CLOCK_INFO) open_clock_view();
    if (nx_backlight_level() != before) apply_brightness();
}

static void toggle_power(void)
{
    if (radio.page == NX_STANDBY) {
        if (valid_index(radio.active_station)) {
            radio.station = radio.active_station;
            page(NX_NOW_PLAYING);
        } else page(NX_MENU);
        return;
    }

    if (radio.alarm_active) {
        dismiss_alarm();
        return;
    }

    enter_standby();
}

void nx_key(int key)
{
    if (key < NX_UP || key >= NX_KEY_COUNT) return;
    nx_user_activity();
    radio.message = 0;
    int slot = preset_slot(key);
    if (slot) radio.preset_pressed |= preset_key_bit(key);
    if (key == NXK_POWER) {
        toggle_power();
        return;
    }
    if (radio.page == NX_STANDBY) return;
    if (radio.page == NX_EDIT) {
        if (key == NX_PLAYER_KEY || key == NX_STATIONS_KEY || key == NX_SETTINGS_KEY ||
            key == NX_FAVORITES_KEY || key == NX_INFO_KEY) {
            editor_key(NX_HOME);
        } else {
            editor_key(key);
            return;
        }
    }
    if (key == NX_HOME || key == NX_PLAYER_KEY || key == NX_STATIONS_KEY || key == NX_SETTINGS_KEY) {
        if (radio.page == NX_NETWORK_MENU || radio.page == NX_WLAN_SCAN || radio.page == NX_WLAN_AP_MENU)
            byte_clear(&radio.draft, sizeof radio.draft);
        int target = NX_MENU;
        if (key == NX_PLAYER_KEY) target = NX_NOW_PLAYING;
        else if (key == NX_STATIONS_KEY) target = NX_STATIONS;
        else if (key == NX_SETTINGS_KEY) target = NX_SETTINGS;
        page(target);
        return;
    }
    if (radio.page == NX_KEY_TEST && key != NX_BACK) {
        radio.last_key = key;
        radio.held = 0;
        ++radio.key_count;
        return;
    }
    if (key == NX_INFO_KEY) {
        if (radio.page == NX_CLOCK_INFO) cancel_current();
        else open_clock_view();
        return;
    }
    if (key == NX_FAVORITES_KEY) {
        page(NX_FAVORITES_VIEW);
        return;
    }
    if (key == NX_FAVORITE_TOGGLE || key == NX_FAVORITE_REMOVE) {
        if (radio.page == NX_FAVORITES_VIEW || radio.page == NX_STATIONS)
            nx_favorite_set(radio.station, key == NX_FAVORITE_TOGGLE && !nx_favorite(radio.station));
        return;
    }
    if (!preset_in_use()) {
        if (slot) {
            if (radio.arm_preset) {
                radio.arm_preset = 0;
                store_preset(slot, 0);
            } else {
                /* Recall on release, so a hold can store the current stream
                 * or toggle an alarm without first changing playback. */
                radio.preset_pending |= preset_key_bit(key);
            }
            return;
        }
        if (key == NX_PRESET_SAVE) {
            radio.arm_preset = 1;
            radio.message = NXL_SET_PRESET;
            return;
        }
    }
    radio.arm_preset = 0;
    radio.preset_pending = 0;
    if (radio.page == NX_CLOCK_MENU && key != NX_STOP && key != NX_MUTE &&
        key != NX_VOL_UP && key != NX_VOL_DOWN) {
        clock_menu_key(key);
        return;
    }
    if ((radio.page == NX_ALARMS || radio.page == NX_ALARM_EDIT) && key != NX_STOP &&
        key != NX_MUTE && key != NX_VOL_UP && key != NX_VOL_DOWN) {
        alarm_menu_key(key);
        return;
    }
    if (radio.page == NX_SAVER_MENU && key != NX_STOP && key != NX_MUTE &&
        key != NX_VOL_UP && key != NX_VOL_DOWN) {
        saver_menu_key(key);
        return;
    }
    if (radio.page == NX_TONE_MENU && key != NX_STOP && key != NX_MUTE &&
        key != NX_VOL_UP && key != NX_VOL_DOWN) {
        tone_menu_key(key);
        return;
    }
    if (key == NX_BACK || key == NX_LEFT) {
        cancel_current();
        return;
    }
    if (key == NX_MUTE || key == NX_VOL_UP || key == NX_VOL_DOWN) {
        volume_key(key);
        return;
    }
    if (key == NX_STOP) {
        stop();
        return;
    }
    if (key == NX_PLAY && radio.page != NX_NOW_PLAYING && radio.page != NX_CLOCK_INFO) key = NX_OK;

    int choose = key == NX_OK || key == NX_RIGHT;
    int vertical = key == NX_UP || key == NX_DOWN;
    switch (radio.page) {
    case NX_MENU:
        if (vertical) radio.row = move(radio.row, MAIN_ITEMS, key);
        else if (choose) page(main_items[radio.row].page);
        break;
    case NX_STATIONS:
        if (!radio.count) break;
        if (vertical || key == NX_PREVIOUS || key == NX_NEXT) {
            radio.station = move(radio.station, nx_station_count(),
                                 key == NX_DOWN || key == NX_NEXT ? NX_DOWN : NX_UP);
        } else if (choose) {
            play(radio.station);
        }
        break;
    case NX_FAVORITES_VIEW: {
        int count = nx_favorite_count();
        if (!count) break;
        if (vertical || key == NX_PREVIOUS || key == NX_NEXT) {
            int direction = key == NX_DOWN || key == NX_NEXT ? NX_DOWN : NX_UP;
            radio.station = nx_favorite_station(move(nx_favorite_selected(), count, direction));
        } else if (choose) play(radio.station);
        break;
    }
    case NX_NOW_PLAYING:
        if (key == NX_PREVIOUS || key == NX_NEXT) {
            int station = nx_active_station();
            if (station < 0) station = radio.station;
            play(move(station, nx_station_count(), key == NX_NEXT ? NX_DOWN : NX_UP));
        } else if (key == NX_PLAY && !active_playback()) {
            play(radio.station);
        }
        break;
    case NX_CLOCK_INFO:
        if (key == NX_PLAY && !active_playback()) {
            int station = valid_index(radio.active_station) ? radio.active_station : radio.station;
            play_keep_clock(station);
        }
        break;
    case NX_SETTINGS:
        if (vertical) radio.row = move(radio.row, SETTINGS_ITEMS, key);
        else if (choose) {
            int selected = settings_items[radio.row].page;
            if (selected == NX_NETWORK_MENU) {
                byte_copy(&radio.draft, &radio.config.net, sizeof radio.draft);
                radio.draft_requires_psk = 0;
            }
            if (selected == NX_KEY_TEST) {
                radio.key_count = 0;
                radio.last_key = radio.held = 0;
            }
            page(selected);
            if (selected == NX_CLOCK_MENU) clock_menu_open();
            if (selected == NX_SAVER_MENU) {
                radio.saver_draft_seconds = radio.saver_seconds;
                radio.saver_draft_brightness = radio.saver_brightness;
                radio.saver_adjust = radio.saver_digits = 0;
            }
            if (selected == NX_LANGUAGE_MENU) radio.row = radio.language;
        }
        break;
    case NX_LANGUAGE_MENU:
        if (vertical) radio.row = move(radio.row, NX_LANGUAGE_COUNT, key);
        else if (choose) {
            nx_set_language(radio.row);
            cancel_current();
        }
        break;
    case NX_NETWORK_MENU:
        network_key(key);
        break;
    case NX_WLAN_SCAN:
        wlan_scan_key(key);
        break;
    case NX_WLAN_AP_MENU:
        wlan_ap_key(key);
        break;
    case NX_BRIGHTNESS_MENU: {
        int step = nx_brightness_is_discrete() ? 50 : 10;
        if (key == NX_UP || key == NX_RIGHT) {
            int brightness = radio.brightness;
            nx_set_brightness(brightness > 100 - step ? 100 : brightness + step);
        } else if (key == NX_DOWN) {
            int brightness = radio.brightness;
            nx_set_brightness(brightness < step ? 0 : brightness - step);
        } else if (key == NX_OK) {
            page(NX_SETTINGS);
        }
        break;
    }
    case NX_UPDATE_MENU:
        if (choose && radio.network == NX_NET_UP) {
            queue(UPDATE_SLOT, NX_OPEN_UPDATE, 0);
            radio.message = NXL_BROWSER;
        }
        break;
    case NX_ABOUT:
        if (choose) cancel_current();
        break;
    }
}

void nx_key_long(int key)
{
    if (key == NXK_POWER) return;
    if (key >= NX_UP && key < NX_KEY_COUNT) nx_user_activity();
    if (radio.page == NX_KEY_TEST && key >= NX_UP && key < NX_KEY_COUNT) {
        radio.last_key = key;
        radio.held = 1;
        ++radio.key_count;
        return;
    }
    int slot = preset_slot(key);
    if (!slot || preset_in_use() || radio.page == NX_STANDBY) return;
    unsigned bit = preset_key_bit(key);
    if ((radio.preset_pressed & bit) && !(radio.preset_pending & bit)) return;
    radio.preset_pending &= ~bit;
    radio.arm_preset = 0;
    if (radio.page == NX_ALARMS && slot <= NX_ALARM_COUNT) {
        radio.row = slot - 1;
        if (!nx_alarm_toggle((unsigned)slot)) radio.message = NXL_UNASSIGNED;
    } else store_preset(slot, 1);
}

static void text_at(int row, int column, const char *text)
{
    while (column < NX_COLUMNS && *text) radio.lines[row][column++] = *text++;
}

static void number_at(int row, int column, unsigned value)
{
    char digits[11];
    int i = sizeof digits - 1;
    digits[i] = '\0';
    do {
        unsigned next = value / 10u;
        digits[--i] = (char)('0' + value - next * 10u);
        value = next;
    } while (value);
    text_at(row, column, digits + i);
}

static int list_start(int selection)
{
    return selection >= LIST_ROWS ? selection - LIST_ROWS + 1 : 0;
}

static void selection(int row, int selected, const char *name)
{
    if (selected) radio.lines[row][0] = '>';
    text_at(row, 2, name);
}

static void render_tone_row(int row, int selected, enum nx_label_id label)
{
    selection(row, selected, nx_label(label));
    if (selected && radio.tone_adjust) radio.lines[row][0] = '*';
}

static void render_tone_control(int row, int selected, enum nx_label_id label, int value)
{
    render_tone_row(row, selected, label);
    if (value) radio.lines[row][14] = value < 0 ? '-' : '+';
    number_at(row, 15, (unsigned)(value < 0 ? -value : value));
    text_at(row, 16, " dB");
}

static void lan_status(int row)
{
    static const enum nx_label_id labels[] = {NXL_NO_IP, NXL_CONNECTING, NXL_NONE, NXL_ERROR};
    text_at(row, 0, radio.config.net.mode == NX_LAN ? "LAN: " : nx_label(NXL_WLAN_STATUS));
    text_at(row, radio.config.net.mode == NX_LAN ? 5 : 6,
            radio.network == NX_NET_UP ? radio.ip : nx_label(labels[radio.network]));
}

static void player_status(int row)
{
    static const enum nx_label_id labels[] = {
        NXL_STOPPED, NXL_CONNECTING, NXL_PLAYING, NXL_STREAM_ERROR, NXL_AUDIO_ERROR
    };
    text_at(row, 0, nx_label(labels[radio.playing]));
}

static const char *field_label(int field)
{
    static const enum nx_label_id fields[] = {
        NXL_NONE, NXL_SSID, NXL_PSK, NXL_IP, NXL_MASK, NXL_GATEWAY, NXL_DNS, NXL_NTP_SERVER
    };
    return nx_label(fields[field]);
}

static void render_network(void)
{
    int fields[NETWORK_FIELDS];
    int count = network_fields(fields);
    int current = radio.row < count ? radio.row : count - 1;
    int start = list_start(current);
    text_at(0, 0, nx_label(NXL_NETWORK));
    for (int i = start; i < count && i < start + LIST_ROWS; ++i) {
        int row = i - start + 1;
        switch (fields[i]) {
        case SCAN_ROW:
            selection(row, i == current, nx_label(NXL_SCAN));
            break;
        case AP_ROW:
            selection(row, i == current, nx_label(NXL_AP_LIST));
            break;
        case MODE_ROW:
            selection(row, i == current, nx_label(radio.draft.mode == NX_LAN ? NXL_MODE_LAN : NXL_MODE_WLAN));
            break;
        case DHCP_ROW:
            selection(row, i == current, radio.draft.dhcp ? "IP: DHCP" : nx_label(NXL_STATIC_IP));
            break;
        case APPLY_ROW:
            selection(row, i == current, nx_label(!wlan_menu() ? NXL_APPLY :
                      radio.wlan == WLAN_SCAN_ONLY ? NXL_STAGE : NXL_CONNECT));
            break;
        default:
            selection(row, i == current, field_label(fields[i]));
            break;
        }
    }
    if (wlan_menu() && radio.draft.ssid[0] && (radio.config.net.mode != NX_WLAN ||
               !same_text(radio.draft.ssid, radio.config.net.ssid))) {
        text_at(6, 0, radio.draft.ssid);
    } else if (wlan_menu() && radio.wlan == WLAN_SCAN_ONLY) {
        text_at(6, 0, nx_label(NXL_SCAN_LAN));
    } else {
        lan_status(6);
    }
    text_at(7, 0, nx_label(NXL_SELECT_BACK));
}

static void render_wlan_scan(void)
{
    text_at(0, 0, nx_label(NXL_SCAN_LIST));
    if (radio.scan.request) {
        text_at(6, 0, nx_label(NXL_SCANNING));
        text_at(7, 0, nx_label(NXL_BACK));
        return;
    }
    int start = list_start(radio.row);
    for (int i = start; i <= radio.scan.count && i < start + LIST_ROWS; ++i) {
        const char *label = i == radio.scan.count ? nx_label(NXL_RESCAN) : radio.scan.networks[i].ssid;
        selection(i - start + 1, i == radio.row, label);
    }
    if (radio.scan.failure) text_at(6, 0, nx_label(radio.scan.failure));
    else if (!radio.scan.count) text_at(6, 0, nx_label(NXL_NONE_FOUND));
    else if (radio.row < radio.scan.count)
        text_at(6, 0, nx_label(radio.scan.networks[radio.row].secured ? NXL_SECURED : NXL_OPEN_NETWORK));
    text_at(7, 0, nx_label(NXL_SELECT_BACK));
}

static void render_wlan_access_points(void)
{
    text_at(0, 0, nx_label(NXL_AP_LIST));
    if (radio.ap.request) {
        text_at(2, 0, nx_label(radio.ap.operation == NX_SELECT_WLAN_AP ? NXL_CONNECTING : NXL_SCANNING));
        text_at(3, 0, nx_label(NXL_AP_BRIEF));
        text_at(7, 0, nx_label(NXL_AP_CANCEL));
        return;
    }

    static const char hex[] = "0123456789ABCDEF";
    int count = radio.ap.count;
    int start = list_start(radio.row);
    for (int i = start; i < count && i < start + LIST_ROWS; ++i) {
        const struct nx_wlan_access_point *entry = &radio.ap.entries[i];
        char line[] = " 00 00:00:00:00:00:00";
        if (i == radio.row) line[0] = '>';
        else if (entry->current) line[0] = '*';
        line[1] = '0' + entry->channel / 10;
        line[2] = '0' + entry->channel % 10;
        for (unsigned j = 0; j < sizeof entry->bssid; ++j) {
            line[4 + 3 * j] = hex[entry->bssid[j] >> 4];
            line[5 + 3 * j] = hex[entry->bssid[j] & 15];
        }
        text_at(i - start + 1, 0, line);
    }
    int available = wlan_ap_available();
    if (available && count < start + LIST_ROWS)
        selection(count - start + 1, radio.row == count, nx_label(count ? NXL_RESCAN : NXL_AP_SCAN));
    enum nx_label_id notice = radio.ap.notice;
    if (!notice && radio.row < count)
        notice = radio.ap.entries[radio.row].current ? NXL_AP_CURRENT : NXL_AP_CHANNEL;
    text_at(6, 0, nx_label(notice));
    text_at(7, 0, nx_label(available ? NXL_SELECT_BACK : NXL_BACK));
}

static void render_editor(int local)
{
    unsigned n = length(radio.edit);
    int start = radio.caret >= EDIT_COLUMNS ? radio.caret - EDIT_COLUMNS + 1 : 0;
    int mask = radio.editing == NX_PSK && !(local && radio.show_new_key);
    text_at(0, 0, field_label(radio.editing));
    for (unsigned i = (unsigned)start; i < n && i - (unsigned)start < EDIT_COLUMNS; ++i)
        radio.lines[2][i - (unsigned)start] = mask ? '*' : radio.edit[i];
    radio.lines[3][radio.caret - start] = '^';
    if (radio.editing == NX_SSID || radio.editing == NX_PSK || radio.editing == NX_NTP_SERVER) {
        text_at(5, 0, radio.uppercase ? "2 ABC  3 DEF  1 .?!" : "2 abc  3 def  1 .?!");
        text_at(6, 0, nx_label(radio.replace_secret ? NXL_REPLACE_KEY :
              radio.uppercase ? NXL_LOWER : NXL_UPPER));
    } else {
        text_at(5, 0, nx_label(NXL_NUMERIC));
        text_at(6, 0, nx_label(NXL_POSITION));
    }
    text_at(7, 0, nx_label(NXL_CONFIRM));
}

static void render_key(void)
{
    static const enum nx_label_id keys[] = {
        NXL_PRESS, NXL_UP, NXL_DOWN, NXL_LEFT, NXL_RIGHT, NXL_OK, NXL_BACK_KEY,
        NXL_HOME, NXL_PLAY, NXL_STOP, NXL_LOUDER, NXL_QUIETER, NXL_PREVIOUS, NXL_NEXT,
        [NX_MUTE] = NXL_MUTED, [NX_PRESET_SAVE] = NXL_SAVE,
        [NX_STATIONS_KEY] = NXL_RADIO, [NX_SETTINGS_KEY] = NXL_SETTINGS,
        [NX_FAVORITES_KEY] = NXL_KEY_FAVORITES, [NX_FAVORITE_TOGGLE] = NXL_KEY_LIKE,
        [NX_FAVORITE_REMOVE] = NXL_KEY_DISLIKE, [NX_INFO_KEY] = NXL_CLOCK,
        [NX_PLAYER_KEY] = NXL_PLAYBACK
    };
    int key = radio.last_key;
    int digit = key >= NX_DIGIT_0 && key <= NX_DIGIT_9;
    const char *name = nx_label(digit ? NXL_DIGIT :
                               key >= NX_PRESET_1 && key <= NX_PRESET_5 ? NXL_PRESET : keys[key]);
    text_at(2, 0, name);
    if (digit) number_at(2, length(name), (unsigned)(key - NX_DIGIT_0));
    if (key >= NX_PRESET_1 && key <= NX_PRESET_5)
        number_at(2, length(name), (unsigned)(key - NX_PRESET_1 + 1));
    if (key) text_at(3, 0, nx_label(radio.held == 2 ? NXL_RELEASE : radio.held ? NXL_HOLD : NXL_TAP));
    const char *events = nx_label(NXL_EVENTS);
    text_at(4, 0, events);
    number_at(4, length(events), radio.key_count);
}

static void render_clock(void)
{
    const struct nx_clock_config *draft = &radio.clock_draft;
    text_at(0, 0, nx_label(NXL_CLOCK));
    selection(1, radio.row == 0, nx_label(draft->ntp ? NXL_AUTO_NTP : NXL_MANUAL));
    if (draft->ntp) {
        selection(2, radio.row == 1, nx_label(NXL_NTP_SERVER));
        selection(3, radio.row == 2, "UTC");
        unsigned offset = (unsigned)(draft->offset < 0 ? -draft->offset : draft->offset);
        char zone[6];
        format_time(zone, offset / 60, offset % 60);
        text_at(3, 6, draft->offset < 0 ? "-" : "+");
        text_at(3, 7, zone);
        selection(4, radio.row == 3, nx_label(draft->dst ? NXL_DST_ON : NXL_DST_OFF));
    } else {
        char time[6];
        format_time(time, radio.clock_hour, radio.clock_minute);
        selection(2, radio.row == 1, nx_label(NXL_HOUR));
        selection(3, radio.row == 2, nx_label(NXL_MINUTE));
        time[2] = 0;
        text_at(2, 11, time);
        text_at(3, 11, time + 3);
    }
    int apply = draft->ntp ? 5 : 4;
    selection(apply, radio.row == apply - 1, nx_label(NXL_APPLY));
    if (!radio.clock_adjust) text_at(6, 0, draft->ntp && radio.row == 1 ? draft->server : radio.hhmm);
    text_at(7, 0, nx_label(radio.clock_adjust ? NXL_CLOCK_ADJUST : NXL_SELECT_BACK));
    if (radio.clock_adjust) radio.lines[radio.row + 1][0] = '*';
}

unsigned nx_clock_alarm_line(char *out, unsigned capacity, unsigned slot)
{
    unsigned used = 0;
    int heading = slot == 0;
    if (!out || !capacity) return NX_ALARM_COUNT;
    const char *label = nx_label(NXL_ALARM);
    unsigned label_length = length(label);
    const char *suffix = nx_language() == NX_LANG_DE ? " Uhr" : "";
    unsigned suffix_length = length(suffix);
    for (; slot < NX_ALARM_COUNT; ++slot) {
        const struct nx_alarm *alarm = &radio.alarms[slot];
        if (!alarm->enabled || !valid_alarm_source(alarm->station, radio.count)) continue;
        char digits[6];
        format_time(digits, alarm->minute / 60, alarm->minute % 60);
        const char *time = digits + (digits[0] == '0');
        unsigned time_length = length(time);
        unsigned need = (used != 0) + (heading ? label_length + 2 : 0) + 4 + time_length + suffix_length;
        if (need >= capacity - used) break;
        if (used) out[used++] = ' ';
        if (heading) {
            byte_copy(out + used, label, label_length);
            used += label_length;
            out[used++] = ':';
            out[used++] = ' ';
        }
        out[used++] = '(';
        out[used++] = (char)('1' + slot);
        out[used++] = ')';
        out[used++] = ' ';
        byte_copy(out + used, time, time_length);
        used += time_length;
        byte_copy(out + used, suffix, suffix_length);
        used += suffix_length;
        heading = 0;
    }
    out[used] = '\0';
    return slot;
}

static void render_clock_info(void)
{
    text_at(0, 0, nx_label(NXL_CLOCK));
    text_at(3, 0, nx_clock_time());
    static const int alarm_rows[] = {1, 2, 4, 5, 6};
    unsigned slot = 0;
    for (unsigned i = 0; i < sizeof alarm_rows / sizeof alarm_rows[0] && slot < NX_ALARM_COUNT; ++i) {
        char line[NX_COLUMNS + 1];
        slot = nx_clock_alarm_line(line, sizeof line, slot);
        text_at(alarm_rows[i], 0, line);
    }
    int station = nx_active_station();
    int status = nx_player_status();
    radio.lines[7][0] = status == NX_PLAYING ? '>' : status == NX_STOPPED ? '#' : '!';
    if (station >= 0 || nx_alarm_tone_active()) {
        const char *name = nx_alarm_tone_active() ? nx_label(NXL_WAKE_TONE) : nx_station_name(station);
        for (int i = 0; i < 14 && name[i]; ++i) radio.lines[7][i + 2] = name[i];
    }
    unsigned value = nx_muted() ? 0u : nx_volume_percent();
    int column = value >= 100 ? 17 : value >= 10 ? 18 : 19;
    number_at(7, column, value);
    radio.lines[7][20] = '%';
}

static void render_alarms(void)
{
    text_at(0, 0, nx_label(NXL_ALARMS));
    for (unsigned i = 0; i < NX_ALARM_COUNT; ++i) {
        const struct nx_alarm *alarm = &radio.alarms[i];
        char time[6];
        format_time(time, alarm->minute / 60, alarm->minute % 60);
        selection((int)i + 1, (unsigned)radio.row == i, "");
        number_at((int)i + 1, 2, i + 1);
        text_at((int)i + 1, 5, valid_alarm_source(alarm->station, radio.count) ? time : "--:--");
        text_at((int)i + 1, 12, nx_label(alarm->enabled ? NXL_ALARM_ON : NXL_OFF));
    }
    text_at(7, 0, nx_label(NXL_ALARM_HOLD));
}

static void render_alarm_edit(void)
{
    static const enum nx_label_id labels[] = {
        NXL_ALARM, NXL_HOUR, NXL_MINUTE, NXL_ALARM_SOURCE, NXL_ALARM_GAIN, NXL_BRIGHTNESS,
        NXL_ALARM_DURATION
    };
    struct nx_alarm value = alarm_edit_profile();
    if (value.station == -1) value.station = alarm_default_source();
    const struct nx_alarm *draft = &value;
    const char *title = nx_label(NXL_ALARM);
    text_at(0, 0, title);
    number_at(0, (int)length(title) + 1, radio.alarm_index + 1);
    int start = list_start(radio.row);
    if (start > ALARM_ITEMS - LIST_ROWS) start = ALARM_ITEMS - LIST_ROWS;
    for (int i = start; i < start + LIST_ROWS; ++i) {
        int row = i - start + 1;
        selection(row, i == radio.row, nx_label(labels[i]));
        if (i == radio.row && radio.alarm_editing) radio.lines[row][0] = '*';
        switch (i) {
        case ALARM_ENABLE: text_at(row, 13, nx_label(draft->enabled ? NXL_ALARM_ON : NXL_OFF)); break;
        case ALARM_HOUR: number_at(row, 15, draft->minute / 60); break;
        case ALARM_MINUTE: number_at(row, 15, draft->minute % 60); break;
        case ALARM_STATION:
            if (draft->station >= 0) number_at(row, 15, (unsigned)draft->station + 1);
            else if (draft->station == NX_ALARM_TONE_STATION) text_at(row, 10, nx_label(NXL_WAKE_TONE));
            break;
        case ALARM_VOLUME:
        case ALARM_BRIGHTNESS:
            number_at(row, 16, i == ALARM_VOLUME ? draft->volume : draft->brightness);
            text_at(row, 20, "%");
            break;
        case ALARM_DURATION:
            if (draft->duration) {
                number_at(row, 13, draft->duration);
                text_at(row, 18, "min");
            } else text_at(row, 10, nx_label(NXL_ALARM_UNLIMITED));
            break;
        }
    }
    if (radio.row == ALARM_STATION && draft->station >= 0)
        text_at(6, 0, nx_station_name(draft->station));
    text_at(7, 0, nx_label(radio.alarm_editing ? NXL_CLOCK_ADJUST : NXL_SELECT_BACK));
}

static void render(int local)
{
    for (int row = 0; row < NX_ROWS; ++row) {
        for (int col = 0; col < NX_COLUMNS; ++col) radio.lines[row][col] = ' ';
        radio.lines[row][NX_COLUMNS] = '\0';
    }
    if (radio.page == NX_STANDBY) return;
    switch (radio.page) {
    case NX_MENU:
        text_at(0, 0, "openNoxon");
        for (int i = 0; i < MAIN_ITEMS; ++i) selection(i + 1, radio.row == i, nx_label(main_items[i].label));
        text_at(7, 0, nx_label(NXL_OPEN));
        break;
    case NX_STATIONS:
    case NX_FAVORITES_VIEW: {
        int favorites = radio.page == NX_FAVORITES_VIEW;
        int count = favorites ? nx_favorite_count() : radio.count;
        int start = list_start(favorites ? nx_favorite_selected() : radio.station);
        text_at(0, 0, nx_label(favorites ? NXL_KEY_FAVORITES : NXL_STATIONS));
        if (!count) {
            text_at(3, 0, nx_label(favorites ? NXL_NO_FAVORITES : NXL_EMPTY_LIST));
            text_at(7, 0, nx_label(NXL_BACK));
            break;
        }
        for (int i = start; i < count && i < start + LIST_ROWS; ++i) {
            int row = i - start + 1;
            int station = favorites ? nx_favorite_station(i) : i;
            int marked = nx_favorite(station);
            if (station == radio.station) radio.lines[row][0] = '>';
            if (marked) radio.lines[row][2] = '*';
            text_at(row, marked ? 4 : 2, nx_station_name(station));
            if (station == radio.active_station && active_playback()) radio.lines[row][NX_COLUMNS-1] = '*';
        }
        player_status(6);
        text_at(7, 0, nx_label(NXL_START_MENU));
        break;
    }
    case NX_CLOCK_INFO:
        render_clock_info();
        break;
    case NX_NOW_PLAYING: {
        int station = active_playback() && radio.active_station >= 0
            ? radio.active_station : radio.station;
        text_at(0, 0, nx_label(NXL_PLAYBACK));
        text_at(1, 0, nx_alarm_tone_active() ? nx_label(NXL_WAKE_TONE) :
                 nx_station_count() ? nx_station_name(station) : nx_label(NXL_EMPTY_LIST));
        player_status(2);
        if (radio.muted) text_at(3, 0, nx_label(NXL_MUTED));
        else {
            const char *level = nx_label(NXL_LEVEL);
            text_at(3, 0, level);
            number_at(3, length(level), (unsigned)-radio.volume);
            text_at(3, length(level) + 2, " dB");
        }
        unsigned bars = (unsigned)(radio.volume + 60) / 3u;
        for (unsigned i = 0; i < 15; ++i)
            radio.lines[4][i] = i < bars && !radio.muted ? '#' : '-';
        if (active_playback() && !nx_alarm_tone_active()) {
            const char *label = nx_label(NXL_BUFFER);
            unsigned col = length(label);
            unsigned level = nx_stream_buffer_level();
            text_at(5, 0, label);
            radio.lines[5][col++] = '[';
            for (unsigned i = 0; i < NX_BUFFER_LEVEL_MAX; ++i)
                radio.lines[5][col++] = i < level ? '#' : '-';
            radio.lines[5][col] = ']';
        }
        lan_status(6);
        text_at(7, 0, nx_label(NXL_PLAY_STOP));
        break;
    }
    case NX_SETTINGS:
        text_at(0, 0, nx_label(NXL_SETTINGS));
        for (int i = nx_settings_first(); i < SETTINGS_ITEMS && i < nx_settings_first() + LIST_ROWS; ++i)
            selection(i - nx_settings_first() + 1, i == radio.row, nx_label(settings_items[i].label));
        text_at(7, 0, nx_label(NXL_OPEN_MENU));
        break;
    case NX_CLOCK_MENU:
        render_clock();
        break;
    case NX_TONE_MENU: {
        int profile = current_tone_profile();
        text_at(0, 0, nx_label(NXL_SOUND));
        render_tone_row(2, radio.row == TONE_PROFILE_ROW, NXL_TONE_PROFILE);
        text_at(2, 10, nx_label(profile < 0 ? NXL_TONE_CUSTOM : tone_profiles[profile].label));
        render_tone_control(3, radio.row == TONE_BASS_ROW, NXL_BASS, nx_bass());
        render_tone_control(4, radio.row == TONE_TREBLE_ROW, NXL_TREBLE, nx_treble());
        text_at(7, 0, nx_label(radio.tone_adjust ? NXL_CLOCK_ADJUST : NXL_SELECT_BACK));
        break;
    }
    case NX_SAVER_MENU:
        text_at(0, 0, nx_label(NXL_SAVER));
        selection(2, radio.row == SAVER_DELAY, nx_label(NXL_SAVER_DELAY));
        number_at(2, 14, radio.saver_draft_seconds);
        text_at(2, 19, "s");
        selection(4, radio.row == SAVER_LIGHT, nx_label(NXL_BRIGHTNESS));
        number_at(4, 14, radio.saver_draft_brightness);
        text_at(4, 19, "%");
        selection(5, radio.row == SAVER_APPLY, nx_label(NXL_APPLY));
        if (radio.saver_adjust) radio.lines[radio.row == SAVER_DELAY ? 2 : 4][0] = '*';
        text_at(6, 0, nx_label(NXL_SAVER_OFF));
        text_at(7, 0, nx_label(radio.saver_adjust ? NXL_CLOCK_ADJUST : NXL_SELECT_BACK));
        break;
    case NX_ABOUT: {
        const char *author = nx_label(NXL_AUTHOR);
        text_at(0, 0, nx_label(NXL_ABOUT));
        text_at(1, 0, NX_FIRMWARE_VERSION);
        text_at(2, 0, author);
        text_at(2, length(author) + 1, NX_FIRMWARE_AUTHOR);
        text_at(3, 0, *NX_FIRMWARE_BUILD ? NX_FIRMWARE_BUILD : nx_label(NXL_DEV_BUILD));
        if (radio.lines[3][10] == 'T') radio.lines[3][10] = ' ';
        text_at(4, 0, NX_PROJECT_HOST);
        text_at(5, 0, NX_PROJECT_PATH);
        text_at(7, 0, nx_label(NXL_BACK));
        break;
    }
    case NX_ALARMS:
        render_alarms();
        break;
    case NX_ALARM_EDIT:
        render_alarm_edit();
        break;
    case NX_LANGUAGE_MENU:
        text_at(0, 0, nx_label(NXL_LANGUAGE));
        for (int i = 0; i < NX_LANGUAGE_COUNT; ++i) {
            selection(i + 1, i == radio.row, languages[i]);
            if (i == radio.language) radio.lines[i + 1][NX_COLUMNS - 1] = '*';
        }
        text_at(7, 0, nx_label(NXL_SELECT_BACK));
        break;
    case NX_NETWORK_MENU:
        render_network();
        break;
    case NX_WLAN_SCAN:
        render_wlan_scan();
        break;
    case NX_WLAN_AP_MENU:
        render_wlan_access_points();
        break;
    case NX_EDIT:
        render_editor(local);
        break;
    case NX_BRIGHTNESS_MENU:
        text_at(0, 0, nx_label(NXL_DISPLAY));
        if (nx_brightness_is_discrete()) {
            static const enum nx_label_id labels[] = {NXL_OFF, NXL_DIM, NXL_BRIGHT};
            text_at(2, 0, nx_label(labels[radio.brightness / 50]));
        } else {
            number_at(2, 0, (unsigned)radio.brightness);
            text_at(2, radio.brightness == 100 ? 3 : radio.brightness ? 2 : 1, " %");
        }
        for (int i = 0; i < 10; ++i)
            radio.lines[3][i] = (i + 1) * 10 <= radio.brightness ? '#' : '-';
        text_at(6, 0, "^/v ");
        text_at(6, 4, nx_label(NXL_BRIGHTNESS));
        text_at(7, 0, nx_label(NXL_OK_BACK));
        break;
    case NX_KEY_TEST:
        text_at(0, 0, nx_label(NXL_KEY_TEST));
        render_key();
        text_at(7, 0, nx_label(NXL_EXIT));
        break;
    case NX_UPDATE_MENU:
        text_at(0, 0, nx_label(NXL_FIRMWARE));
        lan_status(2);
        if (radio.network == NX_NET_UP) {
            text_at(4, 0, nx_label(NXL_IN_BROWSER));
            text_at(5, 0, radio.ip);
            text_at(7, 0, nx_label(NXL_MAINTENANCE));
        } else {
            text_at(4, 0, nx_label(NXL_NEED_LINK));
            text_at(7, 0, nx_label(NXL_BACK));
        }
        break;
    }
    if (radio.message) {
        for (int i = 0; i < NX_COLUMNS; ++i) radio.lines[6][i] = ' ';
        text_at(6, 0, nx_notice());
    }
}

const char *nx_line(int row)
{
    if (row < 0 || row >= NX_ROWS) return "";
    render(0);
    return radio.lines[row];
}

const char *nx_local_line(int row)
{
    if (row < 0 || row >= NX_ROWS) return "";
    render(1);
    return radio.lines[row];
}

static void render_lines(const char *rows[NX_ROWS], int local)
{
    render(local);
    for (int i = 0; i < NX_ROWS; ++i) rows[i] = radio.lines[i];
}

void nx_lines(const char *rows[NX_ROWS])
{
    render_lines(rows, 0);
}

void nx_local_lines(const char *rows[NX_ROWS])
{
    render_lines(rows, 1);
}

void nx_key_up(int key)
{
    if (key == NXK_POWER) return;
    if (key >= NX_UP && key < NX_KEY_COUNT) nx_user_activity();
    int slot = preset_slot(key);
    if (slot) {
        unsigned bit = preset_key_bit(key);
        int recall = (radio.preset_pending & bit) != 0;
        radio.preset_pressed &= ~bit;
        radio.preset_pending &= ~bit;
        if (recall && !nx_preset_play(slot)) radio.message = NXL_UNASSIGNED;
    }
    if (radio.page == NX_KEY_TEST && key >= NX_UP && key < NX_KEY_COUNT) {
        radio.last_key = key;
        radio.held = 2;
        ++radio.key_count;
    }
}

static uint32_t checksum(const unsigned char *data, unsigned size)
{
    /* Two four-bit steps per byte keep the first status read after a
     * station edit short. Same reflected CRC-32 (0xedb88320) as NXCF. */
    static const uint32_t nibble[16] = {
        0x00000000u, 0x1db71064u, 0x3b6e20c8u, 0x26d930acu,
        0x76dc4190u, 0x6b6b51f4u, 0x4db26158u, 0x5005713cu,
        0xedb88320u, 0xf00f9344u, 0xd6d6a3e8u, 0xcb61b38cu,
        0x9b64c2b0u, 0x86d3d2d4u, 0xa00ae278u, 0xbdbdf21cu
    };
    uint32_t crc = UINT32_MAX;
    for (unsigned i = 0; i < size; ++i) {
        crc ^= data[i];
        crc = (crc >> 4) ^ nibble[crc & 15u];
        crc = (crc >> 4) ^ nibble[crc & 15u];
    }
    return crc ^ UINT32_MAX;
}

/* Detect stale list indices across multiple browsers and reboots. All used
 * rows have zero-filled tails. No network settings enter this checksum. */
unsigned nx_station_revision(void)
{
    if (!radio.station_revision_valid) {
        radio.station_revision = checksum((const unsigned char *)radio.list,
                                          radio.count * sizeof radio.list[0]);
        radio.station_revision_valid = 1;
    }
    return radio.station_revision;
}

static void put32(unsigned char *dest, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i)
        dest[i] = (unsigned char)(value >> (i * 8));
}

static uint32_t get32(const unsigned char *data)
{
    uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i)
        value |= (uint32_t)data[i] << (i * 8);
    return value;
}

enum {
    V2_COUNT = 176,
    V2_LAN_DHCP = 177,
    V2_LAN_IPV4 = 178,
    V2_STATIONS = 194,
    STATION_RECORD_BYTES = 225,
    V2_SEED = V2_STATIONS + V2_CUSTOM_STATIONS * STATION_RECORD_BYTES,
    V3_SEED = 194,
    V3_LANGUAGE = V3_SEED + NX_WLAN_SEED_BYTES,
    V3_SUNSHINE = V3_LANGUAGE + 1,
    V3_STATIONS = V3_SUNSHINE + 1,
    V4_CLOCK_BYTES = 4 + sizeof radio.clock.server,
    V5_MQTT_HOST = 3,
    V5_MQTT_USERNAME = V5_MQTT_HOST + sizeof radio.mqtt.host,
    V5_MQTT_PASSWORD = V5_MQTT_USERNAME + sizeof radio.mqtt.username,
    V5_MQTT_BYTES = V5_MQTT_PASSWORD + sizeof radio.mqtt.password,
    ALARM_RECORD_BYTES = 6,
    V6_MORE = NX_MQTT_V6_BYTES + 2 + NX_ALARM_COUNT * ALARM_RECORD_BYTES,
    V7_EXTRA_PRESETS = NX_PRESET_COUNT - STORED_PRESETS_V1,
    V7_MORE = V7_EXTRA_PRESETS + NX_SAVER_BYTES,
    V7_HEADER_BYTES = V3_STATIONS + V4_CLOCK_BYTES + V5_MQTT_BYTES + V6_MORE + V7_MORE,
    V7_ALARM_DURATIONS = V7_MORE + 1,
    V7_ALARM_TONES = V7_ALARM_DURATIONS + NX_ALARM_COUNT * 2,
    V7_ALARM_TONES_ENABLED = V7_ALARM_TONES + 1,
    V7_TONE_CONTROL = V7_ALARM_TONES_ENABLED + 1,
    V7_PADDING_BYTES = V7_TONE_CONTROL + 1 - V7_MORE,
    SHORT_RECORD = 2048
};

_Static_assert(V2_SEED + NX_WLAN_SEED_BYTES <= SHORT_RECORD - 4, "V2 snapshot overlaps CRC");
/* Preserve the on-flash V7 size and fit the optional settings in its padding. */
_Static_assert(V7_HEADER_BYTES + NX_STATION_LIMIT * STATION_RECORD_BYTES + V7_PADDING_BYTES <=
               NX_SNAPSHOT_BYTES - 4 &&
               (SHORT_RECORD - 4 - V7_HEADER_BYTES) % STATION_RECORD_BYTES >= V7_PADDING_BYTES,
               "V7 snapshot must leave the optional settings before the CRC");

static void encode_config(unsigned char *record, unsigned version, int stations_available)
{
    const struct config *src = &radio.config;
    const struct network *net = stored_network();
    byte_copy(record, "NXCF", 4);
    record[4] = (unsigned char)version;
    record[5] = (unsigned char)net->mode;
    record[6] = (unsigned char)net->dhcp;
    record[7] = (unsigned char)src->brightness;
    record[8] = (unsigned char)-src->volume;
    for (int i = 0; i < STORED_PRESETS_V1; ++i)
        record[9 + i] = src->preset[i] < stations_available ? (unsigned char)(src->preset[i] + 1) : 0;
    byte_copy(record + 14, net->ssid, sizeof net->ssid);
    byte_copy(record + 47, net->psk, sizeof net->psk);
    byte_copy(record + 112, net->ip, sizeof net->ip);
    byte_copy(record + 128, net->netmask, sizeof net->netmask);
    byte_copy(record + 144, net->gateway, sizeof net->gateway);
    byte_copy(record + 160, net->dns, sizeof net->dns);
}

int nx_config_export(void *output, unsigned capacity)
{
    if (!output || capacity < NX_SETTINGS_BYTES) return 0;
    unsigned char *record = output;
    byte_clear(record, NX_SETTINGS_BYTES);
    encode_config(record, 1, STATION_COUNT);
    record[176] = (unsigned char)radio.language;
    put32(record + 188, checksum(record, 188));
    return NX_SETTINGS_BYTES;
}

static int decode_config(struct config *next, const unsigned char *record, int stations_available)
{
    if (record[0] != 'N' || record[1] != 'X' || record[2] != 'C' || record[3] != 'F' ||
        record[7] > 100 || record[8] < 15 || record[8] > 60) return 0;
    next->net.mode = record[5];
    next->net.dhcp = record[6];
    next->brightness = brightness_level(record[7]);
    next->volume = -(int)record[8];
    next->bass = next->treble = 0;
    for (int i = 0; i < STORED_PRESETS_V1; ++i) {
        if (record[9 + i] > stations_available) return 0;
        next->preset[i] = (int)record[9 + i] - 1;
    }
    for (int i = STORED_PRESETS_V1; i < NX_PRESET_COUNT; ++i)
        next->preset[i] = -1;
    return copy_text(next->net.ssid, sizeof next->net.ssid, (const char *)record + 14) &&
        copy_text(next->net.psk, sizeof next->net.psk, (const char *)record + 47) &&
        copy_text(next->net.ip, sizeof next->net.ip, (const char *)record + 112) &&
        copy_text(next->net.netmask, sizeof next->net.netmask, (const char *)record + 128) &&
        copy_text(next->net.gateway, sizeof next->net.gateway, (const char *)record + 144) &&
        copy_text(next->net.dns, sizeof next->net.dns, (const char *)record + 160) &&
        valid_network(&next->net) && (next->net.mode != NX_WLAN || wlan_allowed());
}

static void restore_config(const struct config *next)
{
    int tone_changed = next->bass != radio.config.bass || next->treble != radio.config.treble;
    byte_clear(&radio.previous_wlan, sizeof radio.previous_wlan);
    byte_copy(&radio.config, next, sizeof *next);
    if (next->net.mode == NX_LAN) remember_lan(&next->net);
    radio.muted = 0;
    radio.volume = next->volume;
    radio.brightness = next->brightness;
    apply_volume();
    if (tone_changed) apply_tone();
    apply_brightness();
    request_network();
}

int nx_config_import(const void *input, unsigned size)
{
    if (!input || size != NX_SETTINGS_BYTES || active_playback()) return 0;
    const unsigned char *record = input;
    if (record[4] != 1 || get32(record + 188) != checksum(record, 188)) return 0;
    struct config next;
    int ok = decode_config(&next, record, STATION_COUNT);
    if (ok) {
        radio.language = record[176] < NX_LANGUAGE_COUNT ? record[176] : NX_LANG_DE;
        use_mqtt_config(&default_mqtt);
        factory_stations();
        if (!valid_index(radio.station)) radio.station = 0;
        restore_config(&next);
    }
    byte_clear(&next, sizeof next);
    return ok;
}

static void format_address(char text[16], uint32_t address)
{
    if (address) {
        for (unsigned i = 0; i < 4; ++i) {
            unsigned octet = (address >> (24u - 8u * i)) & 255u;
            if (octet >= 100) *text++ = (char)('0' + octet / 100);
            if (octet >= 10) *text++ = (char)('0' + octet / 10 % 10);
            *text++ = (char)('0' + octet % 10);
            if (i != 3) *text++ = '.';
        }
    }
    *text = 0;
}

/* Keep fitting lists in a single 2 KiB slot. On erased NOR, untouched
 * padding costs no program cycles. V2 stored only additions to the factory list. */
static unsigned snapshot_size(unsigned count, unsigned version)
{
    unsigned size = V3_STATIONS + count * STATION_RECORD_BYTES + 4;
    if (version >= 4) size += V4_CLOCK_BYTES;
    if (version >= 5) size += V5_MQTT_BYTES;
    if (version >= 6) size += V6_MORE;
    if (version >= 7) size += V7_MORE;
    return size <= SHORT_RECORD ? SHORT_RECORD : NX_SNAPSHOT_BYTES;
}

int nx_config_snapshot(void *output, unsigned capacity)
{
    /* A default broker and clock keep the old layout. Snapshots contain
     * saved controls and profiles. MQTT wake levels stay in the runtime. */
    int custom_clock = !radio.clock.ntp || radio.clock.offset != default_clock.offset ||
        radio.clock.dst != default_clock.dst || !same_text(radio.clock.server, default_clock.server);
    unsigned version = 3;
    if (!mqtt_config_same(&radio.mqtt, &default_mqtt)) version = 5;
    else if (custom_clock) version = 4;
    if (mqtt_v6_needed() || nx_favorites()) version = 6;
    for (unsigned i = 0; i < NX_ALARM_COUNT; ++i) {
        if (radio.alarms[i].duration || radio.alarms[i].station == NX_ALARM_TONE_STATION) version = 7;
        else if (version < 6 && !same_alarm(&radio.alarms[i], &default_alarm)) version = 6;
    }
    if (saver_configured()) version = 7;
    if (nx_bass() || nx_treble()) version = 7;
    for (int i = STORED_PRESETS_V1; i < NX_PRESET_COUNT; ++i)
        if (radio.config.preset[i] >= 0) version = 7;
    unsigned size = snapshot_size((unsigned)radio.count, version);
    if (!output || capacity < size) return 0;
    unsigned char *record = output;
    for (unsigned i = 0; i < size; ++i) record[i] = 0xff;
    encode_config(record, version, radio.count);
    record[V2_COUNT] = (unsigned char)radio.count;
    record[V2_LAN_DHCP] = (unsigned char)radio.lan.dhcp;
    for (unsigned i = 0; i < 4; ++i) {
        uint32_t address = 0;
        (void)ipv4(radio.lan.ipv4[i], &address);
        put32(record + V2_LAN_IPV4 + i * 4, address);
    }
    byte_copy(record + V3_SEED, radio.wlan_seed, sizeof radio.wlan_seed);
    record[V3_LANGUAGE] = (unsigned char)radio.language;
    record[V3_SUNSHINE] = (unsigned char)(radio.sunshine + 1);
    unsigned char *clock = record + V3_STATIONS + (unsigned)radio.count * STATION_RECORD_BYTES;
    if (version >= 4) {
        clock[0] = (unsigned char)(radio.clock.ntp | (radio.clock.dst << 1));
        clock[1] = (unsigned char)((radio.clock.offset + 720) / 15);
        clock[2] = radio.clock.ntp ? 0 : (unsigned char)(radio.clock_seconds / 3600);
        clock[3] = radio.clock.ntp ? 0 : (unsigned char)(radio.clock_seconds / 60 % 60);
        byte_copy(clock + 4, radio.clock.server, length(radio.clock.server) + 1);
    }
    if (version >= 5) {
        unsigned char *mqtt = clock + V4_CLOCK_BYTES;
        mqtt[0] = (unsigned char)radio.mqtt.enabled;
        mqtt[1] = (unsigned char)radio.mqtt.port;
        mqtt[2] = (unsigned char)(radio.mqtt.port >> 8);
        byte_copy(mqtt + V5_MQTT_HOST, radio.mqtt.host, length(radio.mqtt.host) + 1);
        byte_copy(mqtt + V5_MQTT_USERNAME, radio.mqtt.username, length(radio.mqtt.username) + 1);
        byte_copy(mqtt + V5_MQTT_PASSWORD, radio.mqtt.password, length(radio.mqtt.password) + 1);
    }
    if (version >= 6) {
        unsigned char *more = clock + V4_CLOCK_BYTES + V5_MQTT_BYTES;
        mqtt_v6_encode(more);
        more += NX_MQTT_V6_BYTES;
        more[0] = (unsigned char)nx_favorites();
        more[1] = (unsigned char)(nx_favorites() >> 8);
        for (unsigned i = 0; i < NX_ALARM_COUNT; ++i) {
            unsigned char *data = more + 2 + i * ALARM_RECORD_BYTES;
            const struct nx_alarm *alarm = &radio.alarms[i];
            int tone = alarm->station == NX_ALARM_TONE_STATION;
            data[0] = (unsigned char)alarm->minute;
            data[1] = (unsigned char)(alarm->minute >> 8);
            /* Older firmware can read the entire snapshot with this alarm disabled. */
            data[2] = tone ? 0 : (unsigned char)(alarm->station + 1);
            data[3] = (unsigned char)alarm->volume;
            data[4] = (unsigned char)alarm->brightness;
            data[5] = tone ? 0 : (unsigned char)alarm->enabled;
        }
    }
    if (version >= 7) {
        unsigned char *more = clock + V4_CLOCK_BYTES + V5_MQTT_BYTES + V6_MORE;
        for (int i = 0; i < V7_EXTRA_PRESETS; ++i)
            more[i] = (unsigned char)(radio.config.preset[STORED_PRESETS_V1 + i] + 1);
        saver_encode(more + V7_EXTRA_PRESETS);
        if (radio.saver_brightness != NX_SAVER_DEFAULT_BRIGHTNESS)
            more[V7_MORE] = (unsigned char)radio.saver_brightness;
        unsigned tones = 0, enabled = 0;
        for (unsigned i = 0; i < NX_ALARM_COUNT; ++i) {
            const struct nx_alarm *alarm = &radio.alarms[i];
            unsigned duration = alarm->duration;
            if (duration) {
                more[V7_ALARM_DURATIONS + 2 * i] = (unsigned char)duration;
                more[V7_ALARM_DURATIONS + 2 * i + 1] = (unsigned char)(duration >> 8);
            }
            if (alarm->station == NX_ALARM_TONE_STATION) {
                tones |= 1u << i;
                if (alarm->enabled) enabled |= 1u << i;
            }
        }
        if (tones) {
            more[V7_ALARM_TONES] = (unsigned char)tones;
            more[V7_ALARM_TONES_ENABLED] = (unsigned char)enabled;
        }
        if (nx_bass() || nx_treble()) {
            /* Each nibble stores a dB value biased by six. Erased padding keeps neutral. */
            more[V7_TONE_CONTROL] = (unsigned char)(((nx_bass() + NX_TONE_LIMIT_DB) << 4) |
                                                   (nx_treble() + NX_TONE_LIMIT_DB));
        }
    }
    for (int i = 0; i < radio.count; ++i) {
        unsigned char *entry = record + V3_STATIONS + (unsigned)i * STATION_RECORD_BYTES;
        const struct nx_station_entry *station = &radio.list[i];
        byte_copy(entry, station->name, length(station->name) + 1);
        byte_copy(entry + sizeof station->name, station->url, length(station->url) + 1);
    }
    put32(record + size - 4, checksum(record, size - 4));
    return (int)size;
}

int nx_config_restore(const void *input, unsigned size)
{
    if (size == NX_SETTINGS_BYTES) return nx_config_import(input, size);
    if (!input || (size != SHORT_RECORD && size != NX_SNAPSHOT_BYTES) || active_playback()) return 0;
    const unsigned char *record = input;
    unsigned count = record[V2_COUNT];
    unsigned version = record[4];
    int legacy = version == 2;
    if (legacy) {
        if (count > V2_CUSTOM_STATIONS || size != SHORT_RECORD) return 0;
    } else if (version < 3 || version > 7 || count > NX_STATION_LIMIT || size != snapshot_size(count, version) ||
               record[V3_LANGUAGE] >= NX_LANGUAGE_COUNT || record[V3_SUNSHINE] > count) return 0;
    if (get32(record + size - 4) != checksum(record, size - 4)) return 0;
    struct nx_clock_config clock = default_clock;
    unsigned local_seconds = 0;
    const unsigned char *fields = record + V3_STATIONS + count * STATION_RECORD_BYTES;
    if (version >= 4) {
        clock.ntp = fields[0] & 1;
        clock.dst = fields[0] >> 1;
        clock.offset = (int)fields[1] * 15 - 720;
        if (fields[2] >= 24 || fields[3] >= 60 ||
            !copy_text(clock.server, sizeof clock.server, (const char *)fields + 4) ||
            !clock_config_valid(&clock)) return 0;
        local_seconds = fields[2] * 3600u + fields[3] * 60u;
    }

    struct network lan = {.mode = NX_LAN, .dhcp = record[V2_LAN_DHCP]};
    char *addresses[] = {lan.ip, lan.netmask, lan.gateway, lan.dns};
    for (unsigned i = 0; i < 4; ++i)
        format_address(addresses[i], get32(record + V2_LAN_IPV4 + i * 4));

    /* Validate one row at a time. At boot the input snapshot already takes
     * 4 KiB of stack. Do not allocate a second complete list beside it. */
    struct nx_station_entry entry;
    const char *rows = (const char *)record + (legacy ? V2_STATIONS : V3_STATIONS);
    int sunshine = legacy ? -1 : (int)record[V3_SUNSHINE] - 1;
    for (unsigned i = 0; i < count; ++i) {
        const char *name = rows + i * STATION_RECORD_BYTES;
        if (!make_station(&entry, name, name + sizeof entry.name)) return 0;
        if ((int)i == sunshine && !same_text(entry.url, sunshine_url)) return 0;
    }
    struct config next;
    int total = (int)count + (legacy ? STATION_COUNT : 0);
    int ok = valid_network(&lan) && decode_config(&next, record, total);
    struct nx_mqtt_config mqtt = default_mqtt;
    if (ok && version >= 5) {
        const unsigned char *data = fields + V4_CLOCK_BYTES;
        mqtt.enabled = data[0];
        mqtt.port = data[1] | (unsigned)data[2] << 8;
        ok = copy_text(mqtt.host, sizeof mqtt.host, (const char *)data + V5_MQTT_HOST) &&
            copy_text(mqtt.username, sizeof mqtt.username, (const char *)data + V5_MQTT_USERNAME) &&
            copy_text(mqtt.password, sizeof mqtt.password, (const char *)data + V5_MQTT_PASSWORD) &&
            mqtt_config_valid(&mqtt);
    }
    struct nx_alarm alarms[NX_ALARM_COUNT];
    for (unsigned i = 0; i < NX_ALARM_COUNT; ++i) alarms[i] = default_alarm;
    unsigned favorites = 0;
    unsigned saver_seconds = 0;
    unsigned saver_brightness = NX_SAVER_DEFAULT_BRIGHTNESS;
    if (ok && version >= 6) {
        const unsigned char *more = fields + V4_CLOCK_BYTES + V5_MQTT_BYTES;
        ok = mqtt_v6_decode(&mqtt, more);
        more += NX_MQTT_V6_BYTES;
        favorites = more[0] | (unsigned)more[1] << 8;
        if (favorites >> total) ok = 0;
        for (unsigned i = 0; i < NX_ALARM_COUNT; ++i) {
            const unsigned char *data = more + 2 + i * ALARM_RECORD_BYTES;
            alarms[i] = (struct nx_alarm){
                .minute = data[0] | (unsigned)data[1] << 8, .station = (int)data[2] - 1,
                .volume = data[3], .brightness = data[4], .enabled = data[5],
            };
            if (!alarm_valid(&alarms[i], total)) ok = 0;
        }
    }
    if (ok && version >= 7) {
        const unsigned char *more = fields + V4_CLOCK_BYTES + V5_MQTT_BYTES + V6_MORE;
        for (int i = 0; i < V7_EXTRA_PRESETS; ++i) {
            if (more[i] > total) ok = 0;
            next.preset[STORED_PRESETS_V1 + i] = (int)more[i] - 1;
        }
        if (!saver_decode(&saver_seconds, more + V7_EXTRA_PRESETS)) ok = 0;
        /* Older V7 snapshots left this optional byte erased. */
        if (more[V7_MORE] != 0xff) {
            saver_brightness = more[V7_MORE];
            if (saver_brightness > 100) ok = 0;
        }
        for (unsigned i = 0; i < NX_ALARM_COUNT; ++i) {
            const unsigned char *data = more + V7_ALARM_DURATIONS + 2 * i;
            unsigned duration = data[0] | (unsigned)data[1] << 8;
            if (duration == UINT16_MAX) continue; /* Unused padding in older V7 snapshots. */
            if (duration > NX_ALARM_MAX_DURATION_MINUTES) ok = 0;
            alarms[i].duration = duration;
        }
        unsigned tones = more[V7_ALARM_TONES];
        if (tones != 0xff) {
            unsigned enabled = more[V7_ALARM_TONES_ENABLED];
            if (tones >> NX_ALARM_COUNT || (enabled & ~tones)) ok = 0;
            for (unsigned i = 0; i < NX_ALARM_COUNT; ++i) {
                unsigned flag = 1u << i;
                if (!(tones & flag)) continue;
                if (alarms[i].station != -1 || alarms[i].enabled) ok = 0;
                alarms[i].station = NX_ALARM_TONE_STATION;
                alarms[i].enabled = (enabled & flag) != 0;
            }
        }
        unsigned tone = more[V7_TONE_CONTROL];
        if (tone != 0xff) {
            next.bass = (int)(tone >> 4) - NX_TONE_LIMIT_DB;
            next.treble = (int)(tone & 15u) - NX_TONE_LIMIT_DB;
            if (next.bass > NX_TONE_LIMIT_DB || next.treble > NX_TONE_LIMIT_DB) ok = 0;
        }
    }
    if (ok) {
        if (legacy) factory_stations();
        else radio.sunshine = sunshine;
        for (unsigned i = 0; i < count; ++i) {
            const char *name = rows + i * STATION_RECORD_BYTES;
            make_station(&radio.list[(legacy ? STATION_COUNT : 0) + i], name, name + sizeof entry.name);
        }
        radio.count = total;
        nx_restore_favorites(favorites);
        byte_copy(radio.alarms, alarms, sizeof alarms);
        radio.alarm_date = radio.alarm_fired = 0;
        radio.station_revision_valid = 0;
        radio.language = legacy ? NX_LANG_DE : record[V3_LANGUAGE];
        radio.clock = clock;
        use_mqtt_config(&mqtt);
        radio.clock_seconds = local_seconds;
        radio.clock_valid = !clock.ntp;
        radio.clock_ms = radio.input_ms;
        clock_format();
        byte_copy(radio.wlan_seed, record + (legacy ? V2_SEED : V3_SEED), sizeof radio.wlan_seed);
        if (!valid_index(radio.station)) radio.station = 0;
        radio.active_station = -1;
        saver_restore(saver_seconds, saver_brightness);
        remember_lan(&lan);
        restore_config(&next);
    }
    byte_clear(&next, sizeof next);
    byte_clear(&mqtt, sizeof mqtt);
    return ok;
}
