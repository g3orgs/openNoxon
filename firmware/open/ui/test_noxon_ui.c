#include "noxon_ui.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static unsigned action(int kind, int value)
{
    assert(nx_poll() == kind);
    assert(nx_action_value() == value);
    assert(nx_action_id() != 0);
    return nx_action_id();
}

static unsigned init(void)
{
    nx_init();
    assert(nx_page() == NX_MENU && nx_selected() == 0);
    action(NX_SET_VOLUME, -35);
    action(NX_SET_BRIGHTNESS, 60);
    unsigned network = action(NX_APPLY_NETWORK, NX_LAN);
    assert(nx_poll() == NX_NONE);
    return network;
}

static void shows(int row, const char *part)
{
    const char *line = nx_line(row);
    assert(strlen(line) == NX_COLUMNS);
    assert(strstr(line, part));
}

static void settings(void)
{
    nx_key(NX_HOME);
    nx_key(NX_UP);
    nx_key(NX_OK);
    assert(nx_page() == NX_SETTINGS);
}

static void language_menu(void)
{
    static const char *const titles[] = {"Einstellungen", "Settings", "Ajustes", "Reglages"};
    static const char *const labels[] = {"Sprache", "Language", "Idioma", "Langue"};
    static const char *const names[] = {"Deutsch", "English", "Espanol", "Francais"};
    static const char *const key_names[] = {"Ziffer 9", "Digit 9", "Cifra 9", "Chiffre 9"};
    static const char *const errors[] = {
        "Erst LAN aktivieren", "Enable LAN first", "Activa la LAN antes", "Activer le LAN avant"
    };
    init();
    assert(nx_language() == NX_LANG_DE && nx_set_language(NX_LANG_DE));
    assert(!nx_set_language(-1) && !nx_set_language(NX_LANGUAGE_COUNT));
    settings();
    for (int i = 0; i < 5; ++i) nx_key(NX_DOWN);
    nx_key(NX_OK);
    assert(nx_page() == NX_LANGUAGE_MENU);
    nx_key(NX_DOWN);
    nx_key(NX_LEFT);
    shows(5, "> Sprache");
    assert(nx_language() == NX_LANG_DE && nx_poll() == NX_NONE);

    for (int step = 1; step <= NX_LANGUAGE_COUNT; ++step) {
        int next = step % NX_LANGUAGE_COUNT;
        nx_key(NX_RIGHT);
        assert(nx_page() == NX_LANGUAGE_MENU);
        assert(nx_line(nx_language() + 1)[NX_COLUMNS - 1] == '*');
        nx_key(NX_DOWN);
        shows(next + 1, names[next]);
        assert(nx_line(next + 1)[0] == '>' && nx_language() != next);
        nx_key(NX_RIGHT);
        assert(nx_language() == next && nx_page() == NX_SETTINGS);
        shows(0, titles[next]);
        shows(5, labels[next]);
        action(NX_SAVE, 0);
        assert(nx_poll() == NX_NONE);

        unsigned char record[NX_SNAPSHOT_BYTES];
        int size = nx_config_snapshot(record, sizeof record);
        init();
        assert(size > 0 && nx_config_restore(record, (unsigned)size));
        assert(nx_language() == next);
        shows(4, titles[next]);
        settings();
        nx_key(NX_DOWN);
        nx_key(NX_DOWN);
        nx_key(NX_OK);
        nx_key(NX_DIGIT_9);
        shows(2, key_names[next]);
        settings();
        for (int i = 0; i < 5; ++i) nx_key(NX_DOWN);
        while (nx_poll()) {}
    }

    nx_enable_wlan_assistant(1);
    assert(nx_wlan_start_scan());
    nx_wlan_scan_busy(action(NX_SCAN_WLAN, 0), 0);
    for (int lang = 0; lang < NX_LANGUAGE_COUNT; ++lang) {
        assert(nx_set_language(lang));
        shows(6, errors[lang]); /* Update even a previously queued status line. */
    }
}

static void stations_and_audio(void)
{
    unsigned token = init();
    nx_network_result_for(token + 1, NX_NET_UP, "192.0.2.1");
    assert(nx_network_status() == NX_NET_CONNECTING);
    nx_network_result_for(token, NX_NET_UP, "999.0.2.1");
    assert(nx_network_status() == NX_NET_CONNECTING);
    nx_network_result_for(token, NX_NET_UP, "192.0.2.1");
    shows(1, "> Alarme");
    assert(!strstr(nx_line(6), "192.0.2.1"));
    settings();
    nx_key(NX_OK);
    shows(6, "LAN: 192.0.2.1");

    nx_key(NX_HOME);
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    assert(nx_page() == NX_STATIONS);
    assert(nx_station_count() == 6);
    shows(1, "> Groove Salad");
    nx_key(NX_UP);
    assert(nx_selected() == 5);
    shows(1, "Secret Agent");
    shows(5, "> Sunshine Live");
    nx_key(NX_DOWN);
    assert(nx_selected() == 0);
    nx_key(NX_UP);
    assert(nx_selected() == 5);
    nx_key(NX_PLAY);
    assert(nx_page() == NX_NOW_PLAYING);
    assert(nx_player_status() == NX_OPENING);
    unsigned sunshine = action(NX_OPEN_STREAM, 5);
    assert(strcmp(nx_action_url(), "http://stream.sunshine-live.de/live/mp3-192") == 0);
    nx_player_result_for(sunshine, NX_PLAYING);
    shows(1, "Sunshine Live");
    shows(2, "Wiedergabe");
    shows(3, "-35 dB");

    nx_key(NX_VOL_DOWN);
    action(NX_SET_VOLUME, -36);
    action(NX_SAVE, 0);
    shows(3, "-36 dB");
    nx_key(NX_MUTE);
    action(NX_SET_VOLUME, -120);
    assert(nx_muted() && nx_volume() == -36);
    shows(3, "Stumm");
    nx_key(NX_MUTE);
    action(NX_SET_VOLUME, -36);
    nx_key(NX_NEXT);
    unsigned groove = action(NX_OPEN_STREAM, 0);
    nx_player_result_for(sunshine, NX_PLAY_ERROR);
    assert(nx_player_status() == NX_OPENING);
    nx_player_result_for(groove, NX_PLAYING);
    nx_key(NX_PREVIOUS);
    unsigned again = action(NX_OPEN_STREAM, 5);
    nx_player_result_for(again, NX_PLAYING);

    nx_key(NX_HOME);
    assert(nx_player_status() == NX_PLAYING);
    assert(nx_poll() == NX_NONE);
    nx_key(NX_STOP);
    unsigned stop = action(NX_STOP_STREAM, 0);
    nx_player_result_for(again, NX_PLAYING);
    nx_player_result_for(stop, NX_STOPPED);
    assert(nx_player_status() == NX_STOPPED);

    nx_key(NX_STATIONS_KEY);
    nx_key(NX_PLAY);
    unsigned failed = action(NX_OPEN_STREAM, 5);
    nx_player_result_for(failed, NX_OUTPUT_ERROR);
    shows(2, "Audiofehler");
    nx_player_result_for(failed, NX_PLAYING);
    assert(nx_player_status() == NX_OUTPUT_ERROR);
    nx_key(NX_PLAY);
    nx_key(NX_STOP);
    action(NX_STOP_STREAM, 0);
    assert(nx_poll() == NX_NONE);

    for (int i = 0; i < 80; ++i) nx_key(NX_VOL_DOWN);
    action(NX_SET_VOLUME, -60);
    action(NX_SAVE, 0);
    assert(nx_poll() == NX_NONE);
    for (int i = 0; i < 80; ++i) nx_key(NX_VOL_UP);
    action(NX_SET_VOLUME, -15);
    action(NX_SAVE, 0);
    assert(nx_poll() == NX_NONE);
}

static void remote_shortcuts(void)
{
    init();
    nx_key(NX_PLAYER_KEY);
    assert(nx_page() == NX_NOW_PLAYING && nx_player_status() == NX_STOPPED);
    assert(nx_poll() == NX_NONE);
    nx_key(NX_BACK);
    assert(nx_page() == NX_STATIONS);
    nx_key(NX_BACK);
    assert(nx_page() == NX_MENU);
    nx_key(NX_SETTINGS_KEY);
    assert(nx_page() == NX_SETTINGS);
    nx_key(NX_PLAY);
    assert(nx_page() == NX_NETWORK_MENU);
    nx_key(NX_STATIONS_KEY);
    assert(nx_page() == NX_STATIONS);
    nx_key(NX_PLAY);
    assert(nx_page() == NX_NOW_PLAYING);
    unsigned stream = action(NX_OPEN_STREAM, 0);
    nx_player_result_for(stream, NX_PLAYING);

    nx_key(NX_PLAY);
    nx_key(NX_SETTINGS_KEY);
    nx_key(NX_DOWN);
    nx_key(NX_PLAY);
    assert(nx_page() == NX_BRIGHTNESS_MENU);
    nx_key(NX_PLAY);
    assert(nx_page() == NX_SETTINGS);
    nx_key(NX_STATIONS_KEY);
    assert(nx_page() == NX_STATIONS && nx_player_status() == NX_PLAYING);
    nx_key(NX_INFO_KEY);
    assert(nx_page() == NX_CLOCK_INFO);
    nx_key(NX_PLAYER_KEY);
    assert(nx_page() == NX_NOW_PLAYING && nx_player_status() == NX_PLAYING);
    nx_key(NX_HOME);
    assert(nx_page() == NX_MENU);
    assert(nx_player_request() == stream && nx_poll() == NX_NONE);
}

static void presets_and_keys(void)
{
    init();
    nx_key(NX_PRESET_1);
    nx_key_up(NX_PRESET_1);
    shows(6, "Speicherplatz frei");
    assert(nx_poll() == NX_NONE);
    nx_key(NX_STATIONS_KEY);
    for (int slot = 0; slot < 5; ++slot) {
        nx_key_long(NX_PRESET_1 + slot);
        action(NX_SAVE, 0);
        nx_key(NX_DOWN);
    }
    for (int slot = 0; slot < 5; ++slot) {
        nx_key(NX_PRESET_1 + slot);
        nx_key_up(NX_PRESET_1 + slot);
        action(NX_OPEN_STREAM, slot);
    }
    nx_key(NX_STOP);
    action(NX_STOP_STREAM, 0);

    settings();
    nx_key(NX_DOWN);
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    assert(nx_page() == NX_KEY_TEST);
    const int events[] = {NX_PRESET_1, NX_PRESET_2, NX_PRESET_3, NX_PRESET_4,
        NX_PRESET_5, NX_PREVIOUS, NX_NEXT};
    const char *const labels[] = {"Speicher 1", "Speicher 2", "Speicher 3", "Speicher 4",
        "Speicher 5", "Rueckwaerts", "Vorwaerts"};
    for (unsigned i = 0; i < sizeof events / sizeof events[0]; ++i) {
        nx_key(events[i]);
        shows(2, labels[i]);
        shows(3, "Kurzer Druck");
        nx_key_long(events[i]);
        shows(3, "Gehaltener Druck");
        nx_key_up(events[i]);
        shows(3, "Losgelassen");
    }
    shows(4, "Ereignisse 21");
    assert(nx_poll() == NX_NONE);
    nx_key(NX_HOME);
    assert(nx_page() == NX_MENU);
}

