#include "lcd_view.h"
#include "../ui/noxon_ui.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct {
    uint8_t before[16], frame[NX_LCD_BYTES], after[16];
} screen;
static int calls;

static bool pixel(unsigned x, unsigned y)
{
    return (screen.frame[(y >> 3) * NX_LCD_WIDTH + x] & (1u << (y & 7))) != 0;
}

static const char *tracked_line(int row)
{
    /* A service opportunity for every row, even the six custom stations. */
    assert(row == calls);
    ++calls;
    return nx_line(row);
}

static void check_guards(void)
{
    for (unsigned i = 0; i < sizeof screen.before; ++i)
        assert(screen.before[i] == 0xa5 && screen.after[i] == 0xa5);
}

static void draw_time(int page, const char *hhmm)
{
    assert(nx_page() == page);
    calls = 0;
    if (hhmm) nx_lcd_draw_ui_time(screen.frame, tracked_line, hhmm);
    else nx_lcd_draw_ui(screen.frame, tracked_line);
    assert(calls == NX_ROWS);
    check_guards();
    if (page != NX_CLOCK_INFO)
        for (unsigned x = 0; x < NX_LCD_WIDTH; ++x) assert(pixel(x, 11));
}

static void draw(int page)
{
    draw_time(page, NULL);
}

static void check_text(unsigned x, unsigned top, const char *value)
{
    static const uint8_t glyphs[][5] = {
#include "font5x8.inc"
    };
    for (; *value; ++value, x += 6) {
        assert(x + 5 <= NX_LCD_WIDTH);
        for (unsigned i = 0; i < 5; ++i)
            for (unsigned y = 0; y < 8; ++y)
                assert(pixel(x + i, top + y) == ((glyphs[*value - ' '][i] >> y) & 1));
    }
}

static void check_footer_text(unsigned x, const char *value)
{
    check_text(x, 55, value);
}

static void player_footer(void)
{
    check_footer_text(98, "--:--");
    const char *invalid[] = {"", "1:30", "24:00", "12:60", "00:00:00", "18-35"};
    for (unsigned i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
        draw_time(NX_NOW_PLAYING, invalid[i]);
        check_footer_text(98, "--:--");
    }
    int saved = nx_volume();
    for (int db = -60; db <= -15; ++db) {
        assert(nx_set_volume(db));
        draw_time(NX_NOW_PLAYING, "23:59");
        assert(strstr(nx_line(3), " dB"));
        char level[5];
        int percent = (int)((db + 60) * 100.0 / 45 + 0.5);
        int chars = snprintf(level, sizeof level, "%d%%", percent);
        assert(chars >= 2 && chars <= 4);
        check_footer_text(12 + (4 - chars) * 3, level);
        check_footer_text(98, "23:59");
        for (unsigned y = 55; y < 62; ++y) {
            assert(!pixel(10, y) && !pixel(11, y) && !pixel(35, y) && !pixel(36, y));
            assert(!pixel(96, y) && !pixel(97, y) && !pixel(127, y));
        }
        for (int i = 0; i < 15; ++i) {
            assert(pixel(37 + 4*i, 56) == (i < (db + 60) / 3));
            assert(pixel(37 + 4*i, 58));
        }
    }
    assert(nx_set_volume(saved));
}

static unsigned ink(unsigned y)
{
    unsigned n = 0;
    for (unsigned x = 0; x < NX_LCD_WIDTH; ++x) n += pixel(x, y);
    return n;
}

static void settings(int item)
{
    nx_key(NX_HOME);
    nx_key(NX_UP);
    nx_key(NX_OK);
    for (int i = 0; i < item; ++i) nx_key(NX_DOWN);
    draw(NX_SETTINGS);
    int first = nx_settings_first();
    assert(first == (item >= 5 ? item - 4 : 0));
    assert(pixel(2, 14 + 8 * (item - first)));
    if (first) assert(pixel(124, 16));
    if (first < 2) assert(pixel(124, 50) == (item != first + 4));
    assert(!strstr(nx_line(5), "WiFi") && ink(54) == NX_LCD_WIDTH && ink(56));
    nx_key(NX_OK);
}

