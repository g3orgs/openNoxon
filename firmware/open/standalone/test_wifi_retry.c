/* Host only. Exercise the radio scheduler, UI request queue, web seed path,
 * settings snapshots and real nonce derivation with fake network and NOR.
 * Link with -ffunction-sections -fdata-sections -Wl,--gc-sections. */
#define NX_BOARD_WPA2
#define NX_BOARD_WLAN_FW_DIAG
#define NX_BOARD_WEB
#include "radio.c"
#include <assert.h>
#include <stdio.h>

static const struct nx_board board = {.mac = {2,0,0,0,0,1}};
static const uint8_t station[6] = {2,0,0,0,0,2};
static const uint8_t bssid[2][6] = {{2,0,0,0,0,3}, {2,0,0,0,0,4}};
static const uint8_t stored[32] = {1,2,3}, zero[32] = {0};
static uint8_t nonces[4][32], successors[4][32];
static unsigned scans, candidates, opens, saves, failed_save, leases, request;
static unsigned ap_scans, connected_ap;
static bool original_ap_missing, selected_ap_missing;
static bool linked, wireless, active;
static enum nx_wlan_link_state step;
static uint32_t now;
static bool cck_tx;
static bool retry_same;
static unsigned slices, cold_scans, polls, rx;
static int slice_result;
static const struct nx_wlan_network other = {"Testnetz", 1};

int nx_board_wlan_scan_slice(unsigned id, unsigned channel)
{
    assert(nx_wlan_scan_pending(id) && active && wireless && linked);
    assert(channel == slices + 1 && channel <= NX_WLAN_SCAN_CHANNELS);
    ++polls;
    if (slice_result > 0) {
        now += 140;
        if (++slices == NX_WLAN_SCAN_CHANNELS) nx_wlan_scan_result(id, 1, &other, 1);
    }
    return slice_result;
}

void nx_board_wlan_scan(unsigned id)
{
    assert(!active && nx_wlan_scan_pending(id));
    if (radio.lan_selected) assert(linked && !wireless && radio.wifi == WIFI_IDLE);
    else assert(!linked && wireless);
    ++cold_scans;
    nx_wlan_scan_result(id, 1, &other, 1);
}

bool nx_board_wlan_set_cck_tx(bool enabled)
{
    assert(!active);
    cck_tx = enabled;
    return true;
}

uint32_t nx_board_millis(void *context) { (void)context; return now; }
void nx_board_log(const char *text) { (void)text; }
bool nx_board_link(void) { return true; }
void nx_net_stop(unsigned id) { (void)id; }
void nx_standalone_audio_stop(struct nx_standalone_audio *audio) { (void)audio; }
void nx_net_receive(const uint8_t *frame, size_t size) { assert(frame && size); ++rx; }
void nx_net_dhcp_request_unicast(int enabled) { (void)enabled; }
void nx_net_link(int up) { linked = up != 0; }

int nx_net_use_mac(const uint8_t mac[6])
{
    assert(!linked);
    wireless = !memcmp(mac, station, 6);
    assert(wireless || !memcmp(mac, board.mac, 6));
    return 1;
}

void nx_net_configure(unsigned id, int dhcp, const struct nx_net_ipv4 *settings)
{
    (void)settings;
    assert(dhcp);
    if (wireless) {
        assert(!linked && active && id == request && step == NX_WLAN_LINK_UP);
        ++leases;
    }
}

static int save(void *context, const uint8_t data[NX_SNAPSHOT_BYTES], unsigned size)
{
    (void)context;
    assert(data && size == 2048 && saves < 4 && scans == saves + 1);
    assert(nx_wlan_get_seed(successors[saves]));
    return ++saves != failed_save;
}