static void holding_a_filled_preset_stores_the_playing_stream(void)
{
    const int keys[] = {NX_PRESET_3, NX_DIGIT_3};
    for (unsigned i = 0; i < sizeof keys / sizeof keys[0]; ++i) {
        int key = keys[i];
        init();
        assert(nx_preset_assign(3, 5));
        action(NX_SAVE, 0);
        assert(nx_play_station(1));
        unsigned request = action(NX_OPEN_STREAM, 1);
        nx_player_result_for(request, NX_PLAYING);

        nx_key(NX_STATIONS_KEY);
        nx_key(NX_DOWN);
        assert(nx_selected() == 2 && nx_active_station() == 1);
        nx_key(key);
        assert(nx_preset_station(3) == 5 && nx_poll() == NX_NONE);
        nx_key_long(key);
        assert(nx_preset_station(3) == 1 && nx_player_request() == request);
        action(NX_SAVE, 0);
        nx_key_long(key);
        nx_key_up(key);
        assert(nx_active_station() == 1 && nx_poll() == NX_NONE);

        assert(nx_play_station(2));
        request = action(NX_OPEN_STREAM, 2);
        nx_player_result_for(request, NX_PLAYING);
        nx_key(key);
        assert(nx_player_request() == request && nx_poll() == NX_NONE);
        nx_key_up(key);
        action(NX_OPEN_STREAM, 1);
        assert(nx_preset_station(3) == 1 && nx_poll() == NX_NONE);
    }
}

static void config_api(void)
{
    unsigned net = init();
    assert(!nx_apply_network(NX_WLAN, 1, "", NULL, "", "", "", ""));
    assert(!nx_apply_network(NX_WLAN, 1, "WLAN", "short", "", "", "", ""));
    assert(!nx_apply_network(NX_WLAN, 1, "WLAN", "password\n", "", "", "", ""));
    assert(!nx_apply_network(NX_WLAN, 1, "012345678901234567890123456789012", "", "", "", "", ""));
    assert(!nx_apply_network(NX_LAN, 0, "", NULL, "", "", "", ""));
    assert(!nx_apply_network(NX_LAN, 0, "", NULL, "192.0.2.10", "", "255.0.255.0", ""));
    assert(!nx_apply_network(NX_LAN, 0, "", NULL, "192.0.2.256", "", "255.255.255.0", ""));
    assert(nx_poll() == NX_NONE);

    const char *ssid = "01234567890123456789012345678901";
    const char *hexkey = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    assert(nx_apply_network(NX_WLAN, 1, ssid, hexkey, "", "", "", ""));
    unsigned wlan = action(NX_APPLY_NETWORK, NX_WLAN);
    action(NX_SAVE, 0);
    assert(strcmp(nx_config_text(NX_SSID), ssid) == 0);
    assert(!nx_config_text(NX_PSK)[0]);
    assert(strcmp(nx_wifi_key(), hexkey) == 0);
    nx_network_result_for(net, NX_NET_UP, "192.0.2.11");
    assert(!nx_current_ip()[0]);
    nx_network_result_for(wlan, NX_NET_UP, "192.0.2.12");
    assert(!strstr(nx_line(6), "192.0.2.12"));
    settings();
    nx_key(NX_OK);
    shows(6, "WiFi: 192.0.2.12");

    assert(nx_apply_network(NX_WLAN, 0, ssid, NULL, "192.0.2.15", "192.0.2.1",
                            "255.255.255.0", "192.0.2.2"));
    wlan = action(NX_APPLY_NETWORK, NX_WLAN);
    action(NX_SAVE, 0);
    assert(!nx_dhcp() && nx_network_mode() == NX_WLAN);
    assert(strcmp(nx_config_text(NX_IP), "192.0.2.15") == 0);
    assert(strcmp(nx_config_text(NX_GATEWAY), "192.0.2.1") == 0);
    assert(strcmp(nx_config_text(NX_NETMASK), "255.255.255.0") == 0);
    assert(strcmp(nx_config_text(NX_DNS), "192.0.2.2") == 0);
    assert(strcmp(nx_wifi_key(), hexkey) == 0);
    nx_network_result_for(wlan, NX_NET_UP, "192.0.2.15");

    settings();
    nx_key(NX_DOWN);
    nx_key(NX_DOWN);
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    assert(nx_page() == NX_UPDATE_MENU);
    shows(5, "192.0.2.15");
    nx_key(NX_OK);
    action(NX_OPEN_UPDATE, 0);
    shows(6, "Im Browser fortfahren");
    assert(nx_poll() == NX_NONE);

    assert(nx_apply_network(NX_WLAN, 1, "Different WLAN", NULL, "", "", "", ""));
    assert(!nx_wifi_key()[0]);
    action(NX_APPLY_NETWORK, NX_WLAN);
    action(NX_SAVE, 0);
}

static void config_editing_and_storage(void)
{
    init();
    settings();
    nx_key(NX_OK);
    assert(nx_page() == NX_NETWORK_MENU);
    nx_key(NX_OK); /* Draft LAN -> WLAN. */
    assert(!nx_wlan_scan_available());
    shows(1, "> Modus: WiFi");
    shows(2, "IP: DHCP");
    shows(3, "WiFi-Name");
    shows(4, "WiFi-Schluessel");
    shows(5, "Uebernehmen");
    nx_key(NX_UP);
    nx_key(NX_OK);
    shows(6, "Daten pruefen");
    assert(nx_poll() == NX_NONE);
    nx_key(NX_UP);
    nx_key(NX_UP);
    nx_key(NX_OK);
    assert(nx_page() == NX_EDIT);
    nx_key(NX_UP);
    nx_key(NX_RIGHT);
    nx_key(NX_UP);
    nx_key(NX_PREVIOUS);
    shows(2, "0");
    nx_key(NX_OK);
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    assert(nx_page() == NX_EDIT);
    for (int i = 0; i < 8; ++i) {
        nx_key(NX_DOWN);
        assert(strchr(nx_line(2), 'z') == NULL);
        assert(nx_local_line(2)[i] == 'z');
        nx_key(NX_RIGHT);
        assert(nx_local_line(2)[i] == 'z');
    }
    assert(!nx_wifi_key()[0]);
    nx_key(NX_OK);
    action(NX_SAVE, 0);
    assert(nx_network_mode() == NX_LAN && !strcmp(nx_wifi_key(), "zzzzzzzz"));
    unsigned char staged[NX_SNAPSHOT_BYTES];
    int staged_size = nx_config_snapshot(staged, sizeof staged);
    assert(staged_size > 0);
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    action(NX_APPLY_NETWORK, NX_WLAN);
    action(NX_SAVE, 0);
    assert(strcmp(nx_wifi_key(), "zzzzzzzz") == 0);

    settings();
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    assert(nx_page() == NX_BRIGHTNESS_MENU);
    shows(2, "60 %");
    nx_key(NX_UP);
    action(NX_SET_BRIGHTNESS, 70);
    action(NX_SAVE, 0);
    nx_key(NX_HOME);
    nx_key(NX_VOL_DOWN);
    action(NX_SET_VOLUME, -36);
    action(NX_SAVE, 0);
    nx_key(NX_STATIONS_KEY);
    nx_key(NX_UP);
    nx_key_long(NX_PRESET_5);
    action(NX_SAVE, 0);
    assert(!nx_set_brightness(101) && !nx_set_brightness(-1));
    unsigned char record[NX_SETTINGS_BYTES];
    assert(nx_config_export(record, sizeof record - 1) == 0);
    assert(nx_config_export(record, sizeof record) == NX_SETTINGS_BYTES);
    init();
    assert(nx_config_restore(staged, (unsigned)staged_size));
    assert(nx_network_mode() == NX_LAN && !strcmp(nx_wifi_key(), "zzzzzzzz"));
    settings();
    nx_key(NX_OK);
    nx_key(NX_OK);
    for (int i = 0; i < 3; ++i) nx_key(NX_DOWN);
    nx_key(NX_OK);
    assert(nx_edit_field() == NX_PSK);
    assert(!strncmp(nx_local_line(2), "******** ", 9));
    init();
    record[7] ^= 1;
    assert(!nx_config_import(record, sizeof record));
    assert(nx_brightness() == 60);
    record[7] ^= 1;
    assert(nx_config_import(record, sizeof record));
    action(NX_SET_VOLUME, -36);
    action(NX_SET_BRIGHTNESS, 70);
    action(NX_APPLY_NETWORK, NX_WLAN);
    assert(nx_poll() == NX_NONE);
    assert(nx_brightness() == 70 && nx_network_mode() == NX_WLAN);
    assert(strcmp(nx_wifi_key(), "zzzzzzzz") == 0);
    nx_key(NX_PRESET_5);
    nx_key_up(NX_PRESET_5);
    action(NX_OPEN_STREAM, 5);
    assert(!nx_config_import(record, sizeof record));
    nx_key(NX_STOP);
    action(NX_STOP_STREAM, 0);
    settings();
    nx_key(NX_OK);
    nx_key(NX_DOWN);
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    nx_key(NX_UP);
    nx_key(NX_OK); /* Change the SSID through the front panel. */
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    assert(!strchr(nx_line(2), '*'));
    nx_key(NX_BACK);
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    assert(!nx_wifi_key()[0]);
}

static void open_network_menu(void)
{
    settings();
    shows(1, "> Netzwerk");
    shows(5, "Uhrzeit");
    nx_key(NX_RIGHT);
    assert(nx_page() == NX_NETWORK_MENU);
    shows(0, "Netzwerk");
    shows(1, "> Modus: LAN");
    shows(2, "IP: DHCP");
    shows(3, "Uebernehmen");
}

static void open_wlan_draft(void)
{
    assert(nx_wlan_scan_available());
    open_network_menu();
    nx_key(NX_RIGHT);
    shows(1, "> Modus: WiFi");
    shows(2, "WiFi suchen");
    shows(3, "WiFi-Name");
    shows(4, "WiFi-Schluessel");
    shows(5, nx_wlan_ready() ? "IP: DHCP" : "Profil sichern");
    assert(nx_network_mode() == NX_LAN && nx_poll() == NX_NONE);
}

static void connect_from_key_row(void)
{
    assert(nx_page() == NX_NETWORK_MENU);
    shows(4, "> WiFi-Schluessel");
    nx_key(NX_DOWN);
    shows(5, "> IP: DHCP");
    nx_key(NX_DOWN);
    shows(1, "WiFi suchen");
    shows(5, "> Verbinden");
    nx_key(NX_RIGHT);
}

