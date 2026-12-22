#ifndef OPENNOXON_WLAN_WPA2_H
#define OPENNOXON_WLAN_WPA2_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* One infrastructure BSS. This client negotiates WPA2-PSK with CCMP-128
 * only. Do not retry with an open connection on any failure. */
struct nx_wpa2_ap {
    uint8_t bssid[6], channel;
    char ssid[33];
    uint8_t rsn[257], rates[12];
    unsigned rsn_len, rate_count;
    uint16_t capabilities;
};

enum nx_wpa2_phase {
    NX_WPA2_OFF, NX_WPA2_AUTH, NX_WPA2_ASSOC, NX_WPA2_WAIT_M1,
    NX_WPA2_WAIT_M3, NX_WPA2_CONNECTED
};

enum nx_wpa2_result {
    NX_WPA2_NONE, NX_WPA2_SEND, NX_WPA2_ETHERNET, NX_WPA2_ERROR
};

enum { NX_WPA2_FRAME = 1560 };

/* Per-association totals only. Clearing the station clears the counters.
 * The receive totals include protected data for this station and its groups
 * before integrity checks, including encrypted EAPOL. */
struct nx_wpa2_stats {
    uint32_t pairwise, group;
    uint32_t replay, format, mic; /* CCMP PN, header/key/SNAP, CCM tag */
    uint32_t ethernet;            /* IPv4 or ARP returned to the caller */
    uint32_t m3_retries;          /* verified M3 after key installation */
    uint32_t other;               /* verified but unsupported EtherType */
};

struct nx_wpa2 {
    struct nx_wpa2_ap ap;
    enum nx_wpa2_phase phase;
    uint16_t sequence;
    uint8_t sta[6], snonce[32], anonce[32], pmk[32], ptk[48], gtk[16], gtk_id;
    uint64_t replay, tx_pn, rx_pn[17], group_pn[17];
    struct nx_wpa2_stats stats;
};

/* Pass verified, FCS-free, PLCP-free beacons or probe responses. The
 * target SSID must match exactly. A rejection leaves *ap untouched. */
bool nx_wpa2_beacon(struct nx_wpa2_ap *ap, const char *ssid, const uint8_t *frame,
                    size_t len, unsigned channel);

/* Optional diagnostic after beacon selection and before init. Advertise only
 * the AP's basic rates, or its slowest supported rate if none are marked. */
void nx_wpa2_prefer_basic_rates(struct nx_wpa2_ap *ap);

/* All three buffers must be distinct. Seed from a cryptographic RNG.
 * Commit next_seed durably before transmitting anything using snonce. */
bool nx_wpa2_nonce_step(const uint8_t seed[32], uint8_t snonce[32], uint8_t next_seed[32]);
/* Mix fresh browser entropy with the in-boot sequence before deriving either
 * output. Never pass a persisted seed to this function. */
bool nx_wpa2_browser_nonce(const uint8_t seed[32], uint32_t attempt, uint32_t tick,
                           uint8_t snonce[32], uint8_t next_seed[32]);

/* Optional cooperative audio/keys callback for this single event loop.
 * The callback must not re-enter the network or use the packet buffers. */
void nx_wpa2_set_service(void (*service)(void));

/* Start a fresh association, using a fresh, cryptographically random
 * 32-byte SNonce every time. The caller owns timers and the radio. */
bool nx_wpa2_init(struct nx_wpa2 *w, const struct nx_wpa2_ap *ap,
                  const uint8_t sta[6], const char *psk, const uint8_t snonce[32]);
void nx_wpa2_clear(struct nx_wpa2 *w);
bool nx_wpa2_ready(const struct nx_wpa2 *w);

/* Generate the first authentication or repeat pending auth/assoc only. */
size_t nx_wpa2_request(struct nx_wpa2 *w, uint8_t *out, size_t room);

/* Buffers must not overlap. Allow NX_WPA2_FRAME bytes in out. SEND is
 * an MPDU for immediate transmission, ETHERNET is an authenticated MSDU.
 * On ERROR stop the link. Keep outbound data gated until the radio has
 * confirmed delivery of the final handshake response. */
enum nx_wpa2_result nx_wpa2_receive(struct nx_wpa2 *w, const uint8_t *frame, size_t len,
                                    uint8_t *out, size_t room, size_t *written);
size_t nx_wpa2_tx(struct nx_wpa2 *w, const uint8_t *eth, size_t len,
                   uint8_t *out, size_t room);

#endif