bool nx_wlan_link_find(const char *ssid, const uint8_t exclude[6], struct nx_wpa2_ap *ap)
{
    assert(!active);
    *ap = (struct nx_wpa2_ap){.rates = {130,132,139,150,12}, .rate_count = 5};
    if (!radio.lan_selected && !radio.wifi_second) {
        /* A scan recovery or a user-selected replacement starts a fresh search. */
        assert(!exclude && wireless && !linked && scans == opens && opens < 3);
        unsigned index = !strcmp(ssid, other.ssid);
        assert(index || !strcmp(ssid, "IEEE"));
        if (original_ap_missing) index = 1;
        memcpy(ap->bssid, bssid[index], 6);
        ++scans;
        return true;
    }
    if (!strcmp(ssid, other.ssid)) {
        assert(exclude && !memcmp(exclude, bssid[1], 6));
        return false;
    }
    assert(!strcmp(ssid, "IEEE"));
    if (scans == 2) {
        assert(!exclude && candidates == 1 && !retry_same && opens == 1);
        retry_same = true;
        memcpy(ap->bssid, bssid[0], 6);
        return true;
    }
    if (!scans) assert(!exclude);
    else assert(exclude && !memcmp(exclude, bssid[0], 6));
    memcpy(ap->bssid, bssid[scans], 6);
    return ++scans <= candidates;
}

bool nx_wlan_link_current_ap(struct nx_wlan_access_point *ap)
{
    if (!active) return false;
    memcpy(ap->bssid, bssid[connected_ap], 6);
    ap->channel = 6;
    ap->current = 1;
    return true;
}

unsigned nx_wlan_link_scan_aps(const char *ssid, struct nx_wlan_access_point *aps, unsigned capacity)
{
    assert(!active && !linked && !strcmp(ssid, "IEEE") && capacity >= 2);
    ++ap_scans;
    for (unsigned i = 0; i < 2; ++i) {
        memcpy(aps[i].bssid, bssid[i], 6);
        aps[i].channel = 6;
        aps[i].current = 0;
    }
    return 2;
}

bool nx_wlan_link_find_ap(const char *ssid, const struct nx_wlan_access_point *target,
                         struct nx_wpa2_ap *ap)
{
    assert(!active && !linked && !strcmp(ssid, "IEEE") && target->channel == 6);
    bool selecting = radio.wlan_ap.phase == AP_JOIN_SELECTED;
    assert(!memcmp(target->bssid, bssid[selecting], 6));
    if (selecting ? selected_ap_missing : original_ap_missing) return false;
    ++scans;
    *ap = (struct nx_wpa2_ap){.rates = {130,132,139,150,12}, .rate_count = 5, .channel = 6};
    memcpy(ap->bssid, target->bssid, 6);
    return true;
}

bool nx_wlan_link_open(const struct nx_wpa2_ap *ap, const char *psk, const uint8_t snonce[32])
{
    assert(!active && opens < 4 && scans == opens + 1);
    bool replacement = !strcmp(nx_config_text(NX_SSID), other.ssid);
    unsigned index = replacement || (radio.wifi_second && !retry_same) || original_ap_missing ||
                     radio.wlan_ap.phase == AP_JOIN_SELECTED;
    assert(index < 2 && !memcmp(ap->bssid, bssid[index], 6));
    assert(!strcmp(psk, replacement ? "adgjmptw" : "password"));
    assert(!radio.settings_ready || saves == scans);
    assert(memcmp(snonce, zero, 32));
    for (unsigned i = 0; i < opens; ++i) assert(memcmp(snonce, nonces[i], 32));
    memcpy(nonces[opens++], snonce, 32);
    active = true;
    connected_ap = index;
    return true;
}

void nx_wlan_link_close(void) { active = false; }
const uint8_t *nx_wlan_link_address(void) { assert(active); return station; }
enum nx_wlan_link_state nx_wlan_link_step(void (*receive)(const uint8_t *, size_t),
                                         enum nx_wlan_receive receive_mode)
{
    assert(receive_mode == NX_WLAN_RX_NORMAL);
    assert(active && (receive != NULL) == wireless);
    if (receive && step == NX_WLAN_LINK_UP) receive(station, sizeof station);
    return step;
}