static void enter_wlan_name_and_key(void)
{
    nx_key(NX_OK);
    assert(nx_page() == NX_EDIT);
    nx_key(NX_UP);
    shows(2, "0");
    nx_key(NX_OK);
    assert(nx_page() == NX_NETWORK_MENU);
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    assert(nx_page() == NX_EDIT);
    for (int i = 0; i < 8; ++i) {
        nx_key(NX_DOWN);
        assert(nx_local_line(2)[i] == 'z');
        assert(!strchr(nx_line(2), 'z'));
        nx_key(NX_RIGHT);
    }
    nx_key(NX_OK);
    assert(nx_page() == NX_NETWORK_MENU);
}

static void remote_text_input(void)
{
    init();
    nx_enable_wlan_assistant(1);
    open_wlan_draft();
    nx_key(NX_DOWN);
    nx_key(NX_DOWN);
    nx_key(NX_RIGHT);
    assert(nx_edit_field() == NX_SSID);
    shows(5, "2 abc");
    /* Each fresh press restarts the full window, including clock wrap. */
    nx_input_time(0u - 1100);
    nx_key(NX_DIGIT_2);
    shows(2, "a");
    assert(!nx_input_time(0u - 101));
    nx_key(NX_DIGIT_2);
    shows(2, "b");
    assert(!nx_input_time(898));
    nx_key(NX_DIGIT_2);
    shows(2, "c");
    assert(nx_input_time(1898));
    assert(!nx_input_time(1899));
    nx_key(NX_DIGIT_2);
    nx_key(NX_RIGHT);
    nx_key(NX_DIGIT_2);
    nx_key(NX_DIGIT_3);
    shows(2, "caad");
    nx_key(NX_PREVIOUS);
    nx_key(NX_VOL_UP);
    nx_key(NX_VOL_DOWN);
    shows(5, "2 ABC  3 DEF");
    nx_key(NX_DIGIT_2);
    nx_key(NX_DIGIT_0);
    nx_key(NX_DIGIT_0);
    nx_key(NX_DIGIT_1);
    nx_key(NX_DIGIT_1);
    shows(2, "caaA .");
    nx_key(NX_RIGHT);
    assert(nx_edit_field() == NX_SSID);
    nx_key(NX_RIGHT);
    assert(!nx_edit_field());
    nx_key(NX_DOWN);
    nx_key(NX_RIGHT);
    assert(nx_edit_field() == NX_PSK);
    nx_key(NX_VOL_DOWN);
    assert(nx_volume() == -35 && nx_poll() == NX_NONE);
    nx_key(NX_DIGIT_2);
    nx_key_long(NX_DIGIT_2);
    nx_key_up(NX_DIGIT_2);
    assert(nx_local_line(2)[0] == 'a' && nx_line(2)[0] == '*');
    const char *rows[NX_ROWS];
    nx_local_lines(rows);
    assert(rows[2][0] == 'a' && rows[3][0] == '^');
    nx_lines(rows);
    assert(rows[2][0] == '*' && rows[3][0] == '^');
    assert(nx_input_time(2899) && nx_local_line(2)[0] == 'a');
    nx_local_lines(rows);
    assert(rows[2][0] == 'a' && rows[3][1] == '^');
    nx_key(NX_VOL_UP);
    for (int d = 3; d <= 9; ++d) nx_key(NX_DIGIT_0 + d);
    nx_key(NX_DIGIT_1);
    nx_key(NX_DIGIT_0);
    shows(2, "********** ");
    assert(!strncmp(nx_local_line(2), "aDGJMPTW10", 10));
    nx_key(NX_PLAY);
    action(NX_SAVE, 0);
    assert(nx_network_mode() == NX_LAN && !strcmp(nx_wifi_key(), "aDGJMPTW10"));
    connect_from_key_row();
    action(NX_APPLY_NETWORK, NX_WLAN);
    action(NX_SAVE, 0);
    assert(!strcmp(nx_config_text(NX_SSID), "caaA ."));
    assert(!strcmp(nx_wifi_key(), "aDGJMPTW10"));
    nx_key(NX_UP);
    nx_key(NX_UP);
    nx_key(NX_RIGHT);
    assert(!strncmp(nx_local_line(2), "********** ", 11));
    nx_key(NX_DIGIT_3);
    shows(2, "* ");
    assert(!strncmp(nx_local_line(2), "* ", 2));
    nx_key(NX_STOP);
    assert(nx_page() == NX_NETWORK_MENU && !strcmp(nx_wifi_key(), "aDGJMPTW10"));
    nx_key(NX_RIGHT);
    for (int i = 0; i < 8; ++i) nx_key(i % 2 ? NX_DIGIT_3 : NX_DIGIT_2);
    nx_key(NX_PLAY);
    connect_from_key_row();
    assert(!strcmp(nx_wifi_key(), "adadadad"));
    nx_key(NX_UP);
    nx_key(NX_UP);
    nx_key(NX_RIGHT);
    for (int i = 0; i < 64; ++i) nx_key(i % 2 ? NX_DIGIT_3 : NX_DIGIT_2);
    nx_key(NX_DIGIT_3);
    assert(nx_local_line(2)[19] == '*');
    nx_key(NX_DIGIT_2);
    nx_key(NX_DIGIT_3);
    nx_key(NX_PLAY);
    connect_from_key_row();
    assert(strlen(nx_wifi_key()) == 64 && nx_wifi_key()[63] == 'e');
    nx_key(NX_HOME);
    nx_key(NX_DIGIT_1);
    nx_key_up(NX_DIGIT_1);
    shows(6, "Speicherplatz frei");
    nx_key_long(NX_DIGIT_1);
    assert(nx_preset_station(1) == 0);
}

static void wlan_without_driver(void)
{
    unsigned network = init();
    nx_enable_wlan_assistant(0);
    nx_network_result_for(network, NX_NET_UP, "192.0.2.42");
    nx_key(NX_STATIONS_KEY);
    nx_key(NX_PLAY);
    unsigned player = action(NX_OPEN_STREAM, 0);
    nx_player_result_for(player, NX_PLAYING);

    open_network_menu();
    assert(!nx_wlan_scan_available() && !nx_wlan_start_scan());
    nx_key(NX_RIGHT);
    shows(1, "> Modus: LAN");
    shows(6, "WiFi-Treiber fehlt");
    assert(nx_poll() == NX_NONE);
    assert(nx_network_mode() == NX_LAN && nx_network_status() == NX_NET_UP);
    assert(nx_player_status() == NX_PLAYING);
    assert(strcmp(nx_current_ip(), "192.0.2.42") == 0);
    assert(!nx_config_text(NX_SSID)[0] && !nx_wifi_key()[0]);

    nx_key(NX_BACK);
    assert(nx_page() == NX_SETTINGS);
    nx_key(NX_OK);
    assert(nx_page() == NX_NETWORK_MENU);
    nx_key(NX_OK);
    shows(1, "Modus: LAN");
    shows(6, "WiFi-Treiber fehlt");
    assert(!nx_apply_network(NX_WLAN, 1, "Test", "password", "", "", "", ""));
    assert(nx_poll() == NX_NONE && nx_network_status() == NX_NET_UP);
}

static void wlan_with_driver(void)
{
    init();
    nx_enable_wlan_assistant(1);
    open_wlan_draft();
    nx_key(NX_UP);
    shows(5, "> Verbinden");
    nx_key(NX_OK);
    shows(6, "Daten pruefen");
    assert(nx_poll() == NX_NONE);

    nx_key(NX_UP);
    nx_key(NX_UP);
    nx_key(NX_UP);
    shows(3, "> WiFi-Name");
    enter_wlan_name_and_key();
    connect_from_key_row();
    unsigned network = action(NX_APPLY_NETWORK, NX_WLAN);
    action(NX_SAVE, 0);
    assert(nx_dhcp() && nx_network_mode() == NX_WLAN);
    assert(strcmp(nx_config_text(NX_SSID), "0") == 0);
    assert(strcmp(nx_wifi_key(), "zzzzzzzz") == 0 && !nx_config_text(NX_PSK)[0]);
    shows(6, "Wird verbunden");
    nx_network_result_for(network, NX_NET_ERROR, "");
    shows(6, "WiFi: Fehler");
    nx_network_result_for(network, NX_NET_UP, "192.0.2.45");
    shows(6, "WiFi: 192.0.2.45");

    unsigned char record[NX_SETTINGS_BYTES];
    assert(nx_config_export(record, sizeof record) == NX_SETTINGS_BYTES);
    init();
    assert(nx_config_import(record, sizeof record));
    nx_enable_wlan_assistant(0);
    action(NX_SET_VOLUME, -35);
    action(NX_SET_BRIGHTNESS, 60);
    action(NX_APPLY_NETWORK, NX_LAN);
    assert(nx_poll() == NX_NONE && nx_dhcp());
    assert(!nx_config_import(record, sizeof record));
}

static void wlan_scan_flow(void)
{
    unsigned network = init();
    nx_enable_wlan_assistant(1);
    nx_network_result_for(network, NX_NET_UP, "192.0.2.42");
    nx_key(NX_STATIONS_KEY);
    nx_key(NX_PLAY);
    nx_player_result_for(action(NX_OPEN_STREAM, 0), NX_PLAYING);
    open_wlan_draft();
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    unsigned cancelled = action(NX_SCAN_WLAN, 0);
    assert(nx_page() == NX_WLAN_SCAN);
    assert(nx_wlan_scan_pending(cancelled) && !nx_wlan_scan_pending(0));
    shows(6, "Suche laeuft ...");
    nx_key(NX_BACK);
    assert(!nx_wlan_scan_pending(cancelled));
    assert(nx_page() == NX_NETWORK_MENU);
    shows(2, "> WiFi suchen");
    nx_key(NX_RIGHT);
    unsigned request = action(NX_SCAN_WLAN, 0);
    nx_wlan_scan_result(cancelled, 1, NULL, 0);
    nx_wlan_scan_busy(cancelled, 1);
    assert(nx_wlan_scan_pending(request) && !nx_wlan_scan_pending(cancelled));
    shows(6, "Suche laeuft ...");
    nx_wlan_scan_busy(request, 1);
    assert(!nx_wlan_scan_pending(request));
    shows(6, "Bitte erst Stop");
    assert(nx_wlan_scan_status() == NX_SCAN_FAILED);
    nx_key(NX_OK);
    nx_wlan_scan_busy(action(NX_SCAN_WLAN, 0), 0);
    shows(6, "Erst LAN aktivieren");
    nx_key(NX_OK);
    request = action(NX_SCAN_WLAN, 0);
    nx_wlan_scan_result(request, 0, NULL, 0);
    shows(6, "Suche fehlgeschlagen");
    nx_key(NX_OK);
    request = action(NX_SCAN_WLAN, 0);

    const struct nx_wlan_network networks[] = {
        {"Testnetz", 1}, {"Gastnetz", 0}, {"Testnetz", 1}, {"", 0}, {"Name\nmit Umbruch", 0},
    };
    nx_wlan_scan_result(request, 1, networks, sizeof networks / sizeof networks[0]);
    shows(1, "> Testnetz");
    shows(2, "Gastnetz");
    shows(3, "Erneut suchen");
    nx_key(NX_OK);
    assert(nx_page() == NX_EDIT);
    shows(0, "WiFi-Schluessel");
    nx_key(NX_BACK);
    connect_from_key_row();
    shows(6, "Schluessel fehlt");
    assert(nx_poll() == NX_NONE && nx_player_status() == NX_PLAYING);
    assert(nx_network_mode() == NX_LAN && strcmp(nx_current_ip(), "192.0.2.42") == 0);
    nx_key(NX_BACK);
    assert(nx_page() == NX_SETTINGS);
    nx_key(NX_OK);
    shows(1, "> Modus: LAN");
    nx_key(NX_RIGHT);
    nx_key(NX_UP);
    nx_key(NX_RIGHT);
    shows(6, "Daten pruefen"); /* Back discarded both the SSID and the key requirement. */
    assert(nx_poll() == NX_NONE);
}