static void stations_and_audio(void)
{
    draw(NX_MENU);
    assert(pixel(2, 15) && !pixel(2, 27));
    assert(pixel(94, 4) && !pixel(95, 4) && pixel(95, 7)); /* Empty tank before playback. */
    assert(nx_stream_buffer_update(3));
    draw(NX_MENU);
    assert(!pixel(95, 3) && pixel(95, 4) && pixel(95, 6));
    assert(nx_stream_buffer_update(0));
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    nx_key(NX_UP);
    draw(NX_STATIONS);
    assert(nx_selected() == 5 && pixel(1, 54) && !pixel(1, 14));
    nx_key(NX_DOWN);
    draw(NX_STATIONS);
    assert(nx_selected() == 0 && !pixel(1, 54) && pixel(1, 14));
    nx_key(NX_UP);
    nx_key(NX_PRESET_SAVE);
    draw(NX_STATIONS);
    assert(nx_notice() && !pixel(125, 1));
    nx_key(NX_PLAY);
    while (nx_poll()) {}
    nx_player_result(NX_PLAYING);
    draw(NX_NOW_PLAYING);
    assert(!nx_notice() && nx_active_station() == 5);
    assert(ink(17) && ink(28) && pixel(2, 37) && pixel(37, 56));
    assert(!pixel(9, 57));
    player_footer();
    nx_key(NX_MUTE);
    draw_time(NX_NOW_PLAYING, "00:00");
    assert(pixel(9, 57) && !pixel(37, 56));
    check_footer_text(18, "0%");
    check_footer_text(98, "00:00");
    nx_key(NX_PRESET_SAVE);
    draw(NX_NOW_PLAYING);
    assert(nx_notice() && ink(38) < 126);
    nx_key(NX_BACK);
    nx_key(NX_UP);
    draw(NX_STATIONS);
    assert(nx_selected() == 4 && pixel(117, 54));
    nx_key(NX_STOP);
    draw(NX_STATIONS);
    assert(nx_active_station() == -1 && !pixel(117, 54));
}

static void playback_buffer_gauge(void)
{
    nx_init();
    assert(nx_play_station(0));
    draw_time(NX_NOW_PLAYING, "08:15");
    assert(strstr(nx_line(5), "Puffer [----]"));
    nx_player_result(NX_PLAYING);
    draw_time(NX_NOW_PLAYING, "08:15");
    uint8_t empty[NX_LCD_BYTES];
    memcpy(empty, screen.frame, sizeof empty);
    for (unsigned level = 1; level <= NX_BUFFER_LEVEL_MAX; ++level) {
        assert(nx_stream_buffer_update(level));
        draw_time(NX_NOW_PLAYING, "08:15");
        for (unsigned segment = 0; segment < NX_BUFFER_LEVEL_MAX; ++segment) {
            unsigned x = 100 + 6 * segment;
            assert(!pixel(x, 41) && pixel(x + 4, 41));
            assert(pixel(x + 1, 41) == (segment >= level));
        }
        assert(!memcmp(empty, screen.frame, 4 * NX_LCD_WIDTH));
        assert(!memcmp(empty + 6 * NX_LCD_WIDTH, screen.frame + 6 * NX_LCD_WIDTH, 2 * NX_LCD_WIDTH));
    }
    assert(strstr(nx_line(5), "Puffer [####]"));
    nx_key(NX_NEXT);
    assert(!nx_stream_buffer_level() && strstr(nx_line(5), "Puffer [----]"));
    nx_key(NX_STOP);
    draw_time(NX_NOW_PLAYING, "08:15");
    assert(pixel(101, 41) && nx_line(5)[0] == ' ');
}

static void custom_stations(void)
{
    for (int i = 0; i < 7; ++i)
        assert(nx_station_add("Webradio", "http://example.test/music"));
    assert(nx_station_add("Deutschlandfunk Kultur", "http://example.test/stream"));
    nx_key(NX_STATIONS_KEY);
    for (int i = nx_selected(); i > 0; --i) nx_key(NX_UP);
    nx_key(NX_UP);
    draw(NX_STATIONS);
    assert(nx_selected() == 13 && pixel(1, 54) && !pixel(1, 14));
    assert(pixel(91, 1) && !pixel(89, 1)); /* 14/14 */
    nx_key(NX_OK);
    draw(NX_NOW_PLAYING);
    assert(ink(15) && !ink(24) && ink(25)); /* two lines */
    nx_key(NX_BACK);
    nx_key(NX_DOWN);
    draw(NX_STATIONS);
    assert(nx_selected() == 0 && pixel(1, 14) && !pixel(1, 54));
}

