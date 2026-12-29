#ifndef NOXON_UI_H
#define NOXON_UI_H

#include <stdint.h>

/* The radio core runs in one event loop. Drain actions after input or a
 * platform result. The driver reports completions in this same event loop. */
enum nx_keycode {
    NX_UP = 1, NX_DOWN, NX_LEFT, NX_RIGHT, NX_OK, NX_BACK, NX_HOME,
    NX_PLAY, NX_STOP, NX_VOL_UP, NX_VOL_DOWN, NX_PREVIOUS, NX_NEXT,
    NX_PRESET_1, NX_PRESET_2, NX_PRESET_3, NX_PRESET_4, NX_PRESET_5,
    NX_MUTE, NX_PRESET_SAVE,
    NX_DIGIT_0, NX_DIGIT_1, NX_DIGIT_2, NX_DIGIT_3, NX_DIGIT_4,
    NX_DIGIT_5, NX_DIGIT_6, NX_DIGIT_7, NX_DIGIT_8, NX_DIGIT_9,
    NX_STATIONS_KEY, NX_SETTINGS_KEY, NX_FAVORITES_KEY, NX_FAVORITE_TOGGLE,
    NX_FAVORITE_REMOVE, NX_INFO_KEY, NX_PLAYER_KEY, NXK_POWER, NX_KEY_COUNT
};
enum nx_action {
    NX_NONE, NX_OPEN_STREAM, NX_STOP_STREAM, NX_SET_VOLUME, NX_SET_BRIGHTNESS,
    NX_APPLY_NETWORK, NX_SAVE, NX_OPEN_UPDATE, NX_SCAN_WLAN, NX_OPEN_TONE, NX_SET_TONE,
    NX_SCAN_WLAN_APS, NX_SELECT_WLAN_AP
};
enum nx_page {
    NX_MENU, NX_STATIONS, NX_NOW_PLAYING, NX_SETTINGS, NX_NETWORK_MENU,
    NX_BRIGHTNESS_MENU, NX_KEY_TEST, NX_UPDATE_MENU, NX_EDIT,
    NX_WLAN_SCAN = 10, /* Keep page IDs stable for the simulator and diagnostic clients. */
    NX_LANGUAGE_MENU, NX_CLOCK_MENU, NX_FAVORITES_VIEW, NX_CLOCK_INFO,
    NX_ALARMS, NX_ALARM_EDIT, NX_ABOUT, NX_SAVER_MENU = 18, NX_STANDBY, NX_TONE_MENU,
    NX_WLAN_AP_MENU
};
enum nx_language_id { NX_LANG_DE, NX_LANG_EN, NX_LANG_ES, NX_LANG_FR, NX_LANGUAGE_COUNT };
enum nx_network_mode { NX_LAN, NX_WLAN };
enum { NX_BUFFER_LEVEL_MAX = 4 };
enum nx_network_state { NX_NET_DOWN, NX_NET_CONNECTING, NX_NET_UP, NX_NET_ERROR };
enum nx_scan_state { NX_SCAN_IDLE, NX_SCAN_RUNNING, NX_SCAN_COMPLETE, NX_SCAN_FAILED };
enum nx_player_state { NX_STOPPED, NX_OPENING, NX_PLAYING, NX_PLAY_ERROR, NX_OUTPUT_ERROR };
enum nx_text_field { NX_SSID = 1, NX_PSK, NX_IP, NX_NETMASK, NX_GATEWAY, NX_DNS, NX_NTP_SERVER };
struct nx_clock_config {
    char server[64];
    int ntp, offset, dst;
};
int nx_settings_first(void);
int nx_settings_item(int index);
const struct nx_clock_config *nx_clock_config(void);
const char *nx_clock_time(void);
int nx_clock_synced(void);
/* Seconds since the Unix epoch after a successful NTP update. */
int nx_clock_utc(uint32_t *unix_time);
int nx_clock_configure(const struct nx_clock_config *config, const char *time);
int nx_clock_sync(unsigned unix_time);
enum { NX_ALARM_COUNT = 5, NX_ALARM_MAX_DURATION_MINUTES = 1440, NX_ALARM_TONE_STATION = -2 };
struct nx_alarm {
    int station, enabled; /* Station index, -1 if unassigned, or NX_ALARM_TONE_STATION. */
    unsigned minute, volume, brightness, duration; /* Duration in minutes, 0 for unlimited. */
};
const struct nx_alarm *nx_alarm_at(unsigned slot);
/* Format whole, enabled alarm entries. Start at slot index 0 and pass
 * the return value for a continuation line. NX_ALARM_COUNT ends the list. */