static void wlan_access_point_selection(void)
{
    static const struct nx_wlan_access_point aps[] = {
        {{0x02, 0x12, 0x34, 0x56, 0x78, 0xab}, 6, 1},
        {{0x02, 0x12, 0x34, 0x56, 0x78, 0xac}, 6, 0},
    };
    unsigned char baseline[NX_SNAPSHOT_BYTES], saved[NX_SNAPSHOT_BYTES];
    init();
    nx_enable_wlan_assistant(1);
    nx_enable_wlan_ap_selection(1);
    assert(nx_apply_network(NX_WLAN, 1, "Heimnetz", "Testschluessel", "", "", "", ""));
    unsigned wlan = action(NX_APPLY_NETWORK, NX_WLAN);
    action(NX_SAVE, 0);
    nx_key(NX_SETTINGS_KEY);
    nx_key(NX_OK);
    shows(3, "WiFi-Name"); /* Selection only becomes available on the connected profile. */
    nx_network_result_for(wlan, NX_NET_UP, "192.0.2.43");
    int size = nx_config_snapshot(baseline, sizeof baseline);
    assert(size > 0);

    nx_key(NX_STATIONS_KEY);
    nx_key(NX_PLAY);
    nx_player_result_for(action(NX_OPEN_STREAM, 0), NX_PLAYING);
    nx_key(NX_SETTINGS_KEY);
    nx_key(NX_OK);
    nx_key(NX_DOWN);
    nx_key(NX_DOWN);
    shows(3, "> Zugangspunkte");
    nx_key(NX_OK);
    assert(nx_page() == NX_WLAN_AP_MENU && nx_poll() == NX_NONE);
    shows(6, "WLAN kurz getrennt");
    nx_key(NX_OK);
    shows(6, "Bitte erst Stop");
    assert(nx_poll() == NX_NONE);
    nx_key(NX_STOP);
    action(NX_STOP_STREAM, 0);
    nx_key(NX_OK);
    unsigned cancelled = action(NX_SCAN_WLAN_APS, 0);
    assert(nx_wlan_ap_pending(cancelled) && !nx_wlan_ap_target(cancelled));
    shows(7, "< Abbrechen");
    nx_key(NX_BACK);
    assert(!nx_wlan_ap_pending(cancelled) && nx_page() == NX_NETWORK_MENU);
    nx_wlan_ap_result(cancelled, NX_WLAN_AP_LIST, aps, 2);

    nx_key(NX_OK);
    nx_key(NX_OK);
    unsigned scan = action(NX_SCAN_WLAN_APS, 0);
    nx_wlan_ap_result(scan, NX_WLAN_AP_LIST, aps, 2);
    shows(1, ">06 02:12:34:56:78:AB");
    shows(2, " 06 02:12:34:56:78:AC");
    shows(6, "Aktuell verbunden");
    nx_key(NX_OK);
    assert(nx_poll() == NX_NONE);

    nx_key(NX_DOWN);
    nx_key(NX_OK);
    unsigned change = action(NX_SELECT_WLAN_AP, 0);
    const struct nx_wlan_access_point *target = nx_wlan_ap_target(change);
    assert(target && target->channel == 6 && !memcmp(target->bssid, aps[1].bssid, 6));
    nx_key(NX_UP);
    assert(nx_wlan_ap_target(change) == target);
    struct nx_wlan_access_point actual = aps[0];
    actual.channel = 11;
    nx_wlan_ap_result(change, NX_WLAN_AP_RESTORED, &actual, 1);
    shows(1, "*11 02:12:34:56:78:AB");
    shows(6, "Altes WLAN wieder da");
    nx_key(NX_OK);
    change = action(NX_SELECT_WLAN_AP, 0);
    nx_wlan_ap_result(change, NX_WLAN_AP_CONNECTED, NULL, 0);
    shows(6, "Wechsel erfolgreich");
    nx_key(NX_UP);
    shows(2, "*06 02:12:34:56:78:AC");
    nx_key(NX_OK);
    change = action(NX_SELECT_WLAN_AP, 0);
    nx_key(NX_BACK);
    nx_wlan_ap_result(change, NX_WLAN_AP_CONNECTED, NULL, 0);
    assert(!nx_wlan_ap_pending(change) && nx_page() == NX_NETWORK_MENU);
    assert(nx_poll() == NX_NONE && nx_network_status() == NX_NET_UP);
    assert(nx_config_snapshot(saved, sizeof saved) == size && !memcmp(saved, baseline, (unsigned)size));
}

static void enter_ipv4(int field, const char *address)
{
    nx_key(NX_DOWN);
    nx_key(NX_RIGHT);
    assert(nx_edit_field() == field);
    for (const char *p = address; *p; ++p) {
        if (*p == '.') {
            nx_key(NX_UP); /* Empty position -> 0 -> decimal point. */
            nx_key(NX_DOWN);
            nx_key(NX_RIGHT);
        } else {
            nx_key(NX_DIGIT_0 + (*p - '0'));
        }
    }
    shows(2, address);
    nx_key(NX_PLAY);
    assert(nx_page() == NX_NETWORK_MENU);
}

static void wlan_scan_with_static_ip(void)
{
    const struct nx_wlan_network networks[] = {{"Testnetz", 1}, {"Gastnetz", 0}};
    unsigned lan = init();
    nx_enable_wlan_assistant(1);
    nx_network_result_for(lan, NX_NET_UP, "192.0.2.42");
    assert(nx_wlan_profile("Testnetz", "Testschluessel", 1));
    action(NX_SAVE, 0);
    open_wlan_draft();
    nx_key(NX_UP);
    nx_key(NX_UP);
    shows(5, "> IP: DHCP");
    nx_key(NX_RIGHT);
    shows(5, "> IP: Fest");
    enter_ipv4(NX_IP, "192.0.2.80");
    enter_ipv4(NX_NETMASK, "255.255.255.0");
    enter_ipv4(NX_GATEWAY, "192.0.2.1");
    enter_ipv4(NX_DNS, "192.0.2.2");
    nx_key(NX_DOWN);
    shows(1, "IP-Adresse");
    shows(2, "Netzmaske");
    shows(3, "Gateway");
    shows(4, "DNS");
    shows(5, "> Verbinden");
    nx_key(NX_DOWN);
    shows(1, "> Modus: WiFi");
    nx_key(NX_DOWN);
    nx_key(NX_RIGHT);
    nx_wlan_scan_result(action(NX_SCAN_WLAN, 0), 1, networks, 2);
    nx_key(NX_LEFT);
    assert(nx_page() == NX_NETWORK_MENU && nx_wlan_scan_status() == NX_SCAN_IDLE);
    shows(2, "> WiFi suchen");
    shows(5, "IP: Fest");

    /* A scan triggered by the web UI must also preserve the draft. */
    assert(nx_wlan_start_scan());
    assert(nx_wlan_scan_status() == NX_SCAN_RUNNING);
    nx_wlan_scan_result(action(NX_SCAN_WLAN, 0), 1, networks, 2);
    nx_key(NX_RIGHT); /* A saved key for this secured network already exists. */
    assert(nx_page() == NX_NETWORK_MENU);
    shows(4, "> WiFi-Schluessel");
    shows(5, "IP: Fest");
    nx_key(NX_UP);
    nx_key(NX_UP);
    nx_key(NX_RIGHT);
    nx_wlan_scan_result(action(NX_SCAN_WLAN, 0), 1, networks, 2);
    nx_key(NX_DOWN);
    nx_key(NX_RIGHT);
    assert(nx_page() == NX_NETWORK_MENU);
    shows(5, "> Verbinden"); /* Open network, past all four IP fields. */
    assert(nx_poll() == NX_NONE && nx_network_mode() == NX_LAN && nx_dhcp());
    assert(!strcmp(nx_current_ip(), "192.0.2.42") && !strcmp(nx_wifi_key(), "Testschluessel"));
    nx_key(NX_RIGHT);
    unsigned wlan = action(NX_APPLY_NETWORK, NX_WLAN);
    action(NX_SAVE, 0);
    assert(!nx_dhcp() && !strcmp(nx_config_text(NX_SSID), "Gastnetz") && !nx_wifi_key()[0]);
    assert(!strcmp(nx_config_text(NX_IP), "192.0.2.80"));
    assert(!strcmp(nx_config_text(NX_NETMASK), "255.255.255.0"));
    assert(!strcmp(nx_config_text(NX_GATEWAY), "192.0.2.1"));
    assert(!strcmp(nx_config_text(NX_DNS), "192.0.2.2"));
    nx_network_result_for(wlan, NX_NET_UP, "192.0.2.80");
    shows(6, "WiFi: 192.0.2.80");
}

static void discard_hidden_wlan_draft(void)
{
    init();
    nx_enable_wlan_assistant(1);
    assert(nx_wlan_profile("Heimnetz", "Testschluessel", 1));
    action(NX_SAVE, 0);
    open_wlan_draft();
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    const struct nx_wlan_network networks[] = {{"Neues Netz", 1}};
    nx_wlan_scan_result(action(NX_SCAN_WLAN, 0), 1, networks, 1);
    nx_key(NX_OK);
    assert(nx_edit_field() == NX_PSK);
    nx_key(NX_DIGIT_2);
    nx_key(NX_PLAY);
    nx_key(NX_UP);
    nx_key(NX_UP);
    nx_key(NX_UP);
    nx_key(NX_OK);
    shows(1, "> Modus: LAN");
    nx_key(NX_UP);
    nx_key(NX_OK);
    action(NX_APPLY_NETWORK, NX_LAN);
    action(NX_SAVE, 0);
    assert(!strcmp(nx_config_text(NX_SSID), "Heimnetz"));
    assert(!strcmp(nx_wifi_key(), "Testschluessel"));

    assert(nx_wlan_start_scan());
    unsigned stale = action(NX_SCAN_WLAN, 0);
    nx_enable_wlan_assistant(0);
    nx_wlan_scan_result(stale, 1, networks, 1);
    assert(nx_page() == NX_NETWORK_MENU && !nx_wlan_scan_count());
    shows(1, "> Modus: LAN");
    assert(!nx_wlan_start_scan());
}