static void check_meter(unsigned lit)
{
    draw(NX_BRIGHTNESS_MENU);
    for (unsigned i = 0; i < 10; ++i) {
        assert(pixel(5 + 12 * i, 38));
        assert(pixel(6 + 12 * i, 38) == (i < lit));
    }
    assert(ink(52) == NX_LCD_WIDTH);
}

static void controls_and_diagnostics(void)
{
    settings(1);
    check_meter(6);
    nx_use_fine_brightness();
    for (unsigned step = 0; step <= 10; ++step) {
        assert(nx_set_brightness((int)step * 10));
        check_meter(step);
    }
    assert(nx_set_brightness(60));
    nx_use_discrete_brightness();
    check_meter(5);
    nx_key(NX_UP);
    check_meter(10);
    nx_key(NX_DOWN);
    nx_key(NX_DOWN);
    check_meter(0);
    nx_key(NX_OK);
    draw(NX_SETTINGS);

    settings(2);
    draw(NX_KEY_TEST);
    assert(!ink(32));
    nx_key_long(NX_PREVIOUS);
    draw(NX_KEY_TEST);
    uint8_t held[NX_LCD_BYTES];
    memcpy(held, screen.frame, sizeof held);
    draw_time(NX_KEY_TEST, "13:45");
    assert(!memcmp(held, screen.frame, sizeof held));
    nx_key_up(NX_PREVIOUS);
    draw(NX_KEY_TEST);
    assert(ink(32) && memcmp(held, screen.frame, sizeof held));

    settings(3);
    draw(NX_UPDATE_MENU);
    assert(ink(17) && !pixel(1, 17) && ink(38));
    memcpy(held, screen.frame, sizeof held);
    nx_key(NX_OK);
    draw(NX_UPDATE_MENU);
    assert(nx_notice() && memcmp(held, screen.frame, sizeof held));
    nx_network_result(NX_NET_DOWN, "");
    draw(NX_UPDATE_MENU);
    assert(pixel(1, 17) && ink(38));

    settings(0);
    draw(NX_NETWORK_MENU);
    assert(pixel(1, 14));
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    nx_key(NX_UP);
    nx_key(NX_UP);
    draw(NX_NETWORK_MENU);
    assert(pixel(1, 46) && !pixel(1, 14) && ink(54) == NX_LCD_WIDTH);
}