unsigned nx_clock_alarm_line(char *out, unsigned capacity, unsigned slot);
int nx_alarm_configure(unsigned slot, const struct nx_alarm *alarm);
int nx_alarm_toggle(unsigned slot);
int nx_alarm_tone_active(void);
int nx_alarm_stream_request(unsigned request);

enum { NX_MQTT_DEFAULT_PORT = 1883, NX_MQTT_BASE_BYTES = 63 };
struct nx_mqtt_config {
    char host[64], username[33], password[65];
    unsigned port;
    int enabled;
    char base_topic[NX_MQTT_BASE_BYTES];
    int discovery;
};
/* Includes the broker secret. Consumers must omit it from status and logs. */
const struct nx_mqtt_config *nx_mqtt_config(void);
unsigned nx_mqtt_revision(void);
/* Port zero selects the default. Returns 1 on success. */
int nx_mqtt_configure(const struct nx_mqtt_config *config);
enum nx_mqtt_action { NX_MQTT_SET, NX_MQTT_PLAY, NX_MQTT_STOP };
enum nx_mqtt_control_result { NX_MQTT_OK, NX_MQTT_INVALID, NX_MQTT_EMPTY_PRESET };
/* The wake scene uses presets 1–9. -1 leaves an optional field untouched.
 * The scene only changes runtime values, with light and gain applied before Play. */
enum nx_mqtt_control_result nx_mqtt_control(enum nx_mqtt_action action, int preset,
                                           int volume_percent, int brightness, int muted);
enum { NX_ROWS = 8, NX_COLUMNS = 21, NX_SETTINGS_BYTES = 192 };
enum { NX_SNAPSHOT_BYTES = 4096, NX_WLAN_SEED_BYTES = 32 };
enum { NX_WLAN_SCAN_MAX = 16, NX_WLAN_AP_MAX = 16 };

struct nx_wlan_network {
    char ssid[33];
    int secured;
};

struct nx_wlan_access_point {
    uint8_t bssid[6];
    uint8_t channel, current;
};

enum nx_wlan_ap_status {
    NX_WLAN_AP_LIST, NX_WLAN_AP_STOP_FIRST, NX_WLAN_AP_FAILED,
    NX_WLAN_AP_CONNECTED, NX_WLAN_AP_RESTORED
};

void nx_init(void);
/* Enable WLAN in the network menu after initialization and settings load.
 * Set available only if the driver can process NX_APPLY_NETWORK requests. */
void nx_enable_wlan_assistant(int available);
/* Enable passive scan and profile staging while LAN remains active. */
void nx_enable_wlan_scan_only(void);
/* Expose manual access point selection for the connected WLAN profile. */
void nx_enable_wlan_ap_selection(int available);
/* Select the NOXON board's three fixed backlight levels after settings load. */
void nx_use_discrete_brightness(void);
void nx_use_fine_brightness(void);
/* Supply a monotonic millisecond counter before input and while editing.
 * Returns nonzero when an idle display needs a redraw. */
int nx_input_time(unsigned now_ms);
enum { NX_SAVER_MAX_SECONDS = 3600 };
unsigned nx_saver_seconds(void);
int nx_set_saver_seconds(unsigned seconds);
unsigned nx_saver_brightness(void);
int nx_set_saver_brightness(unsigned percent);
void nx_user_activity(void);
int nx_edit_field(void);
/* A preset press starts a gesture. Hold stores it, release recalls a tap. */
void nx_key(int key);
void nx_key_long(int key);
void nx_key_up(int key);
const char *nx_line(int row);
/* Single-render views. Consume all rows before the next UI render. */
void nx_lines(const char *rows[NX_ROWS]);
/* Local LCD only. Shows the WLAN key when the editor opened with an empty field. */
const char *nx_local_line(int row);
void nx_local_lines(const char *rows[NX_ROWS]);
int nx_page(void);
int nx_language(void);
int nx_set_language(int language);
int nx_selected(void);
/* Graphics view: the playing/opening station, or -1, and any brief notice
 * replacing the normal status line. Neither accessor exposes edit data. */
int nx_active_station(void);
const char *nx_notice(void);
int nx_wlan_scan_count(void);
int nx_wlan_scan_selected(void);
const struct nx_wlan_network *nx_wlan_scan_entry(int index);
int nx_wlan_scan_available(void);
int nx_wlan_scan_status(void);
int nx_wlan_start_scan(void);
int nx_wlan_scan_pending(unsigned request);

int nx_poll(void);
int nx_action_value(void);
unsigned nx_action_id(void);
const char *nx_action_url(void);
void nx_network_result(int state, const char *ip);
void nx_network_result_for(unsigned request, int state, const char *ip);
/* Complete NX_SCAN_WLAN with up to NX_WLAN_SCAN_MAX entries. The UI copies
 * supported SSIDs and ignores results for a scan the user has left. */