static void playback_shortcut_discards_wlan_draft(void)
{
    init();
    nx_enable_wlan_assistant(1);
    assert(nx_wlan_profile("Heimnetz", "Testschluessel", 1));
    action(NX_SAVE, 0);
    assert(nx_wlan_start_scan());
    unsigned stale = action(NX_SCAN_WLAN, 0);
    nx_key(NX_PLAYER_KEY);
    assert(nx_page() == NX_NOW_PLAYING && nx_poll() == NX_NONE);
    const struct nx_wlan_network networks[] = {{"Neues Netz", 1}};
    nx_wlan_scan_result(stale, 1, networks, 1);
    assert(nx_wlan_scan_count() == 0);

    assert(nx_wlan_start_scan());
    nx_wlan_scan_result(action(NX_SCAN_WLAN, 0), 1, networks, 1);
    nx_key(NX_OK);
    assert(nx_edit_field() == NX_PSK);
    nx_key(NX_DIGIT_2);
    nx_key(NX_PLAYER_KEY);
    assert(nx_page() == NX_NOW_PLAYING && nx_edit_field() == 0 && nx_poll() == NX_NONE);
    assert(nx_network_mode() == NX_LAN);
    assert(!strcmp(nx_config_text(NX_SSID), "Heimnetz"));
    assert(!strcmp(nx_wifi_key(), "Testschluessel"));
}

static void wlan_change_rollback(void)
{
    unsigned char baseline[NX_SETTINGS_BYTES], exported[NX_SETTINGS_BYTES];
    unsigned char snapshot[NX_SNAPSHOT_BYTES], restored[NX_WLAN_SEED_BYTES];
    const unsigned char old_seed[NX_WLAN_SEED_BYTES] = {1};
    const unsigned char new_seed[NX_WLAN_SEED_BYTES] = {2};
    init();
    nx_enable_wlan_assistant(1);
    assert(nx_wlan_set_seed(old_seed));
    assert(nx_apply_network(NX_WLAN, 1, "Heimnetz", "Testschluessel", "", "", "", ""));
    unsigned first = action(NX_APPLY_NETWORK, NX_WLAN);
    action(NX_SAVE, 0);
    assert(!nx_wlan_restore_previous());
    nx_network_result_for(first, NX_NET_UP, "192.0.2.43");
    assert(nx_config_export(baseline, sizeof baseline) == sizeof baseline);

    settings();
    nx_key(NX_RIGHT);
    nx_key(NX_DOWN);
    nx_key(NX_RIGHT);
    unsigned scan = action(NX_SCAN_WLAN, 0);
    const struct nx_wlan_network networks[] = {{"Testnetz", 1}};
    nx_wlan_scan_result(scan, 1, networks, 1);
    assert(!nx_wlan_scan_pending(scan) && nx_network_status() == NX_NET_UP);
    nx_key(NX_RIGHT);
    assert(nx_edit_field() == NX_PSK && !strchr(nx_line(2), '*'));
    for (int digit = NX_DIGIT_2; digit <= NX_DIGIT_9; ++digit) nx_key(digit);
    nx_key(NX_PLAY);
    connect_from_key_row();
    unsigned second = action(NX_APPLY_NETWORK, NX_WLAN);
    action(NX_SAVE, 0);
    assert(!strcmp(nx_config_text(NX_SSID), "Testnetz") && !strcmp(nx_wifi_key(), "adgjmptw"));
    assert(nx_config_export(exported, sizeof exported) == sizeof exported);
    assert(!memcmp(exported, baseline, sizeof baseline));

    /* A replacement request must not overwrite the last working profile. */
    assert(nx_apply_network(NX_WLAN, 0, "Drittes", "AndererKey", "192.0.2.80", "",
                            "255.255.255.0", ""));
    unsigned third = action(NX_APPLY_NETWORK, NX_WLAN);
    action(NX_SAVE, 0);
    nx_network_result_for(second, NX_NET_UP, "192.0.2.44");
    nx_network_result_for(third, NX_NET_UP, "0.0.0.0");
    assert(nx_network_status() == NX_NET_CONNECTING && nx_poll() == NX_NONE);
    assert(nx_wlan_set_seed(new_seed));
    action(NX_SAVE, 0);
    int used = nx_config_snapshot(snapshot, sizeof snapshot);
    assert(used == 2048);
    assert(nx_wlan_restore_previous() && !nx_wlan_restore_previous());
    shows(1, "> Modus: WiFi");
    shows(6, "Altes WiFi verbinden");
    unsigned retry = action(NX_APPLY_NETWORK, NX_WLAN);
    action(NX_SAVE, 0);
    assert(nx_dhcp() && !strcmp(nx_config_text(NX_SSID), "Heimnetz"));
    assert(!strcmp(nx_wifi_key(), "Testschluessel"));
    assert(nx_wlan_get_seed(restored) && !memcmp(restored, new_seed, sizeof new_seed));
    nx_network_result_for(third, NX_NET_UP, "192.0.2.80");
    assert(!nx_current_ip()[0]);
    nx_network_result_for(retry, NX_NET_UP, "192.0.2.43");
    shows(6, "WiFi: 192.0.2.43");
    assert(nx_poll() == NX_NONE);

    /* The mid-switch snapshot must boot into the old WiFi with the new seed. */
    init();
    assert(nx_config_restore(snapshot, used));
    assert(nx_dhcp() && !strcmp(nx_config_text(NX_SSID), "Heimnetz"));
    assert(!strcmp(nx_wifi_key(), "Testschluessel"));
    assert(nx_wlan_get_seed(restored) && !memcmp(restored, new_seed, sizeof new_seed));
}

static void wlan_change_commit(void)
{
    unsigned char old[NX_SETTINGS_BYTES], current[NX_SETTINGS_BYTES];
    init();
    assert(nx_apply_network(NX_WLAN, 1, "Heimnetz", "ErsterKey", "", "", "", ""));
    nx_network_result_for(action(NX_APPLY_NETWORK, NX_WLAN), NX_NET_UP, "192.0.2.43");
    action(NX_SAVE, 0);
    assert(nx_config_export(old, sizeof old) == sizeof old);
    assert(nx_apply_network(NX_WLAN, 1, "Heimnetz", "NeuerKey", "", "", "", ""));
    unsigned changed = action(NX_APPLY_NETWORK, NX_WLAN);
    action(NX_SAVE, 0);
    assert(nx_config_export(current, sizeof current) == sizeof current);
    assert(!memcmp(old, current, sizeof old));
    nx_network_result_for(changed, NX_NET_UP, "192.0.2.44");
    action(NX_SAVE, 0);
    assert(!nx_wlan_restore_previous());
    assert(nx_config_export(current, sizeof current) == sizeof current);
    assert(memcmp(old, current, sizeof old));

    assert(nx_apply_network(NX_WLAN, 1, "Testnetz", "AndererKey", "", "", "", ""));
    assert(nx_apply_network(NX_LAN, 1, "", NULL, "", "", "", ""));
    assert(!nx_wlan_restore_previous() && nx_network_mode() == NX_LAN);
    action(NX_APPLY_NETWORK, NX_LAN);
    action(NX_SAVE, 0);
    init();
    assert(nx_config_import(current, sizeof current));
    assert(!strcmp(nx_wifi_key(), "NeuerKey"));
}

static void discrete_backlight(void)
{
    unsigned char record[NX_SETTINGS_BYTES];
    init();
    assert(nx_config_export(record, sizeof record) == NX_SETTINGS_BYTES);
    nx_use_discrete_brightness();
    assert(nx_brightness() == 50);
    action(NX_SET_BRIGHTNESS, 50);
    settings();
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    shows(2, "Gedimmt");
    nx_key(NX_UP);
    shows(2, "Hell");
    action(NX_SET_BRIGHTNESS, 100);
    action(NX_SAVE, 0);
    nx_key(NX_DOWN);
    nx_key(NX_DOWN);
    shows(2, "Aus");
    action(NX_SET_BRIGHTNESS, 0);
    action(NX_SAVE, 0);
    assert(nx_config_import(record, sizeof record) && nx_brightness() == 50);
    shows(2, "Gedimmt");
}

static void passive_scan_stages_profile_on_lan(void)
{
    unsigned network = init();
    nx_enable_wlan_scan_only();
    nx_network_result_for(network, NX_NET_UP, "192.0.2.42");
    open_wlan_draft();
    shows(6, "Scan / LAN aktiv");
    nx_key(NX_UP);
    shows(5, "> Profil sichern");
    nx_key(NX_DOWN);
    shows(1, "> Modus: WiFi");
    nx_key(NX_DOWN);
    shows(2, "> WiFi suchen");
    nx_key(NX_OK);
    unsigned request = action(NX_SCAN_WLAN, 0);
    const struct nx_wlan_network networks[] = {{"Offenes Testnetz", 0}};
    nx_wlan_scan_result(request, 1, networks, 1);
    shows(1, "> Offenes Testnetz");
    nx_key(NX_OK);
    assert(nx_page() == NX_NETWORK_MENU);
    shows(5, "> Profil sichern");
    nx_key(NX_OK);
    shows(6, "Profil vorgemerkt");
    action(NX_SAVE, 0);
    assert(nx_poll() == NX_NONE);
    assert(!nx_wlan_ready() && nx_network_mode() == NX_LAN);
    assert(strcmp(nx_config_text(NX_SSID), "Offenes Testnetz") == 0);
    assert(strcmp(nx_current_ip(), "192.0.2.42") == 0);

    nx_key(NX_HOME);
    assert(nx_wlan_start_scan());
    request = action(NX_SCAN_WLAN, 0);
    nx_key(NX_BACK);
    nx_wlan_scan_result(request, 1, networks, 1);
    assert(nx_page() == NX_NETWORK_MENU && !nx_wlan_scan_count());
    shows(1, "Modus: WiFi");
    shows(2, "> WiFi suchen");
    nx_key(NX_UP);
    nx_key(NX_RIGHT);
    shows(1, "> Modus: LAN");
    shows(2, "IP: DHCP");
    assert(nx_poll() == NX_NONE);
}

/* Reconstruct the original on-wire CRC from public station data. Every
 * check also primes the cache for the following edit or restore. */
static unsigned check_station_revision(void)
{
    uint32_t crc = UINT32_MAX;
    for (int i = 0; i < nx_station_count(); ++i) {
        struct nx_station_entry entry = {0};
        strcpy(entry.name, nx_station_name(i));
        strcpy(entry.url, nx_station_saved_url(i));
        const unsigned char *data = (const unsigned char *)&entry;
        for (unsigned j = 0; j < sizeof entry; ++j) {
            crc ^= data[j];
            for (unsigned bit = 0; bit < 8; ++bit)
                crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
        }
    }
    unsigned revision = crc ^ UINT32_MAX;
    assert(nx_station_revision() == revision);
    assert(nx_station_revision() == revision);
    return revision;
}