static void dispatch(void)
{
    int action;
    while ((action = nx_poll())) {
        if (action == NX_APPLY_NETWORK) configure(&radio, nx_action_id());
        if (action == NX_SCAN_WLAN) queue_wlan_scan(&radio, nx_action_id());
        if (action == NX_SCAN_WLAN_APS || action == NX_SELECT_WLAN_AP)
            queue_access_point(&radio, nx_action_id(), action == NX_SELECT_WLAN_AP);
    }
}

static void begin(unsigned count, bool browser, bool storage)
{
    static const struct nx_ports ports = {.save_settings = save};
    static unsigned serial;
    memset(&radio, 0, sizeof radio);
    radio.board = &board;
    radio.device.ports = &ports;
    radio.net_ready = radio.lan_selected = linked = true;
    radio.settings_ready = storage;
    candidates = count;
    scans = opens = saves = failed_save = leases = 0;
    ap_scans = connected_ap = 0;
    original_ap_missing = selected_ap_missing = false;
    slices = cold_scans = polls = rx = 0;
    slice_result = 1;
    active = wireless = retry_same = false;
    now = UINT32_MAX - 1000;
    nx_init();
    nx_enable_wlan_assistant(1);
    nx_web_set_device_storage(storage, 1);
    dispatch();
    if (browser) {
        char body[192];
        int n = snprintf(body, sizeof body,
            "{\"mode\":\"wlan\",\"dhcp\":true,\"ssid\":\"IEEE\",\"psk\":\"password\",\"seed\":\"%064x\"}",
            ++serial);
        assert(n > 0 && (size_t)n < sizeof body && nx_web_device_network(body, n, 1) == NX_WEB_OK);
    } else {
        assert(nx_wlan_set_seed(stored));
        assert(nx_apply_network(NX_WLAN, 1, "IEEE", "password", "", "", "", ""));
    }
    dispatch();
    request = radio.wifi_config;
    assert(request && radio.wifi == WIFI_PREPARE && linked && !wireless);
}

static void check_lan(void)
{
    assert(radio.wifi == WIFI_IDLE && !active && !radio.wifi_fresh && !radio.wifi_second);
    assert(!memcmp(radio.wifi_retry_seed, zero, 32));
    dispatch();
    assert(nx_network_mode() == NX_LAN && radio.lan_selected && linked && !wireless);
    assert(!strcmp(nx_config_text(NX_SSID), "IEEE") && !strcmp(nx_wifi_key(), "password"));
}

static void dhcp_timeout(void)
{
    step = NX_WLAN_LINK_UP;
    service_wifi(&radio);
    assert(radio.wifi == WIFI_ADDRESS && linked && wireless);
    now += 15999;
    service_wifi(&radio);
    assert(radio.wifi == WIFI_ADDRESS);
    ++now;
    service_wifi(&radio);
    assert(!active && !linked);
}

static void join_current(void)
{
    assert(radio.wifi == WIFI_PREPARE && nx_network_mode() == NX_WLAN);
    request = radio.wifi_config;
    service_wifi(&radio);
    assert(radio.wifi == WIFI_ASSOCIATE);
    step = NX_WLAN_LINK_UP;
    service_wifi(&radio);
    assert(radio.wifi == WIFI_ADDRESS);
    network_status(&radio, request, NX_NET_UP, "192.0.2.1");
    assert(radio.wifi == WIFI_READY && nx_network_status() == NX_NET_UP);
}

static void check_live(void)
{
    assert(radio.wifi == WIFI_READY && active && wireless && linked && !radio.lan_selected);
    assert(nx_network_status() == NX_NET_UP && nx_network_mode() == NX_WLAN);
    assert(!radio.wlan_request && !cold_scans && opens == 1 && leases == 1 && saves == 1);
}

static void open_access_points(void)
{
    begin(2, false, true);
    join_current();
    nx_enable_wlan_ap_selection(1);
    nx_key(NX_SETTINGS_KEY);
    nx_key(NX_OK);
    nx_key(NX_DOWN);
    nx_key(NX_DOWN);
    nx_key(NX_OK);
    assert(nx_page() == NX_WLAN_AP_MENU);
    nx_key(NX_OK);
    dispatch();
    assert(radio.wlan_ap.phase == AP_QUEUE_SCAN);
}