void nx_wlan_scan_result(unsigned request, int success, const struct nx_wlan_network *networks,
                         unsigned count);
/* The hardware scanner cannot borrow the radio during playback or a WLAN link. */
void nx_wlan_scan_busy(unsigned request, int playing);
/* A pending request ends when the user leaves the access point page. A scan
 * result is supplied only after rejoining the prior WLAN connection. */
int nx_wlan_ap_pending(unsigned request);
void nx_wlan_ap_result(unsigned request, enum nx_wlan_ap_status status,
                       const struct nx_wlan_access_point *aps, unsigned count);
/* Copy the selected access point before leaving the UI action callback. */
const struct nx_wlan_access_point *nx_wlan_ap_target(unsigned request);
void nx_player_result(int state);
void nx_player_result_for(unsigned request, int state);
int nx_network_mode(void);
/* Volatile fill level supplied by the playback backend. */
unsigned nx_stream_buffer_level(void);
int nx_stream_buffer_update(unsigned level);
int nx_dhcp(void);
int nx_network_status(void);
int nx_player_status(void);
unsigned nx_player_request(void);
const char *nx_current_ip(void);
int nx_brightness(void);
/* Effective level sent to the display after standby or saver dimming. */
int nx_backlight_level(void);
int nx_set_brightness(int value);
int nx_brightness_is_discrete(void);
int nx_volume(void);
unsigned nx_volume_percent(void);
int nx_muted(void);
int nx_set_volume(int value);
enum { NX_TONE_LIMIT_DB = 6 };
int nx_bass(void);
int nx_treble(void);
int nx_set_tone(int bass, int treble);
int nx_set_mute(int muted);
int nx_play_station(int station);
void nx_stop_station(void);
enum { NX_STATION_LIMIT = 14 };
struct nx_station_entry { char name[33], url[192]; };
const char *nx_station_saved_url(int index);
unsigned nx_station_revision(void);
int nx_station_edit(int index, const char *name, const char *url);
int nx_station_delete(int index);
int nx_station_move(int from, int to);
unsigned nx_favorites(void);
int nx_favorite(int station);
int nx_favorite_set(int station, int enabled);
int nx_favorite_count(void);
int nx_favorite_station(int position);
int nx_favorite_selected(void);
void nx_restore_favorites(unsigned mask);
/* Replace the complete list in one operation after validating every entry. */
int nx_station_import(const struct nx_station_entry *entries, unsigned count);
int nx_station_add(const char *name, const char *url);
enum { NX_PRESET_COUNT = 9 };
int nx_preset_station(int slot);
int nx_preset_assign(int slot, int station);
int nx_preset_play(int slot);
int nx_wlan_ready(void);
int nx_wlan_profile(const char *ssid, const char *psk, int apply);
/* Retry the previous working WLAN once after an unsuccessful switch.
 * Returns 1 if NX_APPLY_NETWORK was queued, otherwise 0. */
int nx_wlan_restore_previous(void);
void nx_wlan_fallback_to_lan(void);
/* Private settings and radio driver interface. Never serialize the seed in a UI response. */
int nx_wlan_get_seed(unsigned char output[NX_WLAN_SEED_BYTES]);
int nx_wlan_set_seed(const unsigned char seed[NX_WLAN_SEED_BYTES]);
void nx_wlan_clear_seed(void);

/* psk == NULL preserves the current secret for the same SSID.
 * A different SSID with NULL, or an empty string, clears it.
 * The general read API never exposes it. nx_wifi_key is for the driver. */
int nx_apply_network(int mode, int dhcp, const char *ssid, const char *psk,
                     const char *ip, const char *gateway, const char *netmask,
                     const char *dns);
int nx_check_network(int mode, int dhcp, const char *ssid, const char *psk,
                     const char *ip, const char *gateway, const char *netmask,
                     const char *dns);
const char *nx_config_text(int field);
int nx_lan_dhcp(void);
const char *nx_lan_text(int field);
const char *nx_wifi_key(void);
int nx_station_count(void);
const char *nx_station_name(int station);
const char *nx_station_url(int station);

/* Export/import the entire settings record, including the WLAN secret.
 * Call import during startup. The caller owns persistence and access to
 * the record. The checksum detects accidental corruption only. */
int nx_config_export(void *output, unsigned capacity);
int nx_config_import(const void *input, unsigned size);
/* Returns the actual stored length (2048 or 4096), zero on error. */
int nx_config_snapshot(void *output, unsigned capacity);
int nx_config_restore(const void *input, unsigned size);

#endif