static void station_revisions(void)
{
    unsigned char record[NX_SNAPSHOT_BYTES], legacy[NX_SETTINGS_BYTES];
    init();
    unsigned factory = check_station_revision();
    assert(nx_config_export(legacy, sizeof legacy) == NX_SETTINGS_BYTES);
    int last = nx_station_count();
    assert(nx_station_add("Added", "http://example.test/one"));
    check_station_revision();
    assert(nx_station_edit(last, "Renamed", "http://example.test/one"));
    check_station_revision();
    assert(nx_station_edit(last, "Renamed", "http://example.test/two"));
    check_station_revision();
    assert(nx_station_move(last, 0));
    unsigned moved = check_station_revision();
    int size = nx_config_snapshot(record, sizeof record);
    assert(size > 0 && nx_set_brightness(20));
    assert(check_station_revision() == moved);
    assert(nx_station_delete(0));
    assert(check_station_revision() == factory);
    assert(nx_station_import(NULL, 0));
    assert(check_station_revision() == 0);
    assert(nx_config_restore(record, (unsigned)size));
    assert(check_station_revision() == moved);
    assert(nx_config_import(legacy, sizeof legacy));
    assert(check_station_revision() == factory);
}

static void snapshot_round_trip(void)
{
    unsigned char record[NX_SNAPSHOT_BYTES], restored_seed[NX_WLAN_SEED_BYTES];
    const unsigned char seed[NX_WLAN_SEED_BYTES] = {0x64, 0x7f, 0x86};
    init();
    int station = nx_station_count();
    assert(nx_station_add("Eigener Sender", "http://192.0.2.1:8000/radio.mp3"));
    assert(nx_preset_assign(3, station) && nx_set_brightness(70) && nx_set_volume(-48));
    assert(nx_wlan_set_seed(seed));
    assert(nx_apply_network(NX_LAN, 0, "", "", "192.0.2.80", "192.0.2.1", "255.255.255.0", ""));
    assert(nx_apply_network(NX_WLAN, 1, "Testnetz", "Testschluessel", "", "", "", ""));
    int used = nx_config_snapshot(record, sizeof record);
    assert(used == 2048);

    init();
    record[2000] ^= 0x80;
    assert(!nx_config_restore(record, used) && nx_station_count() == station);
    record[2000] ^= 0x80;
    assert(nx_config_restore(record, used));
    assert(nx_wlan_get_seed(restored_seed) && !memcmp(seed, restored_seed, sizeof seed));
    assert(nx_network_mode() == NX_WLAN && nx_dhcp() && nx_brightness() == 70 && nx_volume() == -48);
    assert(strcmp(nx_wifi_key(), "Testschluessel") == 0);
    assert(nx_preset_station(3) == station);
    assert(strcmp(nx_station_name(station), "Eigener Sender") == 0);
    assert(strcmp(nx_station_url(station), "http://192.0.2.1:8000/radio.mp3") == 0);
    const char *sunshine = "http://stream.sunshine-live.de/live/mp3-192";
    assert(!strcmp(nx_station_url(5), "http://stream.sunshine-live.de/live/mp3-128"));
    assert(nx_station_add("Eigener 192er", sunshine));
    assert(!strcmp(nx_station_url(station + 1), sunshine));

    nx_wlan_fallback_to_lan();
    assert(!strcmp(nx_station_url(5), sunshine));
    assert(nx_network_mode() == NX_LAN && !nx_dhcp());
    assert(strcmp(nx_config_text(NX_IP), "192.0.2.80") == 0);
    assert(strcmp(nx_config_text(NX_SSID), "Testnetz") == 0);
}

static void mqtt_scene(void)
{
    unsigned char record[NX_SNAPSHOT_BYTES];
    init();
    nx_use_fine_brightness();
    action(NX_SET_BRIGHTNESS, 60);
    assert(nx_set_volume(-35) && nx_set_brightness(100));
    action(NX_SET_BRIGHTNESS, 100);
    action(NX_SAVE, 0);
    assert(nx_mqtt_control(NX_MQTT_PLAY, 1, 40, 20, 0) == NX_MQTT_EMPTY_PRESET);
    assert(nx_volume() == -35 && nx_brightness() == 100 && nx_poll() == NX_NONE);

    assert(nx_preset_assign(1, 5) && nx_station_move(5, 0));
    action(NX_SAVE, 0);
    assert(nx_mqtt_control(NX_MQTT_PLAY, 1, 40, 20, 2) == NX_MQTT_INVALID);
    assert(nx_player_status() == NX_STOPPED && nx_poll() == NX_NONE);
    assert(nx_mqtt_control(NX_MQTT_PLAY, 1, 40, 20, 0) == NX_MQTT_OK);
    assert(nx_player_status() == NX_OPENING && nx_active_station() == 0);
    assert(nx_volume_percent() == 40 && nx_brightness() == 20 && !nx_muted());
    action(NX_SET_VOLUME, -42);
    action(NX_SET_BRIGHTNESS, 20);
    unsigned play = action(NX_OPEN_STREAM, 0);
    assert(!strcmp(nx_action_url(), "http://stream.sunshine-live.de/live/mp3-192"));
    assert(play == nx_player_request() && nx_poll() == NX_NONE);
    nx_player_result_for(play, NX_PLAYING);

    assert(nx_mqtt_control(NX_MQTT_PLAY, 1, 20, 55, 1) == NX_MQTT_OK);
    assert(nx_player_request() == play && nx_player_status() == NX_PLAYING);
    assert(nx_muted() && nx_volume_percent() == 20 && nx_brightness() == 60);
    action(NX_SET_VOLUME, -120);
    action(NX_SET_BRIGHTNESS, 60);
    assert(nx_poll() == NX_NONE);
    nx_key(NX_VOL_UP);
    action(NX_SET_VOLUME, -120);
    action(NX_SAVE, 0);
    assert(nx_volume() == -50 && nx_muted());
    assert(nx_mqtt_control(NX_MQTT_STOP, -1, 5, 0, 0) == NX_MQTT_OK);
    action(NX_STOP_STREAM, 0);
    action(NX_SET_VOLUME, -58);
    action(NX_SET_BRIGHTNESS, 0);
    assert(nx_poll() == NX_NONE);
    nx_use_discrete_brightness();
    action(NX_SET_BRIGHTNESS, 0);
    assert(nx_mqtt_control(NX_MQTT_SET, -1, -1, 28, -1) == NX_MQTT_OK);
    action(NX_SET_BRIGHTNESS, 50);
    assert(nx_poll() == NX_NONE);
    int size = nx_config_snapshot(record, sizeof record);
    init();
    assert(size == 2048 && nx_config_restore(record, (unsigned)size));
    assert(nx_volume() == -50 && nx_brightness() == 100 && !nx_muted());
    assert(nx_preset_station(1) == 0 && !strcmp(nx_station_name(0), "Sunshine Live"));
}

static void mqtt_snapshot(void)
{
    unsigned char record[NX_SNAPSHOT_BYTES], older[NX_SNAPSHOT_BYTES];
    init();
    assert(nx_mqtt_config()->port == NX_MQTT_DEFAULT_PORT && !nx_mqtt_config()->enabled);
    assert(nx_config_snapshot(older, sizeof older) == 2048 && older[4] == 3);
    struct nx_mqtt_config broker = {.host = "mqtt://broker.local", .enabled = 1};
    assert(!nx_mqtt_configure(&broker) && nx_mqtt_revision() == 0 && nx_poll() == NX_NONE);
    strcpy(broker.host, "192.0.2.35");
    strcpy(broker.password, "0123456789012345678901234567890123456789012345678901234567890123");
    assert(!nx_mqtt_configure(&broker) && nx_poll() == NX_NONE);
    strcpy(broker.username, "opennoxon");
    assert(nx_mqtt_configure(&broker));
    action(NX_SAVE, 0);
    assert(nx_mqtt_config()->port == NX_MQTT_DEFAULT_PORT && nx_mqtt_revision() == 1);
    assert(nx_mqtt_configure(&broker) && nx_mqtt_revision() == 1 && nx_poll() == NX_NONE);

    struct nx_clock_config clock = *nx_clock_config();
    clock.ntp = 0;
    assert(nx_clock_configure(&clock, "06:45"));
    assert(nx_station_add("Station Seven", "http://example.test/stream"));
    assert(nx_preset_assign(5, 6));
    int size = nx_config_snapshot(record, sizeof record);
    assert(size == 2048 && record[4] == 5);
    init();
    assert(nx_config_restore(record, (unsigned)size));
    const struct nx_mqtt_config *saved = nx_mqtt_config();
    assert(saved->enabled && saved->port == NX_MQTT_DEFAULT_PORT && nx_mqtt_revision() == 1);
    assert(!strcmp(saved->host, broker.host) && !strcmp(saved->username, broker.username));
    assert(!strcmp(saved->password, broker.password));
    assert(!strcmp(nx_clock_time(), "06:45") && nx_preset_station(5) == 6);

    broker.port = 65535;
    broker.enabled = 0;
    assert(nx_mqtt_configure(&broker));
    while (nx_station_count() < NX_STATION_LIMIT)
        assert(nx_station_add("Added", "http://example.test/more"));
    size = nx_config_snapshot(record, sizeof record);
    assert(size == NX_SNAPSHOT_BYTES && record[4] == 5);
    init();
    record[2048] ^= 0x80;
    assert(!nx_config_restore(record, (unsigned)size) && nx_mqtt_revision() == 0);
    record[2048] ^= 0x80;
    assert(nx_config_restore(record, (unsigned)size));
    assert(nx_mqtt_config()->port == 65535 && !nx_mqtt_config()->enabled);
    assert(!strcmp(nx_mqtt_config()->password, broker.password) && nx_station_count() == NX_STATION_LIMIT);
    assert(nx_config_restore(older, 2048) && nx_mqtt_revision() == 2);
    assert(nx_mqtt_config()->port == NX_MQTT_DEFAULT_PORT && !nx_mqtt_config()->host[0]);
    assert(!nx_mqtt_config()->username[0] && !nx_mqtt_config()->password[0]);
}

