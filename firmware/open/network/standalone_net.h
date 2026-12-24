#ifndef OPENNOXON_STANDALONE_NET_H
#define OPENNOXON_STANDALONE_NET_H

#include <stddef.h>
#include <stdint.h>

struct nx_net_ipv4 {
    uint8_t address[4], mask[4], gateway[4], dns[4];
};

struct nx_net_stream_stats {
    uint32_t ring_bytes, ring_peak;
    uint32_t refused_bytes;    /* TCP payload refused by a full ring, including retries. */
    uint32_t blocked_calls;    /* Decoder calls that accepted fewer bytes than offered. */
    uint32_t tcp_input_calls;  /* TCP callbacks offering payload, including retries. */
    uint32_t credit_bytes;     /* Stream bytes credited to TCP, including protocol overhead. */
    uint32_t rx_pause_peak_ms; /* Longest interval between accepted TCP payloads. */
    uint32_t window_resends;  /* Window updates sent again during receive pauses. */
    uint32_t ingress_rejected; /* Ethernet frames rejected by the IP stack during playback. */
#ifdef NX_BOARD_TLS
    uint32_t tls_record_peak_us;
#endif
};

struct nx_net_ops {
    void *context;
    uint32_t (*millis)(void *context);
    uint32_t (*random)(void *context);
    int (*transmit)(void *context, const uint8_t *frame, size_t size);
    void (*network)(void *context, unsigned request, int state, const char *address);
    size_t (*mp3)(void *context, unsigned request, const uint8_t *bytes, size_t size);
    void (*ended)(void *context, unsigned request, int error);
    /* Optional trace of transmitted and accepted DHCP messages. */
    void (*dhcp_log)(const char *message);
    /* Stage markers only, without URLs or response headers. */
    void (*stream_log)(const char *message);
    /* HTTPS only. 1 provides fresh entropy, 0 is pending, -1 is unavailable. */
    int (*tls_seed)(void *context, uint8_t seed[32]);
    void (*tls_seed_cancel)(void *context);
#ifdef NX_BOARD_TLS
    void (*service)(void);
    uint32_t (*tls_ticks)(void);
#endif
};

/* A single LAN service shares the app's event loop. Calls and callbacks must
 * not reenter it. Transmit copies each frame before returning success. Short
 * audio acceptance defers TCP window credit until the decoder can read more. */
int nx_net_init(const struct nx_net_ops *ops, const uint8_t mac[6]);
/* Change the active layer-two identity only while the link is down. */
int nx_net_use_mac(const uint8_t mac[6]);
/* Ask the DHCP server for unicast replies. Client messages remain broadcast.
 * The default is disabled. Change before acquiring an address. */
void nx_net_dhcp_request_unicast(int enabled);
/* DHCP ignores settings. Manual configuration uses IPv4 octets in wire order.
 * The initial DHCP client reacquires on lease expiry or a new cable link. */
void nx_net_configure(unsigned request, int dhcp, const struct nx_net_ipv4 *settings);
void nx_net_link(int up);
void nx_net_receive(const uint8_t *frame, size_t size);
void nx_net_run(void);
/* Configure display time over the selected LAN/WLAN interface. Copies a
 * normalized hostname or IPv4 address (1..63 bytes), "" disables queries.
 * Returns 1 on success. Repeating the same setting does not restart polling.
 * All DNS and SNTP work is driven by nx_net_run and nx_net_receive. */
int nx_net_ntp_set_server(const char *host);
/* Return 1 once per fresh sample. UTC seconds since 1970, before any
 * time-zone or daylight-saving adjustment. Not an authenticated clock. */
int nx_net_ntp_take(uint32_t *unix_seconds);
void nx_net_play(unsigned request, const char *url);
/* Cancel any active fetch. The caller owns the player Stop notification. */
void nx_net_stop(unsigned request);
/* Query the accepted MIME type of an active request, including in its audio callback. */
int nx_net_stream_is_aac(unsigned request);
int nx_net_stream_is_opus(unsigned request);
enum nx_net_stream_transport {
    NX_NET_STREAM_NONE, NX_NET_STREAM_HTTP, NX_NET_STREAM_HTTPS
};
/* Describe the current fetch after redirects without reporting its URL. */
enum nx_net_stream_transport nx_net_stream_transport(unsigned request);
/* Averages can be computed across two snapshots from one play request.
 * Counters span redirects and survive Stop, including the final occupancy.
 * A new play request clears them. */
struct nx_net_stream_stats nx_net_stream_stats(void);
unsigned nx_net_stream_buffer_capacity(void);

#endif