static void test_access_points(void)
{
    open_access_points();
    nx_key(NX_BACK);
    service_wifi(&radio);
    check_live();
    assert(!ap_scans);

    open_access_points();
    radio.player_request = 1;
    service_wifi(&radio);
    check_live();
    assert(!ap_scans && radio.wlan_ap.phase == AP_IDLE);

    for (unsigned scenario = 0; scenario < 5; ++scenario) {
        open_access_points();
        unsigned scan_request = radio.wlan_ap.request;
        service_wifi(&radio);
        assert(ap_scans == 1 && !linked && radio.wifi == WIFI_ASSOCIATE &&
               radio.wlan_ap.phase == AP_REJOIN_SCAN && nx_wlan_ap_pending(scan_request));
        service_wifi(&radio);
        network_status(&radio, request, NX_NET_UP, "192.0.2.1");
        assert(!nx_wlan_ap_pending(scan_request) && radio.wlan_ap.phase == AP_IDLE &&
               radio.wifi == WIFI_READY && connected_ap == 0);

        nx_key(NX_DOWN);
        nx_key(NX_OK);
        dispatch();
        assert(radio.wlan_ap.phase == AP_QUEUE_SWITCH);
        selected_ap_missing = scenario == 1;
        service_wifi(&radio);
        if (scenario == 2) {
            step = NX_WLAN_LINK_ERROR;
            service_wifi(&radio);
        } else if (scenario == 3) {
            nx_key(NX_BACK);
        } else if (scenario == 4) {
            dhcp_timeout();
        }
        if (scenario && scenario != 3)
            assert(radio.wlan_ap.phase == AP_RESTORE && !linked);
        if (scenario) {
            service_wifi(&radio);
            assert(radio.wifi == WIFI_ASSOCIATE && connected_ap == 0);
        }
        step = NX_WLAN_LINK_UP;
        service_wifi(&radio);
        assert(radio.wifi == WIFI_ADDRESS);
        network_status(&radio, request, NX_NET_UP, "192.0.2.1");
        assert(radio.wifi == WIFI_READY && radio.wlan_ap.phase == AP_IDLE);
        assert(connected_ap == (scenario == 0) && scans == saves && saves == opens);
        assert(nx_network_mode() == NX_WLAN && !strcmp(nx_config_text(NX_SSID), "IEEE") &&
               !strcmp(nx_wifi_key(), "password") && radio.wifi_config == request);
    }

    open_access_points();
    original_ap_missing = true;
    unsigned scan_request = radio.wlan_ap.request;
    service_wifi(&radio);
    assert(radio.wlan_ap.phase == AP_REJOIN_ANY_SCAN && !linked);
    join_current();
    assert(connected_ap == 1 && radio.wlan_ap.phase == AP_IDLE && !nx_wlan_ap_pending(scan_request));
}

#ifdef NX_LIVE_SCAN
static void start_live_scan(void)
{
    begin(1, false, true);
    join_current();
    assert(nx_wlan_start_scan());
    dispatch();
    assert(nx_wlan_scan_pending(radio.wlan_request));
    now += 149;
    service_wlan_scan(&radio);
    assert(!polls && !cold_scans);
    ++now;
}