static void masked_editor(void)
{
    uint8_t remote[NX_LCD_BYTES];
    settings(0);
    nx_key(NX_RIGHT); /* Switch the draft to WiFi, keeping LAN active. */
    draw(NX_NETWORK_MENU);
    assert(nx_network_mode() == NX_LAN && strstr(nx_line(1), "> Modus: WiFi"));
    assert(!pixel(103, 1) && pixel(119, 2)); /* Link icon, no conflicting LAN badge. */
    assert(!pixel(5, 17) && pixel(10, 27)); /* Antenna, magnifying glass. */
    assert(pixel(124, 50)); /* Down arrow for the off-screen Connect action. */
    nx_key(NX_UP);
    draw(NX_NETWORK_MENU);
    assert(strstr(nx_line(5), "> Verbinden") && pixel(1, 46));
    assert(pixel(124, 16) && pixel(124, 50)); /* Up arrow, solid selected last row. */
    nx_key(NX_DOWN);
    nx_key(NX_DOWN);
    draw(NX_NETWORK_MENU);
    assert(strstr(nx_line(2), "> WiFi suchen") && pixel(1, 22));
    while (nx_poll()) {}
    nx_key(NX_RIGHT);
    draw(NX_WLAN_SCAN);
    assert(!ink(14) && ink(28) && ink(40));
    assert(nx_poll() == NX_SCAN_WLAN);
    const struct nx_wlan_network networks[] = {
        {"Gastnetz", 0}, {"Geschuetztes-Testnetz-lang", 1},
        {"Gleicher-Netzwerkname-3", 1}, {"Gleicher-Netzwerkname-4", 1},
        {"  ", 0}, {"Erneut suchen", 1},
    };
    nx_wlan_scan_result(nx_action_id(), 1, networks, sizeof networks / sizeof networks[0]);
    draw(NX_WLAN_SCAN);
    assert(pixel(1, 14) && !pixel(1, 22));
    assert(pixel(122, 31) && !pixel(122, 47));
    /* Two long SSIDs with the same prefix can still be distinguished. */
    assert(pixel(108, 31) && !pixel(108, 39));
    assert(pixel(13, 48)); /* spaces-only name is still visible */
    nx_key(NX_DOWN);
    draw(NX_WLAN_SCAN);
    assert(!pixel(1, 14) && pixel(1, 22));
    assert(!pixel(122, 15) && !pixel(122, 23)); /* open, then selected closed lock */
    nx_key(NX_UP);
    nx_key(NX_UP);
    nx_key(NX_UP);
    draw(NX_WLAN_SCAN);
    assert(nx_wlan_scan_selected() == 5 && pixel(1, 46) && !pixel(122, 47));
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    draw(NX_WLAN_SCAN);
    assert(nx_poll() == NX_SCAN_WLAN);
    nx_wlan_scan_result(nx_action_id(), 1, NULL, 0);
    draw(NX_WLAN_SCAN);
    assert(pixel(1, 14) && ink(40));
    memcpy(remote, screen.frame, sizeof remote);
    nx_key(NX_OK);
    assert(nx_poll() == NX_SCAN_WLAN);
    nx_wlan_scan_result(nx_action_id(), 0, NULL, 0);
    draw(NX_WLAN_SCAN);
    assert(memcmp(screen.frame, remote, sizeof remote));
    nx_key(NX_BACK);
    draw(NX_NETWORK_MENU);
    assert(strstr(nx_line(2), "> WiFi suchen") && pixel(1, 22));
    nx_key(NX_OK);
    assert(nx_poll() == NX_SCAN_WLAN);
    const struct nx_wlan_network secure = {"Testnetz", 1};
    nx_wlan_scan_result(nx_action_id(), 1, &secure, 1);
    nx_key(NX_RIGHT);
    draw(NX_EDIT);
    assert(nx_edit_field() == NX_PSK);
    nx_key(NX_STOP);
    draw(NX_NETWORK_MENU);
    assert(strstr(nx_line(4), "> WiFi-Schluessel") && pixel(1, 38));
    assert(strstr(nx_line(6), "Testnetz") && ink(56));
    nx_key(NX_OK);
    nx_key(NX_DOWN);
    draw(NX_EDIT);
    assert(nx_line(2)[0] == '*' && pixel(6, 25)); /* caret */
    memcpy(remote, screen.frame, sizeof remote);
    assert(nx_local_line(2)[0] == 'z');
    nx_lcd_draw_ui(screen.frame, nx_local_line);
    assert(memcmp(screen.frame, remote, sizeof remote) != 0);
    draw(NX_EDIT);
    assert(!memcmp(screen.frame, remote, sizeof remote));
    for (int i = 0; i < 23; ++i) {
        nx_key(NX_RIGHT);
        nx_key(NX_DOWN);
    }
    draw(NX_EDIT);
    assert(pixel(120, 25) && !pixel(6, 25)); /* rightmost caret */
    memcpy(remote, screen.frame, sizeof remote);
    nx_key(NX_UP);
    draw(NX_EDIT);
    assert(!memcmp(screen.frame, remote, sizeof remote)); /* same mask, changed secret */
    nx_key(NX_HOME);
    nx_enable_wlan_assistant(0);
    settings(0);
    nx_key(NX_RIGHT);
    draw(NX_NETWORK_MENU);
    assert(strstr(nx_line(1), "> Modus: LAN") && strstr(nx_line(2), "IP: DHCP"));
    assert(strstr(nx_line(6), "WiFi-Treiber fehlt") && !ink(46) && ink(56));
}

