#ifndef OPENNOXON_BOARD_WLAN_H
#define OPENNOXON_BOARD_WLAN_H

#include "../platform/bcm4318_pio.h"

enum nx_wlan_entropy_status {
    NX_WLAN_ENTROPY_PENDING, NX_WLAN_ENTROPY_READY, NX_WLAN_ENTROPY_UNAVAILABLE,
};
enum { NX_WLAN_ENTROPY_RAW_BYTES = 128 };
/* Poll from the main loop, preferably starting before playback. READY returns
 * raw D11 samples once per boot. Condition them before use and clear the caller
 * buffer. The buffer remains untouched on PENDING or UNAVAILABLE. */
enum nx_wlan_entropy_status nx_board_wlan_entropy_poll(uint8_t out[NX_WLAN_ENTROPY_RAW_BYTES]);
/* Discard a pending collection and return any borrowed card aperture. An
 * existing WLAN station and the terminal state of a completed poll are kept. */
void nx_board_wlan_entropy_cancel(void);

/* Passive, synchronous, and mutually exclusive with the infrastructure link.
 * Return true when accept() selects a frame. The callback must copy any data
 * it needs and must not enter the board WLAN driver recursively. */
bool nx_board_wlan_find(bool (*accept)(void *, const uint8_t *, size_t, unsigned), void *context);

/* Enumerate the passive scan before the network list merges equal SSIDs.
 * The callback runs synchronously and must not enter the driver. Its frame
 * pointer is valid only for the duration of the callback. */
bool nx_board_wlan_visit_access_points(void (*visit)(void *, const uint8_t *, size_t, unsigned),
                                       void *context);

enum nx_board_wlan_find_result {
    NX_BOARD_WLAN_FIND_ERROR = -1, NX_BOARD_WLAN_NOT_FOUND, NX_BOARD_WLAN_FOUND,
};
/* Search only the requested channel, or the whole band for zero. This does
 * not change the station's preferred channel. */
enum nx_board_wlan_find_result nx_board_wlan_find_on_channel(
    unsigned channel, bool (*accept)(void *, const uint8_t *, size_t, unsigned), void *context);

/* Visit a single channel, then restore the active station before returning.
 * The scheduler calls these in order, interleaving service on the home channel.
 * -1: defer for TX/RX, 0: restart with standalone scan, 1: slice complete. */
enum { NX_WLAN_SCAN_CHANNELS = 13 };
int nx_board_wlan_scan_slice(unsigned request, unsigned channel);

/* Acquire D11 as a station for the selected AP and read the card's station
 * address from its SPROM. Start prepares the radio; the caller authenticates,
 * associates, derives keys and controls when network traffic may use the link. */
bool nx_board_wlan_link_start(unsigned channel, const uint8_t bssid[6], uint8_t station_mac[6]);
void nx_board_wlan_link_stop(void);

struct nx_board_wlan_jssi {
    uint32_t samples;
    uint8_t last; /* Raw, uncalibrated PHY value. */
};

struct nx_board_wlan_rx_stats {
    struct nx_d11_pio_rx_stats pio;
    uint32_t filtered, accepted_management, accepted_data, protected_unicast, protected_group;
    uint32_t ofdm_data, bad_ap_data, bad_ap_protected;
    uint32_t retries, cck_data, low_ofdm, high_ofdm;
    struct nx_board_wlan_jssi jssi_cck, jssi_ofdm; /* Protected unicast frames from the AP. */
    unsigned channel, selected_channel, antenna, selected_antenna;
    bool active, promiscuous, selected_promiscuous;
    bool ofdm, selected_ofdm, rf_init, selected_rf_init;
    bool cck_tx;
};

/* Select the hardware RX filter for the next station lease while stopped.
 * Software station filters and CCMP verification still apply in both modes. */
bool nx_board_wlan_set_rx_promiscuous(bool enabled);
/* Change the OFDM setup and optionally select one channel for the next join.
 * Zero scans the whole band. The user's SSID scan always scans the whole band. */
bool nx_board_wlan_set_ofdm(bool enabled);
/* Select experimental OEM B6 analog setup for the next join while stopped. */
bool nx_board_wlan_set_rf_init(bool enabled);
bool nx_board_wlan_set_cck_tx(bool enabled);
bool nx_board_wlan_set_station_channel(unsigned channel);
enum nx_board_wlan_antenna {
    NX_WLAN_ANTENNA_LEGACY, NX_WLAN_ANTENNA_MAIN, NX_WLAN_ANTENNA_AUX,
};
bool nx_board_wlan_set_rx_antenna(enum nx_board_wlan_antenna antenna);
/* Counters describe the current or most recent station lease. */
struct nx_board_wlan_rx_stats nx_board_wlan_rx_stats(void);

/* Both MPDU interfaces omit the FCS. Receive points into a board buffer
 * until the next receive/stop. A queued send completes only once tx_poll()
 * reports NX_D11_TX_COMPLETE. The caller owns the completion deadline and
 * closes the link if the deadline expires or status cannot be read. */
enum nx_d11_tx_result nx_board_wlan_link_send(const uint8_t *mpdu, size_t length);
enum nx_d11_pio_result nx_board_wlan_link_receive(struct nx_d11_pio_frame *frame);
enum nx_d11_tx_result nx_board_wlan_link_tx_poll(struct nx_d11_tx_status *status);

#endif