static void expanded_presets_and_clock_play(void)
{
    unsigned char legacy[NX_SNAPSHOT_BYTES], upgraded[NX_SNAPSHOT_BYTES];
    init();
    assert(nx_preset_assign(1, 0));
    int old_size = nx_config_snapshot(legacy, sizeof legacy);
    assert(old_size == 2048 && legacy[4] == 3);
    assert(nx_preset_assign(9, 5));
    assert(nx_favorite_set(5, 1));
    assert(nx_station_move(5, 2));
    assert(nx_preset_station(9) == 2 && nx_favorite(2));
    int size = nx_config_snapshot(upgraded, sizeof upgraded);
    assert(size == 2048 && upgraded[4] == 7);
    init();
    assert(nx_config_restore(upgraded, (unsigned)size));
    assert(nx_preset_station(1) == 0 && nx_preset_station(9) == 2 && nx_favorite(2));
    assert(nx_config_restore(legacy, (unsigned)old_size));
    assert(nx_preset_station(1) == 0 && nx_preset_station(9) == -1 && !nx_favorites());

    init();
    assert(nx_preset_assign(9, 5));
    assert(nx_preset_assign(1, 0));
    assert(nx_preset_assign(2, 1));
    action(NX_SAVE, 0);
    nx_key(NX_SETTINGS_KEY);
    nx_key(NX_DIGIT_9);
    nx_key_up(NX_DIGIT_9);
    unsigned request = action(NX_OPEN_STREAM, 5);
    nx_player_result_for(request, NX_PLAYING);
    nx_key(NX_INFO_KEY);
    assert(nx_page() == NX_CLOCK_INFO && nx_player_request() == request);
    nx_key(NX_STOP);
    action(NX_STOP_STREAM, 0);
    assert(nx_page() == NX_CLOCK_INFO && nx_player_status() == NX_STOPPED);
    nx_key(NX_PLAY);
    assert(nx_page() == NX_CLOCK_INFO && nx_player_status() == NX_OPENING);
    action(NX_OPEN_STREAM, 5);
    nx_key(NX_PRESET_2);
    nx_key_up(NX_PRESET_2);
    assert(nx_page() == NX_CLOCK_INFO && nx_player_status() == NX_OPENING);
    action(NX_OPEN_STREAM, 1);
    nx_key(NX_HOME);
    nx_key(NX_PLAY);
    assert(nx_page() == NX_ALARMS);
    const struct nx_alarm alarm = {.station = 5, .minute = 300, .volume = 40, .brightness = 20};
    assert(nx_alarm_configure(1, &alarm));
    action(NX_SAVE, 0);
    nx_key(NX_PRESET_1);
    assert(nx_poll() == NX_NONE);
    nx_key_long(NX_PRESET_1);
    nx_key_up(NX_PRESET_1);
    assert(nx_alarm_at(1)->enabled && nx_page() == NX_ALARMS);
    action(NX_SAVE, 0);
    assert(nx_poll() == NX_NONE);
    nx_key(NX_DIGIT_1);
    nx_key_up(NX_DIGIT_1);
    action(NX_OPEN_STREAM, 0);
    assert(nx_page() == NX_NOW_PLAYING);
}

static void standby_and_alarm(void)
{
    unsigned network = init();
    nx_network_result_for(network, NX_NET_UP, "192.0.2.1");
    nx_input_time(1000);
    const struct nx_clock_config clock = {.server = "pool.ntp.org", .offset = 60};
    const struct nx_alarm alarm = {
        .station = 5, .enabled = 1, .minute = 7 * 60, .volume = 40, .brightness = 20
    };
    assert(nx_clock_configure(&clock, "06:58"));
    assert(nx_alarm_configure(1, &alarm));
    assert(nx_set_saver_seconds(5));
    action(NX_SAVE, 0);

    assert(nx_play_station(1));
    unsigned request = action(NX_OPEN_STREAM, 1);
    nx_player_result_for(request, NX_PLAYING);
    nx_key(NX_STATIONS_KEY);
    nx_key(NX_DOWN);
    nx_key(NXK_POWER);
    action(NX_STOP_STREAM, 0);
    action(NX_SET_BRIGHTNESS, 0);
    nx_player_result_for(request, NX_PLAYING);
    nx_key_long(NXK_POWER);
    nx_key_up(NXK_POWER);
    nx_key(NX_PLAY);
    assert(nx_page() == NX_STANDBY && nx_player_status() == NX_STOPPED);
    assert(nx_poll() == NX_NONE);

    assert(nx_set_brightness(70));
    action(NX_SAVE, 0);
    nx_input_time(61000);
    assert(!strcmp(nx_clock_time(), "06:59"));
    assert(nx_page() == NX_STANDBY && nx_network_status() == NX_NET_UP);
    assert(nx_poll() == NX_NONE);

    nx_key(NXK_POWER);
    action(NX_SET_BRIGHTNESS, 70);
    assert(nx_page() == NX_NOW_PLAYING && nx_player_status() == NX_STOPPED);
    assert(nx_poll() == NX_NONE);
    nx_key(NX_PLAY);
    action(NX_OPEN_STREAM, 1);
    nx_key(NXK_POWER);
    action(NX_STOP_STREAM, 0);
    action(NX_SET_BRIGHTNESS, 0);

    assert(nx_input_time(121000));
    assert(!strcmp(nx_clock_time(), "07:00"));
    assert(nx_page() == NX_NOW_PLAYING && nx_player_status() == NX_OPENING);
    action(NX_SET_VOLUME, -42);
    action(NX_SET_BRIGHTNESS, 20);
    request = action(NX_OPEN_STREAM, 5);
    nx_player_result_for(request, NX_PLAYING);
    nx_input_time(421000);
    assert(nx_backlight_level() == 20 && nx_player_status() == NX_PLAYING);
    nx_key(NX_STOP);
    action(NX_STOP_STREAM, 0);
    nx_input_time(431000);
    assert(nx_backlight_level() == 20 && nx_page() == NX_CLOCK_INFO);
    nx_key(NXK_POWER);
    action(NX_SET_BRIGHTNESS, 70);
    nx_key_long(NXK_POWER);
    nx_key_up(NXK_POWER);
    assert(nx_page() == NX_CLOCK_INFO && nx_player_status() == NX_STOPPED);
    shows(3, "07:05");
    nx_key(NX_INFO_KEY);
    assert(nx_page() == NX_NOW_PLAYING && nx_poll() == NX_NONE);
    nx_key(NXK_POWER);
    action(NX_SET_BRIGHTNESS, 0);
    nx_key(NXK_POWER);
    action(NX_SET_BRIGHTNESS, 70);
    assert(nx_poll() == NX_NONE);
}

static void timed_alarm_returns_to_clock(void)
{
    uint32_t start = UINT32_MAX - 90000u;
    init();
    nx_input_time(start);
    const struct nx_clock_config clock = {.server = "pool.ntp.org", .offset = 60};
    const struct nx_alarm alarm = {
        .station = 5, .enabled = 1, .minute = 7 * 60, .volume = 40, .brightness = 20, .duration = 1
    };
    assert(nx_clock_configure(&clock, "06:59"));
    assert(nx_alarm_configure(1, &alarm));
    assert(nx_set_saver_seconds(2) && nx_set_saver_brightness(10));
    action(NX_SAVE, 0);

    assert(nx_input_time(start + 2000u) && nx_page() == NX_CLOCK_INFO);
    action(NX_SET_BRIGHTNESS, 10);
    assert(nx_input_time(start + 60000u) && nx_page() == NX_CLOCK_INFO);
    action(NX_SET_VOLUME, -42);
    action(NX_SET_BRIGHTNESS, 20);
    unsigned request = action(NX_OPEN_STREAM, 5);
    nx_player_result_for(request, NX_PLAYING);
    assert(nx_set_brightness(70));
    action(NX_SAVE, 0);
    nx_key(NX_STATIONS_KEY);
    assert(nx_page() == NX_STATIONS && nx_backlight_level() == 20 && nx_poll() == NX_NONE);
    nx_input_time(start + 119999u);
    assert(nx_page() == NX_CLOCK_INFO && nx_backlight_level() == 20 && nx_player_request() == request);

    assert(nx_input_time(start + 120000u) && nx_page() == NX_CLOCK_INFO);
    assert(!strcmp(nx_clock_time(), "07:01") && nx_player_status() == NX_STOPPED);
    action(NX_STOP_STREAM, 0);
    action(NX_SET_BRIGHTNESS, 70);
    assert(nx_poll() == NX_NONE);
    nx_input_time(start + 121999u);
    assert(nx_backlight_level() == 70 && nx_poll() == NX_NONE);
    assert(nx_input_time(start + 122000u) && nx_page() == NX_CLOCK_INFO);
    action(NX_SET_BRIGHTNESS, 10);
    nx_key(NXK_POWER);
    assert(nx_page() == NX_STANDBY);
    action(NX_SET_BRIGHTNESS, 0);
    assert(nx_poll() == NX_NONE);
}

static void alarm_duration_menu_and_snapshot(void)
{
    unsigned char legacy[NX_SNAPSHOT_BYTES];
    unsigned char saved[NX_SNAPSHOT_BYTES];
    init();
    uint32_t start = UINT32_MAX - 1000u;
    nx_input_time(start);
    assert(nx_set_saver_seconds(2));
    action(NX_SAVE, 0);
    int legacy_size = nx_config_snapshot(legacy, sizeof legacy);
    assert(legacy_size == 2048 && legacy[4] == 7);
    nx_key(NX_PLAY);
    nx_key(NX_PLAY);
    assert(nx_page() == NX_ALARM_EDIT);
    nx_key(NX_UP);
    shows(5, "Dauer");
    shows(5, "Unbegrenzt");
    nx_key(NX_DIGIT_1);
    nx_key(NX_DIGIT_4);
    nx_key(NX_DIGIT_4);
    nx_key(NX_DIGIT_0);
    shows(5, "1440");
    nx_input_time(start + 1999u);
    assert(nx_alarm_at(1)->duration == 0 && nx_poll() == NX_NONE);
    assert(nx_input_time(start + 2000u));
    action(NX_SAVE, 0);
    assert(nx_page() == NX_ALARM_EDIT && nx_alarm_at(1)->duration == NX_ALARM_MAX_DURATION_MINUTES);
    nx_key(NX_BACK);
    nx_key(NX_BACK);
    assert(nx_page() == NX_ALARMS && nx_alarm_at(1)->duration == NX_ALARM_MAX_DURATION_MINUTES);
    assert(nx_poll() == NX_NONE);
    struct nx_alarm invalid = *nx_alarm_at(1);
    ++invalid.duration;
    assert(!nx_alarm_configure(1, &invalid));
    int size = nx_config_snapshot(saved, sizeof saved);
    assert(size == legacy_size && saved[4] == 7);
    assert(nx_config_restore(legacy, (unsigned)legacy_size));
    assert(nx_alarm_at(1)->duration == 0);
    assert(nx_config_restore(saved, (unsigned)size));
    assert(nx_alarm_at(1)->duration == NX_ALARM_MAX_DURATION_MINUTES);

    struct nx_alarm last = *nx_alarm_at(NX_ALARM_COUNT);
    last.duration = 5;
    assert(nx_alarm_configure(NX_ALARM_COUNT, &last));
    while (nx_station_count() < NX_STATION_LIMIT)
        assert(nx_station_add("Test", "http://example.test/stream"));
    size = nx_config_snapshot(saved, sizeof saved);
    assert(size == NX_SNAPSHOT_BYTES && saved[4] == 7);
    init();
    assert(nx_config_restore(saved, (unsigned)size));
    assert(nx_alarm_at(1)->duration == NX_ALARM_MAX_DURATION_MINUTES);
    assert(nx_alarm_at(NX_ALARM_COUNT)->duration == 5);
}