static void clock_settings(void)
{
    nx_init();
    settings(4);
    draw(NX_CLOCK_MENU);
    assert(pixel(1, 14) && !pixel(1, 22) && ink(46) && ink(54) == NX_LCD_WIDTH);
    assert(ink(59) && strstr(nx_line(2), "NTP-Server"));
    nx_key(NX_DOWN);
    draw(NX_CLOCK_MENU);
    assert(!pixel(1, 14) && pixel(1, 22));
    nx_key(NX_OK);
    draw(NX_EDIT);
    assert(nx_edit_field() == NX_NTP_SERVER && strstr(nx_line(2), "pool.ntp.org"));
    uint8_t remote[NX_LCD_BYTES];
    memcpy(remote, screen.frame, sizeof remote);
    nx_lcd_draw_ui_time(screen.frame, nx_local_line, "12:45");
    assert(!memcmp(remote, screen.frame, sizeof remote));
    nx_key(NX_STOP);
    draw(NX_CLOCK_MENU);
    nx_key(NX_UP);
    nx_key(NX_OK);
    draw(NX_CLOCK_MENU);
    assert(strstr(nx_line(1), "Manuell") && ink(38) && !ink(46));
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    draw(NX_CLOCK_MENU);
    assert(nx_line(2)[0] == '*' && pixel(1, 22) && !pixel(115, 22));
    assert(ink(56)); /* adjustment help replaces the clock */
}

static void languages(void)
{
    nx_init();
    nx_enable_wlan_assistant(1);
    for (int i = 0; i < NX_LANGUAGE_COUNT; ++i) {
        settings(5);
        draw(NX_LANGUAGE_MENU);
        assert(nx_language() == i && pixel(1, 13 + 10 * i));
        assert(ink(52) == NX_LCD_WIDTH && ink(55));
        nx_key(NX_DOWN);
        draw(NX_LANGUAGE_MENU);
        assert(pixel(1, 13 + 10 * ((i + 1) % NX_LANGUAGE_COUNT)));
        nx_key(NX_RIGHT);
        draw(NX_SETTINGS);
        assert(pixel(1, 46));
        settings(0);
        nx_key(NX_RIGHT);
        draw(NX_NETWORK_MENU);
        assert(!pixel(5, 17) && pixel(10, 27) && pixel(124, 50)); /* Same icons in each language. */
        nx_key(NX_UP);
        draw(NX_NETWORK_MENU);
        assert(pixel(124, 16) && pixel(124, 50));
    }
    assert(nx_language() == NX_LANG_DE);
    while (nx_station_count()) assert(nx_station_delete(0));
    nx_key(NX_STATIONS_KEY);
    draw(NX_STATIONS);
    assert(ink(27) && strstr(nx_line(3), "Keine Sender"));
    nx_key(NX_HOME);
    nx_key(NX_DOWN);
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    draw(NX_NOW_PLAYING);
    assert(ink(20) && strstr(nx_line(1), "Keine Sender"));
}

static void about(void)
{
    nx_init();
    settings(7);
    draw(NX_ABOUT);
    assert(strstr(nx_line(0), "About") && strstr(nx_line(1), "openNoxon"));
    assert(strstr(nx_line(2), "DM1OK") && strstr(nx_line(3), "Entwicklungsstand"));
    assert(strstr(nx_line(4), "https://github.com/") && strstr(nx_line(5), "g3orgs/openNoxon"));
    assert(ink(46) && ink(52) == NX_LCD_WIDTH);
    nx_key(NX_BACK);
    draw(NX_SETTINGS);
    assert(strstr(nx_line(5), "> About"));
}

