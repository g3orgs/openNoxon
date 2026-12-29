#ifndef OPENNOXON_STANDALONE_WLAN_LINK_H
#define OPENNOXON_STANDALONE_WLAN_LINK_H

#include "../network/wlan_wpa2.h"

enum nx_wlan_link_state { NX_WLAN_LINK_ERROR = -1, NX_WLAN_LINK_PENDING, NX_WLAN_LINK_UP };
enum nx_wlan_receive { NX_WLAN_RX_NORMAL, NX_WLAN_RX_LIMITED, NX_WLAN_RX_DEFERRED };

struct nx_wlan_access_point;

struct nx_wlan_link_stats {
    uint32_t queued, complete, acked, attempts, suppressed, phy_error, timeout;
    uint32_t status_errors, max_completed_ms, late_complete;
    uint32_t first_sequence, last_sequence, sequence_errors;
    uint32_t deferred, full, peak; /* Ethernet frames waiting behind the single TX slot. */
    uint32_t max_poll_ms, rx_limit; /* Longest step interval and full RX batches. */
    unsigned last_suppression, last_phy_status;
    struct nx_wpa2_stats receive;
};

/* A passive scan selects one WPA2-CCMP AP, excluding a failed BSSID if
 * supplied. Commit the nonce ratchet only after a match, before open. */
bool nx_wlan_link_find(const char *ssid, const uint8_t exclude[6], struct nx_wpa2_ap *ap);
/* Scan and find require a closed link. Only the returned list entries are
 * valid. A selected AP must match the SSID and BSSID even if it moved channel. */
unsigned nx_wlan_link_scan_aps(const char *ssid, struct nx_wlan_access_point *aps,
                               unsigned capacity);
bool nx_wlan_link_find_ap(const char *ssid, const struct nx_wlan_access_point *target,
                          struct nx_wpa2_ap *ap);
/* Snapshot the associated AP before relinquishing the radio for a scan. */
bool nx_wlan_link_current_ap(struct nx_wlan_access_point *out);
bool nx_wlan_link_open(const struct nx_wpa2_ap *ap, const char *psk, const uint8_t snonce[32]);
void nx_wlan_link_close(void);
/* Playback may limit or defer an associated station's RX batch. TX status
 * and queued transmissions still progress. Association always receives. */
enum nx_wlan_link_state nx_wlan_link_step(void (*receive)(const uint8_t *, size_t),
                                         enum nx_wlan_receive receive_mode);
const uint8_t *nx_wlan_link_address(void);
/* Copies a valid Ethernet frame on success, also when the radio is busy.
 * Returns zero if the caller must retry or the frame is not admissible. */
int nx_wlan_link_transmit(const uint8_t *frame, size_t size);
struct nx_wlan_link_stats nx_wlan_link_stats(void);

#endif
