#include "wlan_scan.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Synthetic MPDU without PLCP or FCS. */
static const uint8_t beacon[] = {
    0x80, 0, 0, 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    2, 0, 0, 0, 0, 1, 2, 0, 0, 0, 0, 1, 0x10, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 100, 0, 1, 0,
    0, 4, 'C', 'a', 'f', 'e',
    1, 4, 0x82, 0x84, 0x8b, 0x96,
    3, 1, 6
};
static const uint8_t rsn[] = {
    48, 20, 1, 0, 0, 15, 172, 4, 1, 0, 0, 15, 172, 4,
    1, 0, 0, 15, 172, 2, 0, 0
};

static void observations(void)
{
    struct nx_wlan_scan scan;
    nx_wlan_scan_reset(&scan);
    uint8_t frame[sizeof beacon + sizeof rsn];
    memcpy(frame, beacon, sizeof beacon);
    assert(nx_wlan_scan_feed(&scan, frame, sizeof beacon, 5, -63));
    assert(scan.count == 1 && !scan.networks[0].secured);
    assert(!strcmp(scan.networks[0].ssid, "Cafe"));
    assert(scan.bss[0].channel == 6 && scan.bss[0].rssi_dbm == -63);
    frame[0] = 0x50; /* Probe response from another AP, same network. */
    frame[15] = frame[21] = 2;
    assert(nx_wlan_scan_feed(&scan, frame, sizeof beacon, 6, 0));
    assert(nx_wlan_scan_feed(&scan, frame, sizeof beacon, 6, -80));
    assert(scan.count == 1 && !memcmp(scan.bss[0].bssid, beacon + 16, 6));
    assert(nx_wlan_scan_feed(&scan, frame, sizeof beacon - 3, 11, -42));
    assert(scan.count == 1 && !memcmp(scan.bss[0].bssid, frame + 16, 6));
    assert(scan.bss[0].channel == 11 && scan.bss[0].rssi_dbm == -42);
    /* A secured network sharing the same name must be a separate choice. */
    frame[34] |= 0x10;
    assert(nx_wlan_scan_feed(&scan, frame, sizeof beacon, 6, 0));
    frame[34] = 1;
    memcpy(frame + sizeof beacon, rsn, sizeof rsn);
    assert(nx_wlan_scan_feed(&scan, frame, sizeof frame, 6, -55));
    assert(scan.count == 2 && scan.networks[1].secured && scan.bss[1].rssi_dbm == -55);
    uint8_t vendor[] = {221, 6, 0, 0x50, 0xf2, 1, 1, 0};
    frame[38] = 'c'; /* SSIDs are case-sensitive. */
    memcpy(frame + sizeof beacon, vendor, sizeof vendor);
    assert(nx_wlan_scan_feed(&scan, frame, sizeof beacon + sizeof vendor, 6, -48));
    assert(scan.count == 3 && scan.networks[2].secured);
    frame[sizeof beacon + 5] = 2; /* WMM shares the OUI but is not WPA. */
    assert(nx_wlan_scan_feed(&scan, frame, sizeof beacon + sizeof vendor, 6, -49));
    assert(scan.count == 4 && !scan.networks[3].secured);
}

static void malformed(void)
{
    struct nx_wlan_scan scan, saved;
    nx_wlan_scan_reset(&scan);
    assert(nx_wlan_scan_feed(&scan, beacon, sizeof beacon, 6, -70));
    memcpy(&saved, &scan, sizeof saved);
    assert(!nx_wlan_scan_feed(NULL, beacon, sizeof beacon, 6, -50));
    assert(!nx_wlan_scan_feed(&scan, NULL, sizeof beacon, 6, -50));
    assert(!nx_wlan_scan_feed(&scan, beacon, SIZE_MAX, 6, -50));
    for (size_t i = 0; i < 42; ++i)
        assert(!nx_wlan_scan_feed(&scan, beacon, i, 6, -50));
    static const uint8_t bad[][2] = {
        {0, 8}, {0, 0x81}, {1, 1}, {1, 4}, {1, 0x40}, {1, 0x80},
        {16, 1}, {22, 1}, {34, 0}, {34, 2}, {34, 3}, {36, 1},
        {38, 0}, {39, 31}, {40, 0xff}, {42, 0}, {43, 0xff},
        {49, 0}, {50, 0}, {50, 15}
    };
    uint8_t frame[sizeof beacon + sizeof rsn];
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        memcpy(frame, beacon, sizeof beacon);
        frame[bad[i][0]] = bad[i][1];
        assert(!nx_wlan_scan_feed(&scan, frame, sizeof beacon, 6, -50));
    }
    memcpy(frame, beacon, sizeof beacon);
    memcpy(frame + sizeof beacon, rsn, sizeof rsn);
    for (size_t n = 1; n < sizeof rsn; ++n)
        assert(!nx_wlan_scan_feed(&scan, frame, sizeof beacon + n, 6, -50));
    frame[37] = 0; /* Hidden SSID. */
    assert(!nx_wlan_scan_feed(&scan, frame, 38, 6, -50));
    memset(frame + 38, ' ', 33);
    frame[37] = 32;
    assert(!nx_wlan_scan_feed(&scan, frame, 70, 6, -50));
    frame[38] = 'X';
    frame[37] = 33;
    assert(!nx_wlan_scan_feed(&scan, frame, 71, 6, -50));
    assert(!memcmp(&saved, &scan, sizeof scan));
    frame[37] = 32;
    assert(nx_wlan_scan_feed(&scan, frame, 70, 6, -50));
    assert(strlen(scan.networks[1].ssid) == 32);
}

static void bounded_list(void)
{
    struct nx_wlan_scan scan;
    nx_wlan_scan_reset(&scan);
    uint8_t frame[sizeof beacon];
    memcpy(frame, beacon, sizeof frame);
    for (unsigned i = 0; i < NX_WLAN_SCAN_MAX; ++i) {
        frame[38] = (uint8_t)('A' + i);
        assert(nx_wlan_scan_feed(&scan, frame, sizeof frame, 6, -65));
    }
    assert(scan.count == NX_WLAN_SCAN_MAX);
    frame[38] = 'Z';
    assert(!nx_wlan_scan_feed(&scan, frame, sizeof frame, 6, -25));
    frame[38] = 'A';
    assert(nx_wlan_scan_feed(&scan, frame, sizeof frame, 6, -35));
    assert(scan.bss[0].rssi_dbm == -35 && scan.count == NX_WLAN_SCAN_MAX);
    nx_wlan_scan_reset(&scan);
    assert(scan.count == 0 && !scan.networks[0].ssid[0]);
}

int main(void)
{
    observations();
    malformed();
    bounded_list();
    puts("WLAN scan: beacon/probe, BSSID selection, security hints, malformed frames and limits OK");
    return 0;
}