static void favorite_and_clock_views(void)
{
    nx_init();
    nx_key(NX_FAVORITES_KEY);
    draw(NX_FAVORITES_VIEW);
    assert(strstr(nx_line(3), "Keine Favoriten"));
    nx_key(NX_STATIONS_KEY);
    nx_key(NX_FAVORITE_TOGGLE);
    assert(nx_favorite(0) && nx_line(1)[2] == '*');
    nx_key(NX_DOWN);
    draw(NX_STATIONS);
    assert(pixel(18, 15) && pixel(21, 19));
    assert(nx_station_move(0, 5));
    assert(!nx_favorite(0) && nx_favorite(5));
    nx_key(NX_FAVORITES_KEY);
    draw(NX_FAVORITES_VIEW);
    assert(nx_favorite_count() == 1 && nx_favorite_station(0) == 5 && nx_favorite_selected() == 0);
    nx_key(NX_PLAY);
    while (nx_poll()) {}
    nx_player_result(NX_PLAYING);
    unsigned request = nx_player_request();
    nx_key(NX_INFO_KEY);
    draw_time(NX_CLOCK_INFO, "12:34");
    assert(ink(12) && pixel(62, 22) && pixel(62, 36) && ink(52) == NX_LCD_WIDTH);
    assert(ink(55) && strstr(nx_line(7), "%"));
    assert(nx_player_request() == request && nx_active_station() == 5 && !nx_poll());
    nx_key(NX_INFO_KEY);
    assert(nx_page() == NX_NOW_PLAYING && nx_player_request() == request);
    nx_key(NX_FAVORITES_KEY);
    nx_key(NX_FAVORITE_REMOVE);
    assert(nx_favorite_count() == 0 && nx_player_request() == request);
}

static void home_alarms(void)
{
    nx_init();
    assert(nx_alarm_configure(1, &(struct nx_alarm){
        .station = 0, .enabled = 1, .minute = 420, .volume = 40, .brightness = 20}));
    assert(nx_alarm_configure(2, &(struct nx_alarm){
        .station = NX_ALARM_TONE_STATION, .enabled = 1, .minute = 945, .volume = 40, .brightness = 20}));
    assert(nx_alarm_configure(NX_ALARM_COUNT, &(struct nx_alarm){
        .station = NX_ALARM_TONE_STATION, .enabled = 0, .minute = 1210, .volume = 40, .brightness = 20}));
    uint8_t saved[NX_SNAPSHOT_BYTES];
    int bytes = nx_config_snapshot(saved, sizeof saved);
    nx_init();
    assert(bytes > 0 && nx_config_restore(saved, (unsigned)bytes));
    nx_key(NX_INFO_KEY);
    assert(strstr(nx_line(1), "(1) 7:00 Uhr") && strstr(nx_line(2), "(2) 15:45 Uhr"));
    nx_key(NX_BACK);
    nx_key(NX_PLAY);
    draw(NX_ALARMS);
    assert(strstr(nx_line(1), "07:00  An") && strstr(nx_line(2), "15:45  An"));
    assert(strstr(nx_line(3), "--:--  Aus") && strstr(nx_line(NX_ALARM_COUNT), "20:10  Aus"));
    check_text(30, 23, "15:45");
    for (int slot = 1; slot <= NX_ALARM_COUNT; ++slot) {
        char title[] = "Alarm 1";
        title[6] = (char)('0' + slot);
        nx_key(NX_OK);
        draw(NX_ALARM_EDIT);
        check_text(16, 2, title);
        assert(!ink(12) && pixel(3, 14) && ink(54) == NX_LCD_WIDTH);
        nx_key(NX_UP);
        draw(NX_ALARM_EDIT);
        check_text(16, 2, title);
        assert(strstr(nx_line(4), "Helligkeit") && strstr(nx_line(5), "Dauer"));
        assert(!ink(12) && pixel(3, 46));
        nx_key(NX_BACK);
        if (slot < NX_ALARM_COUNT) nx_key(NX_DOWN);
    }
    draw(NX_ALARMS);
    assert(pixel(1, 47) && ink(55) == NX_LCD_WIDTH && ink(57));
    nx_key(NX_BACK);
    draw(NX_MENU);
    assert(nx_selected() == 0);
}

