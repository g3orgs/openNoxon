#include "wlan_scan.h"
#include <string.h>

enum {
    MAC_HEADER = 24, FIXED_FIELDS = 12, MAX_BODY = 2304,
    BEACON = 0x80, PROBE_RESPONSE = 0x50,
    ESS = 1, IBSS = 2, PRIVACY = 0x10,
    IE_SSID = 0, IE_DS = 3, IE_RSN = 48, IE_VENDOR = 221
};

void nx_wlan_scan_reset(struct nx_wlan_scan *scan)
{
    if (scan) memset(scan, 0, sizeof *scan);
}

static bool visible_ssid(const uint8_t *ssid, size_t length)
{
    bool visible = false;
    if (!length || length > 32) return false;
    for (size_t i = 0; i < length; ++i) {
        /* Match the UI's printable ASCII format without truncating names. */
        if (ssid[i] < 32 || ssid[i] > 126) return false;
        if (ssid[i] != ' ') visible = true;
    }
    return visible;
}

bool nx_wlan_scan_feed(struct nx_wlan_scan *scan, const uint8_t *mpdu, size_t length,
                       unsigned rx_channel, int rssi_dbm)
{
    static const uint8_t zero[6] = {0};
    static const uint8_t wpa[] = {0x00, 0x50, 0xf2, 1};
    if (!scan || scan->count > NX_WLAN_SCAN_MAX || !mpdu || length < MAC_HEADER + FIXED_FIELDS ||
        length > MAC_HEADER + MAX_BODY || rx_channel > 14 ||
        rssi_dbm > 0 || rssi_dbm < INT8_MIN) return false;
    /* No DS flags, fragmentation, protected body or optional HT Control. */
    if ((mpdu[0] != BEACON && mpdu[0] != PROBE_RESPONSE) ||
        (mpdu[1] & 0xc7) || (mpdu[22] & 0x0f)) return false;
    const uint8_t *bssid = mpdu + 16;
    if ((bssid[0] & 1) || !memcmp(bssid, zero, sizeof zero)) return false;
    /* Capability information follows timestamp and beacon interval. */
    uint8_t caps = mpdu[MAC_HEADER + 10];
    if ((caps & (ESS | IBSS)) != ESS) return false;
    bool secured = (caps & PRIVACY) != 0;
    const uint8_t *ssid = NULL;
    unsigned ssid_length = 0, channel = 0;
    size_t pos = MAC_HEADER + FIXED_FIELDS;
    while (pos < length) {
        if (length - pos < 2) return false;
        unsigned id = mpdu[pos++], n = mpdu[pos++];
        if (n > length - pos) return false;
        const uint8_t *value = mpdu + pos;
        if (id == IE_SSID) {
            if (ssid || !visible_ssid(value, n)) return false;
            ssid = value;
            ssid_length = n;
        } else if (id == IE_DS) {
            if (channel || n != 1 || !value[0] || value[0] > 14) return false;
            channel = value[0]; /* Adjacent-channel reception is possible. */
        } else if (id == IE_RSN) {
            if (n < 2) return false;
            secured = true;
        } else if (id == IE_VENDOR && n >= sizeof wpa && !memcmp(value, wpa, sizeof wpa)) {
            if (n < sizeof wpa + 2) return false;
            secured = true;
        }
        pos += n;
    }
    if (!ssid) return false;

    /* Commit only after the entire element chain has been checked. */
    unsigned i = 0;
    for (; i < scan->count; ++i) {
        const struct nx_wlan_network *known = &scan->networks[i];
        if (known->secured == secured && !known->ssid[ssid_length] &&
            !memcmp(known->ssid, ssid, ssid_length)) break;
    }
    if (i == NX_WLAN_SCAN_MAX) return false;
    if (i == scan->count) {
        struct nx_wlan_network *entry = &scan->networks[scan->count++];
        memcpy(entry->ssid, ssid, ssid_length);
        entry->ssid[ssid_length] = 0;
        entry->secured = secured;
    } else {
        int previous = scan->bss[i].rssi_dbm;
        if (!rssi_dbm || (previous && rssi_dbm <= previous)) return true;
    }
    memcpy(scan->bss[i].bssid, bssid, 6);
    scan->bss[i].channel = (uint8_t)(channel ? channel : rx_channel);
    scan->bss[i].rssi_dbm = (int8_t)rssi_dbm;
    return true;
}