static void test_live_scan(void)
{
    start_live_scan();
    service_wlan_scan(&radio);
    assert(slices == 1);
    nx_key(NX_BACK);
    now += 60;
    service_wlan_scan(&radio);
    assert(polls == 1 && nx_wlan_scan_status() == NX_SCAN_IDLE);
    check_live();

    start_live_scan();
    slice_result = -1;
    service_wlan_scan(&radio);
    assert(polls == 1 && !slices && nx_wlan_scan_pending(radio.wlan_request));
    now += 8500;
    service_wlan_scan(&radio);
    assert(polls == 1 && nx_wlan_scan_status() == NX_SCAN_FAILED);
    check_live();

    start_live_scan();
    slice_result = -1;
    service_wlan_scan(&radio);
    service_wifi(&radio);
    assert(rx == 1 && polls == 1 && !slices && radio.scan_channel == 1);
    slice_result = 1;
    for (unsigned i = 1; i <= NX_WLAN_SCAN_CHANNELS; ++i) {
        service_wlan_scan(&radio);
        assert(slices == i && polls == i + 1);
        service_wifi(&radio);
        now += 59;
        service_wlan_scan(&radio);
        assert(rx == i + 1 && polls == i + 1);
        ++now;
    }
    check_live();
    assert(nx_wlan_scan_status() == NX_SCAN_COMPLETE && nx_wlan_scan_count() == 1);
    assert(!strcmp(nx_wlan_scan_entry(0)->ssid, other.ssid));

    /* Select the discovered AP, enter the new key and simulate failed authentication. */
    nx_key(NX_RIGHT);
    assert(nx_edit_field() == NX_PSK);
    for (int digit = NX_DIGIT_2; digit <= NX_DIGIT_9; ++digit) nx_key(digit);
    nx_key(NX_PLAY);
    nx_key(NX_DOWN);
    nx_key(NX_DOWN);
    nx_key(NX_RIGHT);
    dispatch();
    assert(!strcmp(nx_config_text(NX_SSID), other.ssid) && !radio.scan_guard);
    service_wifi(&radio);
    assert(radio.wifi == WIFI_ASSOCIATE && opens == 2);
    step = NX_WLAN_LINK_ERROR;
    service_wifi(&radio);
    assert(radio.wifi_second && !active);
    service_wifi(&radio);
    dispatch();
    assert(!strcmp(nx_config_text(NX_SSID), "IEEE") && !strcmp(nx_wifi_key(), "password"));
    assert(!radio.lan_selected && radio.wifi_config != request && !nx_wlan_restore_previous());
    join_current();
    assert(opens == 3 && saves == 3 && leases == 2);

    for (unsigned fault = 0; fault < 2; ++fault) {
        start_live_scan();
        slice_result = fault ? 1 : 0;
        service_wlan_scan(&radio);
        if (fault) {
            step = NX_WLAN_LINK_ERROR;
            service_wifi(&radio);
        }
        assert(!radio.wlan_request && !radio.scan_guard && !active && !linked);
        assert(cold_scans == 1 && nx_wlan_scan_status() == NX_SCAN_COMPLETE);
        assert(!radio.lan_selected && nx_network_status() == NX_NET_CONNECTING);
        join_current();
        assert(opens == 2 && saves == 2 && leases == 2);
    }
}
#else
static void test_lan_only_scan(void)
{
    begin(1, false, true);
    /* LAN is still selected during association. The radio is already busy. */
    assert(nx_wlan_start_scan());
    dispatch();
    service_wlan_scan(&radio);
    assert(nx_wlan_scan_status() == NX_SCAN_FAILED && !polls && !cold_scans);
    nx_key(NX_BACK);
    join_current();
    assert(nx_wlan_start_scan());
    dispatch();
    service_wlan_scan(&radio);
    assert(nx_wlan_scan_status() == NX_SCAN_FAILED && !polls && !slices);
    check_live();

    nx_key(NX_BACK);
    assert(nx_apply_network(NX_LAN, 1, "IEEE", NULL, "", "", "", ""));
    dispatch();
    check_lan();
    assert(nx_wlan_start_scan());
    dispatch();
    service_wlan_scan(&radio);
    assert(nx_wlan_scan_status() == NX_SCAN_COMPLETE && cold_scans == 1 && !polls);
    assert(nx_wlan_scan_count() == 1 && !strcmp(nx_wlan_scan_entry(0)->ssid, other.ssid));
}
#endif

