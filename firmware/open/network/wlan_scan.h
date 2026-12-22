#ifndef OPENNOXON_WLAN_SCAN_H
#define OPENNOXON_WLAN_SCAN_H

#include "../ui/noxon_ui.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct nx_wlan_bss {
    uint8_t bssid[6];
    uint8_t channel;
    int8_t rssi_dbm;
};

struct nx_wlan_scan {
    unsigned count;
    /* Pass networks and count directly to nx_wlan_scan_result(). */
    struct nx_wlan_network networks[NX_WLAN_SCAN_MAX];
    struct nx_wlan_bss bss[NX_WLAN_SCAN_MAX];
};

void nx_wlan_scan_reset(struct nx_wlan_scan *scan);

/* Feed an FCS-checked 2.4 GHz MPDU, excluding RX header, PLCP and FCS.
 * Zero means unknown for RX channel and RSSI. Returns true for accepted
 * observations, including repeats. Rejects leave the list unchanged.
 * The first distinct SSID/security pairs retain their order and the
 * strongest observed BSSID. "secured" is a display hint only: association
 * must independently verify supported suites and network policy. */
bool nx_wlan_scan_feed(struct nx_wlan_scan *scan, const uint8_t *mpdu, size_t length,
                       unsigned rx_channel, int rssi_dbm);

#endif