static void clock_alarm_header_and_footer(void)
{
    nx_init();
    assert(nx_set_volume(-42));
    nx_key(NX_INFO_KEY);
    draw_time(NX_CLOCK_INFO, "07:25");
    assert(!ink(2) && pixel(2, 55) && pixel(7, 55) && !pixel(12, 55));
    assert(nx_line(7)[0] == '#' && !strstr(nx_line(7), "Gestoppt"));
    check_footer_text(109, "40%");

    static const unsigned minutes[NX_ALARM_COUNT] = {390, 420, 845, 1145, 1350};
    for (unsigned i = 0; i < NX_ALARM_COUNT; ++i)
        assert(nx_alarm_configure(i + 1, &(struct nx_alarm){
            .station = 5, .enabled = i < 2, .minute = minutes[i], .volume = 40, .brightness = 20}));
    char line[35];
    assert(nx_clock_alarm_line(line, sizeof line, 0) == NX_ALARM_COUNT);
    assert(!strcmp(line, "Alarm: (1) 6:30 Uhr (2) 7:00 Uhr"));
    assert(strstr(nx_line(0), "Uhrzeit"));
    assert(strstr(nx_line(1), "Alarm: (1) 6:30 Uhr") && strstr(nx_line(2), "(2) 7:00 Uhr"));
    draw_time(NX_CLOCK_INFO, "07:25");
    assert(ink(0) && ink(2) && !ink(6));

    static const char *const localized[] = {
        "Alarm: (1) 6:30 Uhr (2) 7:00 Uhr", "Alarm: (1) 6:30 (2) 7:00",
        "Alarma: (1) 6:30 (2) 7:00", "Alarme: (1) 6:30 (2) 7:00"
    };
    for (int language = 0; language < NX_LANGUAGE_COUNT; ++language) {
        assert(nx_set_language(language));
        assert(nx_clock_alarm_line(line, sizeof line, 0) == NX_ALARM_COUNT);
        assert(!strcmp(line, localized[language]));
    }
    assert(nx_set_language(NX_LANG_DE));

    for (unsigned slot = 3; slot <= NX_ALARM_COUNT; ++slot) assert(nx_alarm_toggle(slot));
    assert(nx_alarm_configure(1, &(struct nx_alarm){
        .station = 5, .enabled = 1, .minute = 1253, .volume = 40, .brightness = 20}));
    assert(nx_alarm_configure(2, &(struct nx_alarm){
        .station = 5, .enabled = 1, .minute = 1439, .volume = 40, .brightness = 20}));
    unsigned slot = nx_clock_alarm_line(line, sizeof line, 0);
    assert(slot == 2 && !strcmp(line, "Alarm: (1) 20:53 Uhr (2) 23:59 Uhr"));
    slot = nx_clock_alarm_line(line, sizeof line, slot);
    assert(slot == 4 && !strcmp(line, "(3) 14:05 Uhr (4) 19:05 Uhr"));
    assert(nx_clock_alarm_line(line, sizeof line, slot) == NX_ALARM_COUNT);
    assert(!strcmp(line, "(5) 22:30 Uhr"));
    assert(strstr(nx_line(6), line));
    draw_time(NX_CLOCK_INFO, "07:25");
    assert(pixel(124, 1) && ink(0) && ink(6) && ink(12) && !ink(18));
    assert(!pixel(10, 17) && pixel(10, 19) && pixel(62, 25) && pixel(62, 39));

    assert(nx_play_station(5));
    while (nx_poll()) {}
    nx_player_result(NX_PLAYING);
    if (nx_page() != NX_CLOCK_INFO) nx_key(NX_INFO_KEY);
    draw_time(NX_CLOCK_INFO, "07:25");
    assert(nx_line(7)[0] == '>' && strstr(nx_line(7), "Sunshine Live"));
    assert(pixel(2, 55) && !pixel(7, 55));
    check_footer_text(12, "Sunshine Live");
    check_footer_text(109, "40%");
}

static void wifi_buffer_and_address(void)
{
    nx_init();
    nx_enable_wlan_assistant(1);
    assert(nx_apply_network(NX_WLAN, 1, "Testnetz", "", "", "", "", ""));
    nx_network_result(NX_NET_UP, "192.168.100.166");
    assert(nx_stream_buffer_update(NX_BUFFER_LEVEL_MAX));
    draw(NX_MENU);
    assert(pixel(88, 4) && pixel(89, 3) && pixel(89, 6));
    assert(!strstr(nx_line(6), "192.168.100.166"));
    settings(0);
    draw(NX_NETWORK_MENU);
    assert(strstr(nx_line(6), "WiFi: 192.168.100.166"));
}

static void standby_lcd(void)
{
    nx_init();
    draw(NX_MENU);
    nx_key(NXK_POWER);
    calls = 0;
    nx_lcd_draw_ui(screen.frame, tracked_line);
    assert(calls == 1);
    check_guards();
    for (unsigned i = 0; i < sizeof screen.frame; ++i) assert(!screen.frame[i]);
    nx_key(NXK_POWER);
    draw(NX_MENU);
}