int main(void)
{
    struct nx_wpa2_ap rates = {.rates = {130,132,139,150,18,36,72,108,12,24,48,96}, .rate_count = 12};
    radio.wifi_cck = true;
    radio.rate_profile = 1;
    assert(station_rates(&radio, &rates) && cck_tx);
    assert(rates.rate_count == 5 && rates.rates[3] == 150 && rates.rates[4] == 12);
    rates = (struct nx_wpa2_ap){.rates = {140,152,176,108}, .rate_count = 4};
    assert(station_rates(&radio, &rates) && !cck_tx && rates.rate_count == 3);
    begin(0, false, true);
    service_wifi(&radio);
    assert(scans == 1 && !saves && !opens);
    check_lan();

    begin(1, false, true);
    service_wifi(&radio);
    step = NX_WLAN_LINK_ERROR;
    service_wifi(&radio);
    assert(radio.wifi == WIFI_PREPARE && !active && linked && !wireless);
    service_wifi(&radio);
    assert(scans == 2 && saves == 1 && opens == 1);
    assert(!retry_same); /* No repeat before a successful WPA2 exchange. */
    check_lan();

    for (unsigned timeout = 0; timeout < 2; ++timeout) {
        begin(1, false, true);
        service_wifi(&radio);
        if (timeout) dhcp_timeout();
        else {
            step = NX_WLAN_LINK_UP;
            service_wifi(&radio);
            assert(radio.wifi == WIFI_ADDRESS);
            step = NX_WLAN_LINK_ERROR;
            service_wifi(&radio);
        }
        service_wifi(&radio);
        assert(retry_same && opens == 2 && saves == 2);
        dhcp_timeout(); /* Still bounded to two associations. */
        assert(leases == 2);
        check_lan();
    }

    begin(2, false, true);
    service_wifi(&radio);
    dhcp_timeout();
    assert(radio.wifi == WIFI_PREPARE && nx_network_status() == NX_NET_CONNECTING);
    service_wifi(&radio);
    assert(saves == 2 && opens == 2 && radio.wifi_config == request);
    for (unsigned i = 0; i < 2; ++i) {
        uint8_t expected[32], next[32];
        assert(nx_wpa2_nonce_step(i ? successors[0] : stored, expected, next));
        assert(!memcmp(nonces[i], expected, 32) && !memcmp(successors[i], next, 32));
    }
    service_wifi(&radio);
    assert(leases == 2);
    network_status(&radio, request, NX_NET_UP, "192.0.2.1");
    assert(radio.wifi == WIFI_READY && nx_network_status() == NX_NET_UP);
    step = NX_WLAN_LINK_ERROR;
    service_wifi(&radio);
    check_lan(); /* post-lease failure must not restart candidate selection */

    for (unsigned failure = 1; failure <= 2; ++failure) {
        begin(2, false, true);
        failed_save = failure;
        service_wifi(&radio);
        if (failure == 2) {
            step = NX_WLAN_LINK_ERROR;
            service_wifi(&radio);
            service_wifi(&radio);
        }
        assert(saves == failure && opens == failure - 1 && !nx_wlan_get_seed(NULL));
        check_lan();
    }

    for (unsigned storage = 0; storage <= 1; ++storage) {
        begin(2, true, storage);
        failed_save = 1;
        service_wifi(&radio);
        assert(radio.wifi_fresh && memcmp(radio.wifi_retry_seed, zero, 32));
        dhcp_timeout();
        service_wifi(&radio);
        assert(!memcmp(radio.wifi_retry_seed, zero, 32));
        dhcp_timeout();
        assert(opens == 2 && scans == 2 && saves == 2 * storage);
        check_lan();
    }

    begin(2, true, false);
    service_wifi(&radio);
    nx_wlan_fallback_to_lan();
    dispatch();
    assert(opens == 1 && !nx_wlan_get_seed(NULL));
    check_lan(); /* explicit cancellation wipes the unused branch */
    test_access_points();
    puts("WLAN radio: same-SSID scan, exact switch, cancellation and rollback passed");
#ifdef NX_LIVE_SCAN
    test_live_scan();
    puts("WLAN radio: live scan, cancel, busy, cold recovery, WLAN rollback, DHCP and LAN restore passed");
#else
    test_lan_only_scan();
    puts("WLAN radio: LAN-only scan, DHCP and LAN restore passed");
#endif
    return 0;
}