static void alarm_time_autosaves_when_complete(void)
{
    init();
    nx_input_time(1000);
    const struct nx_clock_config clock = {.server = "pool.ntp.org", .offset = 60};
    const struct nx_alarm alarm = {.station = 5, .enabled = 1, .minute = 7 * 60, .volume = 40, .brightness = 20};
    assert(nx_clock_configure(&clock, "07:59"));
    assert(nx_alarm_configure(1, &alarm));
    action(NX_SAVE, 0);
    nx_key(NX_PLAY);
    nx_key(NX_PLAY);
    nx_key(NX_DOWN);
    nx_input_time(60000);
    nx_key(NX_DIGIT_0);
    nx_key(NX_DIGIT_8);
    nx_input_time(61000);
    assert(nx_player_status() == NX_STOPPED && nx_alarm_at(1)->minute == alarm.minute);
    assert(nx_poll() == NX_NONE);
    nx_key(NX_DIGIT_3);
    nx_key(NX_DIGIT_0);
    assert(nx_alarm_at(1)->minute == 8 * 60 + 30);
    action(NX_SAVE, 0);

    nx_key(NX_UP);
    nx_key(NX_DIGIT_1);
    nx_key(NX_DIGIT_4);
    nx_key(NX_DIGIT_6);
    nx_key(NX_DIGIT_0);
    assert(nx_alarm_at(1)->minute == 8 * 60 + 30 && nx_poll() == NX_NONE);

    nx_key(NX_DOWN);
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    nx_key(NX_UP);
    struct nx_alarm web = *nx_alarm_at(1);
    web.brightness = 90;
    assert(nx_alarm_configure(1, &web));
    action(NX_SAVE, 0);
    nx_key(NX_INFO_KEY);
    assert(nx_page() == NX_CLOCK_INFO && nx_alarm_at(1)->volume == 45 && nx_alarm_at(1)->brightness == 90);
    action(NX_SAVE, 0);
    assert(nx_input_time(1861000) && nx_player_status() == NX_OPENING);
}

static void alarm_keeps_stream_request_when_editing_source(void)
{
    init();
    nx_input_time(1000);
    const struct nx_clock_config clock = {.server = "pool.ntp.org", .offset = 60};
    const struct nx_alarm alarm = {.station = 0, .enabled = 1, .minute = 7 * 60, .volume = 40, .brightness = 20};
    assert(nx_clock_configure(&clock, "06:59"));
    assert(nx_alarm_configure(1, &alarm));
    action(NX_SAVE, 0);
    nx_key(NX_PLAY);
    nx_key(NX_PLAY);
    for (unsigned row = 0; row < 3; ++row) nx_key(NX_DOWN);
    nx_key(NX_OK);
    nx_input_time(60000);
    nx_key(NX_DOWN);
    assert(nx_alarm_at(1)->station == 0);

    assert(nx_input_time(61000) && nx_player_status() == NX_OPENING);
    assert(nx_page() == NX_NOW_PLAYING && nx_alarm_at(1)->station == NX_ALARM_TONE_STATION);
    action(NX_SET_VOLUME, -42);
    action(NX_SET_BRIGHTNESS, 20);
    unsigned request = action(NX_OPEN_STREAM, 0);
    assert(nx_alarm_stream_request(request));
    action(NX_SAVE, 0);
}

static void select_wake_tone_with_keys(void)
{
    unsigned char saved[NX_SNAPSHOT_BYTES];
    init();
    nx_key(NX_PLAY);
    nx_key(NX_PLAY);
    assert(nx_page() == NX_ALARM_EDIT);
    assert(nx_alarm_at(1)->station == -1 && nx_poll() == NX_NONE);
    nx_key(NX_PLAY); /* Enable the alarm. */
    assert(nx_alarm_at(1)->enabled);
    action(NX_SAVE, 0);
    for (unsigned row = 0; row < 3; ++row) nx_key(NX_DOWN);
    shows(4, "Quelle");
    nx_key(NX_PLAY);
    nx_key(NX_DOWN); /* Wrap from the first station to the tone. */
    shows(4, "Weckton");
    nx_key(NX_BACK);
    action(NX_SAVE, 0);
    nx_key(NX_BACK);
    assert(nx_page() == NX_ALARMS && nx_alarm_at(1)->enabled);
    assert(nx_alarm_at(1)->station == NX_ALARM_TONE_STATION);

    assert(nx_station_move(0, 1));
    int size = nx_config_snapshot(saved, sizeof saved);
    assert(size == 2048);
    init();
    assert(nx_config_restore(saved, (unsigned)size));
    assert(nx_alarm_at(1)->enabled && nx_alarm_at(1)->station == NX_ALARM_TONE_STATION);
}

static void saver_backlight(void)
{
    unsigned char legacy[NX_SNAPSHOT_BYTES];
    unsigned char saved[NX_SNAPSHOT_BYTES];

    init();
    assert(nx_saver_brightness() == 100);
    nx_use_fine_brightness();
    action(NX_SET_BRIGHTNESS, 60);
    assert(nx_set_brightness(80) && nx_set_saver_seconds(2));
    action(NX_SET_BRIGHTNESS, 80);
    action(NX_SAVE, 0);
    int legacy_size = nx_config_snapshot(legacy, sizeof legacy);
    assert(legacy_size > 0 && legacy[4] == 7);
    assert(nx_set_saver_brightness(33));
    action(NX_SAVE, 0);
    int saved_size = nx_config_snapshot(saved, sizeof saved);
    assert(saved_size == legacy_size && saved[4] == 7);
    assert(nx_config_restore(legacy, (unsigned)legacy_size));
    assert(nx_saver_seconds() == 2 && nx_saver_brightness() == 100);
    assert(nx_config_restore(saved, (unsigned)saved_size));
    assert(nx_saver_seconds() == 2 && nx_saver_brightness() == 33);
    action(NX_SET_VOLUME, -35);
    action(NX_SET_BRIGHTNESS, 80);
    action(NX_APPLY_NETWORK, NX_LAN);

    nx_input_time(100);
    assert(nx_play_station(1));
    unsigned request = action(NX_OPEN_STREAM, 1);
    nx_player_result_for(request, NX_PLAYING);
    nx_key(NX_INFO_KEY);
    assert(nx_input_time(2100));
    action(NX_SET_BRIGHTNESS, 30);
    assert(nx_page() == NX_CLOCK_INFO && nx_backlight_level() == 30 && nx_brightness() == 80);
    assert(nx_player_request() == request && nx_player_status() == NX_PLAYING);

    nx_key(NX_VOL_DOWN);
    action(NX_SET_VOLUME, -36);
    action(NX_SET_BRIGHTNESS, 80);
    action(NX_SAVE, 0);
    assert(nx_page() == NX_CLOCK_INFO && nx_backlight_level() == 80);
    assert(!nx_input_time(4099) && nx_poll() == NX_NONE);
    assert(nx_input_time(4100));
    action(NX_SET_BRIGHTNESS, 30);
    nx_key(NX_BACK);
    action(NX_SET_BRIGHTNESS, 80);
    assert(nx_page() == NX_NOW_PLAYING && nx_player_request() == request);

    assert(nx_set_saver_brightness(0));
    action(NX_SAVE, 0);
    assert(nx_input_time(6100));
    action(NX_SET_BRIGHTNESS, 0);
    assert(nx_backlight_level() == 0 && nx_brightness() == 80);
    assert(nx_set_saver_brightness(100));
    action(NX_SET_BRIGHTNESS, 80);
    action(NX_SAVE, 0);
    nx_input_time(8100);
    assert(nx_backlight_level() == 80 && nx_poll() == NX_NONE);
    assert(!nx_set_saver_brightness(101));
    assert(nx_saver_brightness() == 100);
}

static void tone_settings(void)
{
    init();
    assert(!nx_bass() && !nx_treble());
    unsigned char legacy[NX_SNAPSHOT_BYTES], saved[NX_SNAPSHOT_BYTES];
    int legacy_size = nx_config_snapshot(legacy, sizeof legacy);
    assert(legacy_size > 0);
    assert(nx_play_station(1));
    unsigned request = action(NX_OPEN_STREAM, 1);
    nx_player_result_for(request, NX_PLAYING);

    settings();
    nx_key(NX_UP);
    nx_key(NX_PLAY);
    assert(nx_page() == NX_TONE_MENU);
    shows(2, "Normal");
    shows(3, "0 dB");
    nx_key(NX_OK);
    nx_key(NX_DOWN);
    shows(2, "Techno");
    assert(nx_bass() == 4 && nx_treble() == 2);
    action(NX_SET_TONE, 0);
    action(NX_SAVE, 0);
    nx_key(NX_DOWN);
    shows(2, "Rock");
    assert(nx_bass() == 2 && nx_treble() == 3);
    nx_key(NX_DOWN);
    shows(2, "Klassik");
    assert(nx_bass() == 0 && nx_treble() == 1);
    nx_key(NX_DOWN);
    shows(2, "Normal");
    assert(!nx_bass() && !nx_treble());
    nx_key(NX_OK);
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    for (int i = 0; i < 8; ++i) nx_key(NX_DOWN);
    shows(3, "-6 dB");
    shows(2, "Individuell");
    nx_key(NX_BACK);
    nx_key(NX_DOWN);
    nx_key(NX_RIGHT);
    for (int i = 0; i < 8; ++i) nx_key(NX_UP);
    shows(4, "+6 dB");
    nx_key(NX_PLAY);
    nx_key(NX_BACK);
    assert(nx_page() == NX_SETTINGS);
    assert(nx_bass() == -6 && nx_treble() == 6);
    assert(!nx_set_tone(-7, 0) && !nx_set_tone(0, 7));
    assert(nx_bass() == -6 && nx_treble() == 6);
    action(NX_SET_TONE, 0);
    action(NX_SAVE, 0);
    assert(nx_poll() == NX_NONE);
    assert(nx_player_request() == request && nx_player_status() == NX_PLAYING);

    int saved_size = nx_config_snapshot(saved, sizeof saved);
    assert(saved_size > 0 && saved[4] == 7);
    init();
    assert(nx_config_restore(saved, (unsigned)saved_size));
    assert(nx_bass() == -6 && nx_treble() == 6);
    action(NX_SET_VOLUME, -35);
    action(NX_SET_TONE, 0);
    assert(nx_config_restore(legacy, (unsigned)legacy_size));
    assert(!nx_bass() && !nx_treble());
    action(NX_SET_VOLUME, -35);
    action(NX_SET_TONE, 0);
}

int main(void)
{
    language_menu();
    stations_and_audio();
    remote_shortcuts();
    presets_and_keys();
    holding_a_filled_preset_stores_the_playing_stream();
    config_api();
    config_editing_and_storage();
    remote_text_input();
    wlan_without_driver();
    wlan_with_driver();
    wlan_scan_flow();
    wlan_access_point_selection();
    wlan_scan_with_static_ip();
    discard_hidden_wlan_draft();
    playback_shortcut_discards_wlan_draft();
    wlan_change_rollback();
    wlan_change_commit();
    passive_scan_stages_profile_on_lan();
    station_revisions();
    snapshot_round_trip();
    discrete_backlight();
    mqtt_scene();
    mqtt_snapshot();
    expanded_presets_and_clock_play();
    standby_and_alarm();
    timed_alarm_returns_to_clock();
    alarm_duration_menu_and_snapshot();
    alarm_time_autosaves_when_complete();
    alarm_keeps_stream_request_when_editing_source();
    select_wake_tone_with_keys();
    saver_backlight();
    tone_settings();
    puts("openNoxon native UI tests passed");
    return 0;
}