static void screensaver_alarm_minute(void)
{
    nx_init();
    nx_input_time(1000);
    const struct nx_clock_config clock = {.server = "pool.ntp.org", .offset = 60};
    const struct nx_alarm alarm = {
        .station = 5, .enabled = 1, .minute = 8 * 60 + 15, .volume = 40, .brightness = 60
    };
    assert(nx_clock_configure(&clock, "08:14"));
    assert(nx_alarm_configure(1, &alarm));
    assert(nx_set_saver_seconds(2) && nx_set_saver_brightness(20));
    while (nx_poll()) {}

    assert(nx_input_time(3000) && nx_page() == NX_CLOCK_INFO);
    assert(nx_poll() == NX_SET_BRIGHTNESS && nx_action_value() == 20);
    assert(!nx_input_time(60999));
    assert(nx_player_status() == NX_STOPPED);
    assert(!strcmp(nx_clock_time(), "08:14"));
    assert(nx_poll() == NX_NONE);

    assert(nx_input_time(61000) && nx_page() == NX_CLOCK_INFO);
    assert(nx_player_status() == NX_OPENING);
    draw(NX_CLOCK_INFO);
    uint8_t at_alarm[NX_LCD_BYTES];
    memcpy(at_alarm, screen.frame, sizeof at_alarm);
    draw_time(NX_CLOCK_INFO, "08:15");
    assert(!memcmp(at_alarm, screen.frame, sizeof at_alarm));
    draw_time(NX_CLOCK_INFO, "08:14");
    assert(memcmp(at_alarm, screen.frame, sizeof at_alarm));
    assert(nx_poll() == NX_SET_VOLUME);
    assert(nx_poll() == NX_SET_BRIGHTNESS && nx_action_value() == 60);
    assert(nx_poll() == NX_OPEN_STREAM && nx_action_value() == 5);
}

static void wlan_access_point_graphics(void)
{
    static const struct nx_wlan_access_point aps[] = {
        {{0x02, 0x12, 0x34, 0x56, 0x78, 0xab}, 6, 1},
        {{0x02, 0x12, 0x34, 0x56, 0x78, 0xac}, 11, 0},
    };
    nx_init();
    nx_enable_wlan_assistant(1);
    nx_enable_wlan_ap_selection(1);
    assert(nx_apply_network(NX_WLAN, 1, "Heimnetz", "Testschluessel", "", "", "", ""));
    while (nx_poll()) {}
    nx_network_result(NX_NET_UP, "192.0.2.43");
    nx_key(NX_SETTINGS_KEY);
    nx_key(NX_OK);
    nx_key(NX_DOWN);
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    nx_key(NX_OK);
    assert(nx_poll() == NX_SCAN_WLAN_APS);
    draw(NX_WLAN_AP_MENU);
    check_text(1, 30, "WLAN kurz getrennt");
    nx_wlan_ap_result(nx_action_id(), NX_WLAN_AP_LIST, aps, 2);
    draw(NX_WLAN_AP_MENU);
    check_text(1, 22, " 11 02:12:34:56:78:AC");
    assert(pixel(0, 14) && !pixel(0, 22));
}

int main(void)
{
    memset(&screen, 0xa5, sizeof screen);
    nx_lcd_draw_logo(screen.frame);
    check_guards();
    assert(!pixel(0, 0) && pixel(63, 7) && pixel(11, 51));
    nx_init();
    nx_enable_wlan_assistant(1);
    while (nx_poll()) {}
    nx_network_result(NX_NET_UP, "192.0.2.15");
    stations_and_audio();
    custom_stations();
    controls_and_diagnostics();
    masked_editor();
    clock_settings();
    languages();
    about();
    favorite_and_clock_views();
    clock_alarm_header_and_footer();
    playback_buffer_gauge();
    home_alarms();
    wifi_buffer_and_address();
    standby_lcd();
    screensaver_alarm_minute();
    wlan_access_point_graphics();
    puts("LCD graphics: favorites, radio clock, playback, brightness, keys, maintenance, network, WiFi scan, masking, languages, About and row service OK");
    return 0;
}
