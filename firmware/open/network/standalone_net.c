#include "standalone_net.h"
#include "dhcp.h"
#include "link.h"
#include "tcp/port.h"
#include "../stream/radio_http.h"
#include "../stream/radio_m3u.h"
#include "../ui/noxon_ui.h"
#include "lwip/dns.h"
#include "lwip/etharp.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include <string.h>
#ifdef NX_BOARD_TLS
#include "stream_tls.h"
#ifdef NX_BOARD_IR_DIAG
#include "../standalone/board_keys.h"
#endif
#ifndef NX_TLS_MIN_UTC
#define NX_TLS_MIN_UTC 1577836800u
#endif
#endif

enum {
    DHCP_PACKET_SIZE = 300,
    DHCP_RETRIES = 4,
    BOOTP_FLAGS_HIGH = 10,
    BOOTP_BROADCAST = 0x80,
    HTTP_TIMEOUT_MS = 15000,
    HTTP_FOLLOW_LIMIT = 6,
    HTTP_HOST_MAX = 253,
    HTTP_PATH_MAX = RADIO_HTTP_LOCATION_LIMIT,
    HTTP_RX_CAPACITY = TCP_WND,
    HTTP_RX_CHUNK = TCP_MSS,
    HTTP_RX_STEPS = 2,
    M3U_BODY_LIMIT = 8192,
    WINDOW_ACK_RETRY_MS = 2,
    WINDOW_REFRESH_MS = 240,
    WINDOW_REFRESH_MAX_MS = 1920,
    WINDOW_IDLE_MS = 2500,
};

enum dhcp_state { DHCP_IDLE, DHCP_SELECTING, DHCP_REQUESTING, DHCP_BOUND };

enum {
    NTP_PORT = 123, NTP_LENGTH = 48, NTP_DNS_MS = 12000, NTP_TIMEOUT_MS = 3000,
    NTP_RETRY_MS = 64000, NTP_POLL_MS = 3600000, NTP_BACKOFF_MS = 7200000
};
enum ntp_phase { NTP_IDLE, NTP_DNS, NTP_SEND, NTP_REPLY, NTP_SLEEP };

/* One unicast SNTP exchange at a time. Never use the stream's TCP PCB,
 * DNS token, receive window or decode buffer for clock traffic. */
static struct {
    char host[64];
    enum ntp_phase phase;
    struct udp_pcb *pcb;
    ip_addr_t address;
    uint32_t token, cookie[2], deadline, retry_ms, sample;
} ntp;

struct fetch {
    struct tcp_pcb *tcp;
    struct radio_http http;
    struct nx_net_stream_stats stats;
    char host[HTTP_HOST_MAX + 1], path[HTTP_PATH_MAX + 1];
    uint8_t input[HTTP_RX_CAPACITY];
    uint8_t playlist[M3U_BODY_LIMIT];
    unsigned port, redirects, request, token;
    uint32_t last_progress, received, window_ack_at, window_refresh_at, last_received_at;
    unsigned input_head, input_size;
    int active, connected, request_sent, eof, failed, window_ack_pending;
    int secure;
    int relax_playlist;
    size_t playlist_size;
    unsigned window_refresh_delay;
    int window_limited, saw_tcp_payload;
#ifdef NX_BOARD_TLS
    int tls_started;
#endif
};

#ifdef NX_BOARD_TLS
static struct nx_stream_tls tls;
static br_hmac_drbg_context tls_random;
static int tls_random_ready;
#endif

static struct {
    struct nx_net_ops ops;
    struct nx_lwip_ethernet ethernet;
    struct nx_net_ipv4 settings;
    struct fetch stream;
    struct dhcp_lease lease;
    unsigned config_request, attempts;
    uint32_t xid, retry_at, lease_tick, lease_remaining;
    enum dhcp_state dhcp_state;
    uint8_t dhcp_frame[NX_UDP_PAYLOAD_OFFSET + DHCP_PACKET_SIZE];
    char scratch[HTTP_HOST_MAX + HTTP_PATH_MAX + 128];
    int configured, dhcp, dhcp_request_unicast, link, ready;
} net;

static const struct nx_net_ipv4 no_address;
static const uint8_t broadcast_mac[6] = {255, 255, 255, 255, 255, 255};
static const uint8_t zero_mac[6];

static int valid_mac(const uint8_t mac[6])
{
    return mac && !(mac[0] & 1u) && memcmp(mac, zero_mac, sizeof zero_mac) != 0;
}
static const uint8_t broadcast_ip[4] = {255, 255, 255, 255};

static uint32_t millis(void)
{
    return net.ops.millis(net.ops.context);
}

static void trace_stream(const char *text)
{
    if (net.ops.stream_log) net.ops.stream_log(text);
}

static int deadline_reached(uint32_t now, uint32_t end)
{
    return now - end < UINT32_C(0x80000000);
}

static void ntp_cancel(void)
{
    if (ntp.pcb) udp_remove(ntp.pcb);
    ntp.pcb = NULL;
    ntp.phase = NTP_IDLE;
}

int nx_net_ntp_set_server(const char *host)
{
    if (!host) return 0;
    if (!strcmp(host, ntp.host)) return 1;
    size_t n = 0;
    for (; host[n]; ++n) {
        char ch = host[n];
        if (n >= sizeof ntp.host - 1 ||
            !((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
              (ch >= '0' && ch <= '9') || ch == '-' || ch == '.')) return 0;
    }
    ntp_cancel();
    memcpy(ntp.host, host, n + 1);
    ntp.sample = 0;
    ntp.retry_ms = NTP_RETRY_MS;
    return 1;
}

int nx_net_ntp_take(uint32_t *unix_seconds)
{
    if (!unix_seconds || !ntp.sample) return 0;
    *unix_seconds = ntp.sample;
    ntp.sample = 0;
    return 1;
}

static void ntp_sleep(uint32_t delay)
{
    ntp_cancel();
    ntp.phase = NTP_SLEEP;
    ntp.deadline = millis() + delay;
}

static void ntp_retry(void)
{
    ntp_sleep(ntp.retry_ms);
    ntp.retry_ms = ntp.retry_ms < NTP_POLL_MS / 2 ? 2 * ntp.retry_ms : NTP_POLL_MS;
}

static uint32_t ntp_word(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void ntp_receive(void *context, struct udp_pcb *pcb, struct pbuf *p,
                        const ip_addr_t *address, u16_t port)
{
    (void)context;
    uint8_t reply[NTP_LENGTH];
    uint32_t now = millis();
    int valid = ntp.phase == NTP_REPLY && pcb == ntp.pcb && port == NTP_PORT &&
                ip_addr_eq(address, &ntp.address) && !deadline_reached(now, ntp.deadline) &&
                p->tot_len == NTP_LENGTH && pbuf_copy_partial(p, reply, sizeof reply, 0) == NTP_LENGTH;
    pbuf_free(p);
    if (!valid) return;
    unsigned version = (reply[0] >> 3) & 7;
    if ((reply[0] & 7) != 4 || (version != 3 && version != 4) ||
        memcmp(reply + 24, ntp.cookie, sizeof ntp.cookie)) return;
    if (!reply[1]) { /* Kiss-o'-Death, only after matching the origin timestamp. */
        ntp_sleep(NTP_BACKOFF_MS);
        return;
    }
    if ((reply[0] >> 6) == 3 || reply[1] > 15) return;
    uint32_t seconds = ntp_word(reply + 40), fraction = ntp_word(reply + 44);
    if (!seconds && !fraction) return;
    /* Unsigned subtraction unfolds the 2036 NTP rollover. Restrict the
     * display to 2020..2099 and include half of the short round trip. */
    uint32_t elapsed = now - (ntp.deadline - NTP_TIMEOUT_MS);
    uint32_t ms = ((fraction >> 16) * 1000u >> 16) + elapsed / 2u;
    uint32_t utc = seconds - UINT32_C(2208988800) + ms / 1000u;
    if (utc < UINT32_C(1577836800) || utc >= UINT32_C(4102444800)) return;
    ntp.sample = utc;
    ntp.retry_ms = NTP_RETRY_MS;
    ntp_sleep(NTP_POLL_MS);
}

static int ntp_send(void)
{
    struct netif *interface = &net.ethernet.netif;
    ntp.pcb = udp_new_ip_type(IPADDR_TYPE_V4);
    if (!ntp.pcb) return 0;
    udp_bind_netif(ntp.pcb, interface);
    u16_t port = (u16_t)(49152u | (net.ops.random(net.ops.context) & 0x3fffu));
    if (udp_bind(ntp.pcb, netif_ip_addr4(interface), port) != ERR_OK ||
        udp_connect(ntp.pcb, &ntp.address, NTP_PORT) != ERR_OK) return 0;
    udp_recv(ntp.pcb, ntp_receive, NULL);
    struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, NTP_LENGTH, PBUF_RAM);
    if (!p) return 0;
    /* Before first sync there is no wall clock. Use an opaque transmit
     * timestamp and require an exact eight-byte echo in the server response. */
    uint8_t query[NTP_LENGTH] = {0x23}; /* NTPv4 client */
    ntp.cookie[0] = net.ops.random(net.ops.context);
    ntp.cookie[1] = net.ops.random(net.ops.context) ^ ntp.token;
    if (!ntp.cookie[0] && !ntp.cookie[1]) ntp.cookie[1] = 1;
    memcpy(query + 40, ntp.cookie, sizeof ntp.cookie);
    int ok = pbuf_take(p, query, sizeof query) == ERR_OK && udp_send(ntp.pcb, p) == ERR_OK;
    pbuf_free(p);
    return ok;
}

static void ntp_resolved(const char *name, const ip_addr_t *ip, void *token)
{
    (void)name;
    if (ntp.phase != NTP_DNS || ntp.token != (uint32_t)(uintptr_t)token) return;
    if (deadline_reached(millis(), ntp.deadline) || !ip || !ip4_addr1(ip) ||
        ip4_addr1(ip) >= 224 || ip_addr_isloopback(ip) || ip_addr_isbroadcast(ip, &net.ethernet.netif) ||
        ip_addr_eq(ip, netif_ip_addr4(&net.ethernet.netif))) {
        ntp_retry();
        return;
    }
    ntp.address = *ip;
    ntp.phase = NTP_SEND;
}

static void ntp_run(uint32_t now)
{
    if (!ntp.host[0] || !net.ready || !net.link) return;
    if (ntp.phase == NTP_IDLE || (ntp.phase == NTP_SLEEP && deadline_reached(now, ntp.deadline))) {
        ntp.phase = NTP_DNS;
        ntp.deadline = now + NTP_DNS_MS;
        void *token = (void *)(uintptr_t)++ntp.token;
        ip_addr_t ip;
        err_t error = dns_gethostbyname(ntp.host, &ip, ntp_resolved, token);
        if (error == ERR_OK) ntp_resolved(ntp.host, &ip, token);
        else if (error != ERR_INPROGRESS) ntp_retry();
    } else if (ntp.phase == NTP_SEND) {
        ntp.deadline = now + NTP_TIMEOUT_MS;
        ntp.phase = NTP_REPLY;
        if (!ntp_send()) ntp_retry();
    } else if ((ntp.phase == NTP_DNS || ntp.phase == NTP_REPLY) && deadline_reached(now, ntp.deadline)) {
        ntp_retry();
    }
}

static char *decimal(char *output, unsigned value)
{
    char digits[5];
    unsigned count = 0;
    do {
        digits[count++] = '0' + (char)(value % 10);
        value /= 10;
    } while (value);
    do {
        *output++ = digits[--count];
    } while (count);
    return output;
}

static void report_address(int state, const uint8_t *ip)
{
    char address[16];
    char *end = address;
    if (ip) {
        for (unsigned i = 0; i < 4; ++i) {
            if (i) *end++ = '.';
            end = decimal(end, ip[i]);
        }
    }
    *end = '\0';
    net.ops.network(net.ops.context, net.config_request, state, address);
}

static void set_address(const struct nx_net_ipv4 *values, int ready)
{
    if (!ready && ntp.phase != NTP_SLEEP) ntp_cancel();
    struct nx_lwip_ipv4 ip;
    memcpy(ip.address, values->address, sizeof ip.address);
    memcpy(ip.mask, values->mask, sizeof ip.mask);
    memcpy(ip.gateway, values->gateway, sizeof ip.gateway);
    nx_lwip_set_ipv4(&net.ethernet, &ip);
    const uint8_t *d = values->dns;
    ip_addr_t dns;
    IP_ADDR4(&dns, d[0], d[1], d[2], d[3]);
    dns_setserver(0, &dns);
    net.ready = ready;
    if (ready) report_address(NX_NET_UP, ip.address);
}

static void close_transport(int graceful)
{
    struct fetch *stream = &net.stream;
    struct tcp_pcb *tcp = stream->tcp;
    stream->tcp = NULL;
    stream->input_head = stream->input_size = 0;
    stream->connected = 0;
    stream->request_sent = 0;
    stream->eof = 0;
    stream->failed = 0;
    stream->window_ack_pending = 0;
    stream->window_refresh_delay = 0;
    stream->window_limited = 0;
    stream->saw_tcp_payload = 0;
#ifdef NX_BOARD_TLS
    if (stream->secure && !tls_random_ready && net.ops.tls_seed_cancel)
        net.ops.tls_seed_cancel(net.ops.context);
    stream->tls_started = 0;
#endif
    if (!tcp) return;
    tcp_err(tcp, NULL);
    tcp_recv(tcp, NULL);
    if (!graceful || tcp_close(tcp) != ERR_OK) tcp_abort(tcp);
}

static void end_fetch(int error)
{
    struct fetch *stream = &net.stream;
    if (!stream->active) return;
    unsigned request = stream->request;
    stream->active = 0;
    close_transport(!error);
    net.ops.ended(net.ops.context, request, error);
}

static void dhcp_begin(uint32_t now)
{
    uint32_t xid = net.ops.random(net.ops.context);
    net.xid = xid == net.xid ? xid + 1u : xid;
    net.attempts = 0;
    net.retry_at = now;
    net.dhcp_state = DHCP_SELECTING;
    report_address(NX_NET_CONNECTING, NULL);
}

static void configure_link(void)
{
    net.dhcp_state = DHCP_IDLE;
    set_address(&no_address, 0);
    if (!net.link) report_address(NX_NET_DOWN, NULL);
    else if (net.dhcp) dhcp_begin(millis());
    else set_address(&net.settings, 1);
}

int nx_net_init(const struct nx_net_ops *ops, const uint8_t mac[6])
{
    if (!ops || !ops->millis || !ops->random || !ops->transmit || !ops->network ||
        !ops->mp3 || !ops->ended || !valid_mac(mac)) return 0;
    const struct nx_lwip_time time = {ops->millis, ops->random, ops->context};
    const struct nx_lwip_ipv4 ip = {{0}, {0}, {0}};
    if (!nx_lwip_start(&time) ||
        !nx_lwip_attach(&net.ethernet, mac, &ip, ops->transmit, ops->context)) return 0;
    net.ops = *ops;
    netif_set_default(&net.ethernet.netif);
    return 1;
}

int nx_net_use_mac(const uint8_t mac[6])
{
    if (!net.ethernet.attached || net.link || !valid_mac(mac)) return 0;
    if (!memcmp(net.ethernet.mac, mac, 6)) return 1;
    etharp_cleanup_netif(&net.ethernet.netif);
    memcpy(net.ethernet.mac, mac, 6);
    memcpy(net.ethernet.netif.hwaddr, mac, 6);
    return 1;
}

void nx_net_dhcp_request_unicast(int enabled)
{
    net.dhcp_request_unicast = enabled != 0;
}

void nx_net_configure(unsigned request, int dhcp, const struct nx_net_ipv4 *settings)
{
    if (!net.ethernet.attached) return;
    end_fetch(1);
    net.configured = 1;
    net.config_request = request;
    net.dhcp = dhcp != 0;
    net.settings = settings ? *settings : no_address;
    if (!net.dhcp && net.settings.address[0] == 0) {
        net.dhcp_state = DHCP_IDLE;
        set_address(&no_address, 0);
        report_address(NX_NET_ERROR, NULL);
        net.configured = 0;
        return;
    }
    configure_link();
}

void nx_net_link(int up)
{
    if (!net.ethernet.attached || net.link == (up != 0)) return;
    if (!up) end_fetch(1);
    net.link = up != 0;
    nx_lwip_link(&net.ethernet, net.link);
    if (net.configured) configure_link();
}

static int receive_dhcp(const uint8_t *frame, size_t size)
{
    struct nx_udp_packet packet;
    if (net.dhcp_state != DHCP_SELECTING && net.dhcp_state != DHCP_REQUESTING)
        return 0;
    if (!nx_udp_parse(frame, size, &packet) || packet.source.port != 67 ||
        packet.destination.port != 68 ||
        (memcmp(packet.destination.mac, broadcast_mac, 6) != 0 &&
         memcmp(packet.destination.mac, net.ethernet.mac, 6) != 0)) return 0;
    const uint8_t *server = net.dhcp_state == DHCP_REQUESTING ? net.lease.server : NULL;
    struct dhcp_lease reply;
    switch (dhcp_reply(packet.payload, packet.payload_size, net.xid,
                       net.ethernet.mac, server, &reply)) {
    case DHCP_OFFER:
        if (net.ops.dhcp_log) net.ops.dhcp_log("LAN DHCP OFFER\r\n");
        net.lease = reply;
        net.attempts = 0;
        net.retry_at = millis();
        net.dhcp_state = DHCP_REQUESTING;
        break;
    case DHCP_ACK:
        if (memcmp(reply.address, net.lease.address, 4) == 0) {
            struct nx_net_ipv4 ip;
            memcpy(ip.address, reply.address, 4);
            memcpy(ip.mask, reply.mask, 4);
            memcpy(ip.gateway, reply.router, 4);
            memcpy(ip.dns, reply.dns, 4);
            net.dhcp_state = DHCP_BOUND;
            net.lease_tick = millis();
            net.lease_remaining = reply.seconds;
            if (net.ops.dhcp_log) net.ops.dhcp_log("LAN DHCP ACK\r\n");
            set_address(&ip, 1);
        }
        break;
    case DHCP_NAK:
        if (net.ops.dhcp_log) net.ops.dhcp_log("LAN DHCP NAK\r\n");
        dhcp_begin(millis());
        break;
    }
    return 1;
}

void nx_net_receive(const uint8_t *frame, size_t size)
{
    if (net.link && !receive_dhcp(frame, size))
        if (nx_lwip_receive(&net.ethernet, frame, size) != ERR_OK && net.stream.active)
            ++net.stream.stats.ingress_rejected;
}

static int send_dhcp(void)
{
    const struct dhcp_lease *offer = net.dhcp_state == DHCP_REQUESTING ? &net.lease : NULL;
    uint8_t *payload = net.dhcp_frame + NX_UDP_PAYLOAD_OFFSET;
    size_t size = dhcp_initial(payload, DHCP_PACKET_SIZE, net.xid, net.ethernet.mac, offer);
    if (size && net.dhcp_request_unicast) payload[BOOTP_FLAGS_HIGH] &= (uint8_t)~BOOTP_BROADCAST;
    struct nx_udp_packet packet = {
        .source.port = 68, .destination.port = 67,
        .identification = (uint16_t)net.xid, .ttl = 64,
        .payload = payload, .payload_size = size
    };
    memcpy(packet.source.mac, net.ethernet.mac, 6);
    memcpy(packet.destination.mac, broadcast_mac, 6);
    memcpy(packet.destination.ip, broadcast_ip, 4);
    size = size ? nx_udp_build(net.dhcp_frame, sizeof net.dhcp_frame, &packet) : 0;
    if (!size || !net.ops.transmit(net.ops.context, net.dhcp_frame, size)) return 0;
    if (net.ops.dhcp_log)
        net.ops.dhcp_log(offer ? "LAN DHCP REQUEST\r\n" : "LAN DHCP DISCOVER\r\n");
    return 1;
}

static void dhcp_run(uint32_t now)
{
    switch (net.dhcp_state) {
    case DHCP_SELECTING:
    case DHCP_REQUESTING:
        if (!deadline_reached(now, net.retry_at)) break;
        if (net.attempts == DHCP_RETRIES) dhcp_begin(now);
        if (send_dhcp()) {
            uint32_t jitter = net.ops.random(net.ops.context) & 255u;
            net.retry_at = now + (1000u << net.attempts) + jitter;
            ++net.attempts;
        } else {
            net.retry_at = now + 50u;
        }
        break;
    case DHCP_BOUND:
        if (net.lease_remaining != UINT32_MAX) {
            uint32_t elapsed = (now - net.lease_tick) / 1000u;
            if (elapsed < net.lease_remaining) {
                net.lease_tick += elapsed * 1000u;
                net.lease_remaining -= elapsed;
            } else {
                end_fetch(1);
                set_address(&no_address, 0);
                dhcp_begin(now);
            }
        }
        break;
    case DHCP_IDLE:
        break;
    }
}

static int set_path(struct fetch *stream, const char *path)
{
    unsigned size = 0;
    if (*path != '/') stream->path[size++] = '/';
    while (*path && *path != '#') {
        unsigned char ch = (unsigned char)*path++;
        if (ch <= 32 || ch >= 127 || size == HTTP_PATH_MAX) return 0;
        stream->path[size++] = (char)ch;
    }
    stream->path[size] = '\0';
    return 1;
}

static int scheme_is(const char *url, const char *scheme)
{
    for (; *scheme; ++url, ++scheme) {
        char ch = *url;
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
        if (ch != *scheme) return 0;
    }
    return 1;
}

static int host_is(const char *host, const char *expected)
{
    return strlen(host) == strlen(expected) && scheme_is(host, expected);
}

static int path_is(const char *path, const char *expected)
{
    size_t length = strlen(expected);
    return !strncmp(path, expected, length) && (path[length] == '\0' || path[length] == '?');
}

static int relative_path(struct fetch *stream, const char *reference)
{
    if (!*reference || *reference == '#') return 0;
    if (*reference == '/') return set_path(stream, reference);
    for (const char *p = reference; *p && *p != '/' && *p != '?' && *p != '#'; ++p)
        if (*p == ':') return 0;

    size_t prefix = 0;
    while (stream->path[prefix] && stream->path[prefix] != '?') ++prefix;
    if (*reference != '?') {
        while (prefix && stream->path[prefix - 1] != '/') --prefix;
        while (scheme_is(reference, "./") || scheme_is(reference, "../")) {
            if (reference[1] == '.') {
                reference += 3;
                if (prefix > 1) {
                    --prefix;
                    while (prefix > 1 && stream->path[prefix - 1] != '/') --prefix;
                }
            } else reference += 2;
        }
    }

    size_t length = 0;
    while (reference[length] && reference[length] != '#') {
        if (reference[length] == '\\' || prefix + length == HTTP_PATH_MAX) return 0;
        ++length;
    }
    memcpy(net.scratch, stream->path, prefix);
    memcpy(net.scratch + prefix, reference, length);
    net.scratch[prefix + length] = '\0';
    return set_path(stream, net.scratch);
}

static int m3u_path(const char *path)
{
    size_t size = 0;
    while (path[size] && path[size] != '?') ++size;
    return (size >= 4 && scheme_is(path + size - 4, ".m3u")) ||
           (size >= 5 && scheme_is(path + size - 5, ".m3u8"));
}

static int parse_url(struct fetch *stream, const char *url, int redirect)
{
    if (!url) return 0;
    if (scheme_is(url, "https://")) {
        stream->secure = 1;
        url += 8;
    } else if (scheme_is(url, "http://")) {
        if (redirect && stream->secure) return 0;
        stream->secure = 0;
        url += 7;
    } else if (redirect && url[0] == '/' && url[1] == '/') url += 2;
    else if (redirect) return relative_path(stream, url);
    else return 0;

    unsigned n = 0;
    while (*url && *url != ':' && *url != '/' && *url != '?' && *url != '#') {
        char ch = *url++;
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
              (ch >= '0' && ch <= '9') || ch == '-' || ch == '.') ||
            n == HTTP_HOST_MAX) return 0;
        stream->host[n++] = ch;
    }
    if (!n) return 0;
    stream->host[n] = '\0';
    if (stream->secure) {
        ip4_addr_t numeric;
        /* This TLS verifier authenticates DNS names. */
        if (ip4addr_aton(stream->host, &numeric)) return 0;
        if (n > 1 && stream->host[n - 1] == '.') stream->host[n - 1] = '\0';
    }
    stream->port = stream->secure ? 443 : 80;
    if (*url == ':') {
        unsigned port = 0;
        ++url;
        while (*url >= '0' && *url <= '9') {
            port = port * 10u + (unsigned)(*url++ - '0');
            if (port > 65535u) return 0;
        }
        if (!port || (*url && *url != '/' && *url != '?' && *url != '#')) return 0;
        stream->port = port;
    }
    return set_path(stream, url);
}

static void tcp_failed(void *context, err_t error)
{
    struct fetch *stream = context;
    (void)error;
    stream->tcp = NULL;
    stream->failed = 1;
}

static err_t tcp_ready(void *context, struct tcp_pcb *tcp, err_t error)
{
    struct fetch *stream = context;
    (void)tcp;
    stream->connected = error == ERR_OK;
    stream->failed = error != ERR_OK;
    stream->last_progress = millis();
    return ERR_OK;
}

static err_t tcp_receive(void *context, struct tcp_pcb *tcp, struct pbuf *p, err_t error)
{
    struct fetch *stream = context;
    if (error != ERR_OK) {
        if (p) pbuf_free(p);
        stream->failed = 1;
    } else if (!p) {
        stream->eof = 1;
    } else {
        /* Buffer one advertised receive window. Credit is returned only
         * when the parser or decoder consumes the bytes. Freeing each pbuf
         * here leaves the small Ethernet pool available for later frames. */
        unsigned size = p->tot_len;
        ++stream->stats.tcp_input_calls;
        if (size > HTTP_RX_CAPACITY - stream->input_size) {
            stream->stats.refused_bytes += size;
            return ERR_MEM;
        }
        unsigned tail = (stream->input_head + stream->input_size) % HTTP_RX_CAPACITY;
        unsigned first = HTTP_RX_CAPACITY - tail;
        if (first > size) first = size;
        if (pbuf_copy_partial(p, stream->input + tail, (u16_t)first, 0) != first ||
            (size > first && pbuf_copy_partial(p, stream->input, (u16_t)(size - first),
                                              (u16_t)first) != size - first)) {
            stream->failed = 1;
        } else {
            uint32_t now = millis();
            uint32_t pause = now - stream->last_received_at;
            if (stream->saw_tcp_payload && pause > stream->stats.rx_pause_peak_ms)
                stream->stats.rx_pause_peak_ms = pause;
            stream->last_received_at = now;
            stream->saw_tcp_payload = 1;
            stream->window_refresh_at = now + WINDOW_IDLE_MS;
            stream->window_refresh_delay = 0;
            stream->window_limited = tcp->rcv_wnd <= TCP_MSS;
            stream->input_size += size;
            stream->stats.ring_bytes = stream->input_size;
            if (stream->input_size > stream->stats.ring_peak)
                stream->stats.ring_peak = stream->input_size;
        }
        pbuf_free(p);
    }
    stream->last_progress = millis();
    return ERR_OK;
}

static int connect_fetch(struct fetch *stream, const ip_addr_t *address)
{
    trace_stream("LAN TCP connect\r\n");
    struct tcp_pcb *tcp = tcp_new_ip_type(IPADDR_TYPE_V4);
    if (!tcp) return 0;
    stream->tcp = tcp;
    tcp_bind_netif(tcp, &net.ethernet.netif);
    tcp_arg(tcp, stream);
    tcp_err(tcp, tcp_failed);
    tcp_recv(tcp, tcp_receive);
    return tcp_connect(tcp, address, (u16_t)stream->port, tcp_ready) == ERR_OK;
}

static void dns_done(const char *name, const ip_addr_t *address, void *token)
{
    (void)name;
    struct fetch *stream = &net.stream;
    if (stream->active && stream->token == (unsigned)(uintptr_t)token) {
        stream->failed = !address || !connect_fetch(stream, address);
        stream->last_progress = millis();
    }
}

static int open_tcp(struct fetch *stream)
{
    trace_stream("LAN DNS lookup\r\n");
    ip_addr_t address;
    err_t error = dns_gethostbyname(stream->host, &address, dns_done,
                                   (void *)(uintptr_t)stream->token);
    return error == ERR_INPROGRESS || (error == ERR_OK && connect_fetch(stream, &address));
}

static int open_fetch(struct fetch *stream)
{
    radio_http_init(&stream->http);
    if (m3u_path(stream->path)) radio_http_expect_m3u(&stream->http);
    stream->stats.ring_bytes = 0;
    stream->last_progress = millis();
    stream->received = 0;
    stream->playlist_size = 0;
    ++stream->token;
    if (!stream->secure) return open_tcp(stream);
#ifdef NX_BOARD_TLS
    trace_stream("LAN HTTPS waiting for time and entropy\r\n");
    return 1;
#else
    return 0;
#endif
}

void nx_net_play(unsigned request, const char *url)
{
    struct fetch *stream = &net.stream;
    if (!net.ethernet.attached) return;
    close_transport(0);
    stream->stats = (struct nx_net_stream_stats){0};
    stream->active = 1;
    stream->request = request;
    stream->redirects = 0;
    stream->secure = 0;
    stream->relax_playlist = 0;
    if (!net.ready || !parse_url(stream, url, 0)) {
        end_fetch(1);
        return;
    }
    /* The publisher's Relax playlist currently selects AAC. Retain the
     * saved playlist and check its contents at every Play. Use the
     * documented MP3 entry only if this playlist still offers just AAC. */
    stream->relax_playlist = stream->secure && stream->port == 443 &&
        (host_is(stream->host, "absolutradio.de") ||
         host_is(stream->host, "www.absolutradio.de")) &&
        (path_is(stream->path, "/api/m3u/relax.m3u") ||
         path_is(stream->path, "/playlist/absolut-relax-mp3.m3u"));
    if (!open_fetch(stream)) end_fetch(1);
}

void nx_net_stop(unsigned request)
{
    (void)request;
    net.stream.active = 0;
    close_transport(0);
}

int nx_net_stream_is_aac(unsigned request)
{
    const struct fetch *stream = &net.stream;
    return stream->active && stream->request == request && radio_http_is_aac(&stream->http);
}

int nx_net_stream_is_opus(unsigned request)
{
    const struct fetch *stream = &net.stream;
    return stream->active && stream->request == request && radio_http_is_opus(&stream->http);
}

enum nx_net_stream_transport nx_net_stream_transport(unsigned request)
{
    const struct fetch *stream = &net.stream;
    if (!stream->active || stream->request != request) return NX_NET_STREAM_NONE;
    return stream->secure ? NX_NET_STREAM_HTTPS : NX_NET_STREAM_HTTP;
}

struct nx_net_stream_stats nx_net_stream_stats(void)
{
    return net.stream.stats;
}

unsigned nx_net_stream_buffer_capacity(void)
{
    return HTTP_RX_CAPACITY;
}

static char *append(char *out, const char *text)
{
    while (*text) *out++ = *text++;
    return out;
}

static size_t make_request(const struct fetch *stream)
{
    char *out = append(net.scratch, "GET ");
    out = append(out, stream->path);
    out = append(out, " HTTP/1.0\r\nHost: ");
    out = append(out, stream->host);
    if (stream->port != (stream->secure ? 443u : 80u)) {
        *out++ = ':';
        out = decimal(out, stream->port);
    }
    out = append(out, "\r\nIcy-MetaData: 0\r\nConnection: close\r\n\r\n");
    return (size_t)(out - net.scratch);
}

static void send_request(struct fetch *stream)
{
    size_t size = make_request(stream);
    err_t error = tcp_write(stream->tcp, net.scratch, (u16_t)size,
                            TCP_WRITE_FLAG_COPY);
    if (error == ERR_MEM) return;
    if (error != ERR_OK) {
        end_fetch(1);
        return;
    }
    stream->request_sent = 1;
    trace_stream("LAN HTTP GET\r\n");
    (void)tcp_output(stream->tcp);
}

static void consume(struct fetch *stream, size_t consumed)
{
    if (!consumed) return;
    stream->input_head = (stream->input_head + consumed) % HTTP_RX_CAPACITY;
    stream->input_size -= consumed;
    stream->stats.ring_bytes = stream->input_size;
    stream->stats.credit_bytes += (uint32_t)consumed;
    struct tcp_pcb *tcp = stream->tcp;
    int ack_was_pending = tcp->flags & TF_ACK_NOW;
    tcp_recved(tcp, (u16_t)consumed);
    stream->last_progress = millis();
    if (stream->window_limited && tcp->rcv_ann_wnd >= TCP_WND_UPDATE_THRESHOLD) {
        stream->window_refresh_at = stream->last_progress + WINDOW_REFRESH_MS;
        stream->window_refresh_delay = WINDOW_REFRESH_MS;
        stream->window_limited = 0;
    }
    if (tcp->flags & TF_ACK_NOW) {
        /* tcp_recved tried to reopen the receive window, but transmission
         * can fail while the MACB descriptors are full. The lwIP fast
         * timer can later clear the ACK flags even if its own send fails. */
        if (!stream->window_ack_pending) {
            stream->window_ack_pending = 1;
            stream->window_ack_at = stream->last_progress + WINDOW_ACK_RETRY_MS;
        }
    } else if (ack_was_pending) {
        stream->window_ack_pending = 0;
    }
}

static void retry_window_ack(struct fetch *stream, uint32_t now)
{
    if (!stream->window_ack_pending || !deadline_reached(now, stream->window_ack_at)) return;
    struct tcp_pcb *tcp = stream->tcp;
    tcp_set_flags(tcp, TF_ACK_NOW);
    if (tcp_output(tcp) == ERR_OK && !(tcp->flags & TF_ACK_NOW))
        stream->window_ack_pending = 0;
    else
        stream->window_ack_at = now + WINDOW_ACK_RETRY_MS;
}

static void refresh_receive_window(struct fetch *stream, uint32_t now)
{
    /* A WiFi frame can be accepted by linkoutput and then lost on air. If
     * the peer missed the reopening ACK it may wait for a persist probe.
     * Retry promptly after a near closure, or after a payload pause with
     * room in the receive ring. The latter covers a short final burst
     * that did not itself close the local window. Stop on fresh payload
     * or the normal transport timeout. lwIP owns the sequence and credit. */
    if (!stream->saw_tcp_payload || stream->eof || stream->window_ack_pending ||
        !deadline_reached(now, stream->window_refresh_at)) return;
    unsigned delay = stream->window_refresh_delay;
    if (!delay && (stream->input_size || stream->http.result != RADIO_HTTP_AUDIO)) return;
    struct tcp_pcb *tcp = stream->tcp;
    if (tcp->rcv_ann_wnd < TCP_WND_UPDATE_THRESHOLD) return;
    tcp_set_flags(tcp, TF_ACK_NOW);
    if (tcp_output(tcp) == ERR_OK && !(tcp->flags & TF_ACK_NOW)) {
        ++stream->stats.window_resends;
        stream->window_refresh_delay = delay && delay < WINDOW_REFRESH_MAX_MS ?
                                       delay * 2 : WINDOW_REFRESH_MAX_MS;
        stream->window_refresh_at = now + stream->window_refresh_delay;
    } else {
        /* Use the normal TX-backpressure retry when the frame wasn't queued. */
        stream->window_ack_pending = 1;
        stream->window_ack_at = now + WINDOW_ACK_RETRY_MS;
        stream->window_refresh_at = now + (delay ? delay : WINDOW_REFRESH_MAX_MS);
    }
}

static size_t buffered_input_size(const struct fetch *stream)
{
    size_t size = HTTP_RX_CAPACITY - stream->input_head;
    if (size > stream->input_size) size = stream->input_size;
    return size > HTTP_RX_CHUNK ? HTTP_RX_CHUNK : size;
}

static void follow(struct fetch *stream, const char *location)
{
    close_transport(0);
    if (++stream->redirects > HTTP_FOLLOW_LIMIT ||
        !parse_url(stream, location, 1) || !open_fetch(stream)) end_fetch(1);
}

static void finish_playlist(struct fetch *stream)
{
    enum radio_m3u_result result = radio_m3u_parse(stream->playlist, stream->playlist_size,
                                                   stream->http.location,
                                                   sizeof stream->http.location);
    if (result == RADIO_M3U_AAC_ONLY && stream->relax_playlist) {
        stream->relax_playlist = 0;
        trace_stream("LAN M3U: Absolut Relax MP3 entry\r\n");
        follow(stream, "https://absolut-relax.live-sm.absolutradio.de/absolut-relax/stream/mp3");
        return;
    }
    int supported = result == RADIO_M3U_URL;
#ifdef NOXON_AAC
    supported = supported || result == RADIO_M3U_AAC_ONLY;
#endif
#ifdef NOXON_OPUS
    supported = supported || result == RADIO_M3U_OPUS_ONLY;
#endif
    if (supported) {
        trace_stream("LAN M3U stream selected\r\n");
        follow(stream, stream->http.location);
    } else {
        trace_stream("LAN M3U has no supported stream\r\n");
        end_fetch(1);
    }
}

static size_t read_playlist(struct fetch *stream, const uint8_t *input, size_t size)
{
    size_t capacity = sizeof stream->playlist;
    if (stream->http.has_content_length) {
        if (stream->http.content_length > capacity) {
            end_fetch(1);
            return 0;
        }
        capacity = stream->http.content_length;
        if (size > capacity - stream->playlist_size) size = capacity - stream->playlist_size;
    } else if (size > capacity - stream->playlist_size) {
        end_fetch(1);
        return 0;
    }
    memcpy(stream->playlist + stream->playlist_size, input, size);
    stream->playlist_size += size;
    return size;
}

static size_t read_response(struct fetch *stream, const uint8_t *input, size_t size)
{
    size_t used;
    enum radio_http_result result = radio_http_feed(&stream->http, input, size, &used);
    if (result == RADIO_HTTP_ERROR) {
        trace_stream("LAN HTTP rejected\r\n");
        end_fetch(1);
        return 0;
    }
    if (result == RADIO_HTTP_REDIRECT) {
        trace_stream("LAN HTTP redirect\r\n");
        follow(stream, stream->http.location);
        return 0;
    }
    size_t available = size - used;
    if (result == RADIO_HTTP_PLAYLIST) {
        size_t body = read_playlist(stream, input + used, available);
        return stream->active ? used + body : 0;
    }
    if (result == RADIO_HTTP_AUDIO && available) {
        if (stream->http.has_content_length) {
            uint32_t remaining = stream->http.content_length - stream->received;
            if (available > remaining) available = remaining;
        }
        if (available) {
            size_t accepted = net.ops.mp3(net.ops.context, stream->request,
                                          input + used, available);
            if (accepted > available) {
                end_fetch(1);
                return 0;
            }
            if (accepted < available) ++stream->stats.blocked_calls;
            if (stream->http.has_content_length) stream->received += (uint32_t)accepted;
            else if (accepted) stream->received = 1;
            used += accepted;
        }
    }
    return used;
}

static void complete_response(struct fetch *stream)
{
    if (stream->http.result == RADIO_HTTP_PLAYLIST && stream->http.has_content_length &&
        stream->playlist_size == stream->http.content_length) {
        finish_playlist(stream);
        return;
    }
    if (stream->http.result == RADIO_HTTP_AUDIO && stream->http.has_content_length &&
        stream->received == stream->http.content_length) {
        trace_stream("LAN HTTP body complete\r\n");
        end_fetch(stream->received == 0);
    }
}

static void response_eof(struct fetch *stream)
{
    enum radio_http_result result = radio_http_eof(&stream->http);
    if (result == RADIO_HTTP_PLAYLIST &&
        (!stream->http.has_content_length || stream->playlist_size == stream->http.content_length)) {
        finish_playlist(stream);
        return;
    }
    end_fetch(result != RADIO_HTTP_AUDIO || !stream->received ||
              (stream->http.has_content_length && stream->received != stream->http.content_length));
}

#ifdef NX_BOARD_TLS
static void tls_failure(unsigned error)
{
    char log[40];
    char *end = append(log, "LAN TLS error ");
    end = decimal(end, error);
    end = append(end, "\r\n");
    *end = '\0';
    trace_stream(log);
    end_fetch(1);
}

static void open_tls(struct fetch *stream)
{
    unsigned char seed[NX_TLS_SEED_BYTES];
    if (!tls_random_ready) {
        int ready = net.ops.tls_seed ? net.ops.tls_seed(net.ops.context, seed) : -1;
        if (ready == 0) return;
        if (ready < 0) {
            trace_stream("LAN TLS hardware entropy unavailable\r\n");
            end_fetch(1);
            return;
        }
#ifdef NX_BOARD_IR_DIAG
        enum nx_keys_ir_phase phase = nx_keys_ir_phase_set(NX_KEYS_IR_TLS);
#endif
        br_hmac_drbg_init(&tls_random, &br_sha256_vtable, seed, sizeof seed);
#ifdef NX_BOARD_IR_DIAG
        nx_keys_ir_phase_set(phase);
#endif
        for (size_t i = 0; i < sizeof seed; ++i) ((volatile unsigned char *)seed)[i] = 0;
        tls_random_ready = 1;
    }
    uint32_t utc;
    if (!nx_clock_utc(&utc) || utc < NX_TLS_MIN_UTC) return;
#ifdef NX_BOARD_IR_DIAG
    enum nx_keys_ir_phase phase = nx_keys_ir_phase_set(NX_KEYS_IR_TLS);
#endif
    br_hmac_drbg_generate(&tls_random, seed, sizeof seed);
    int ok = nx_stream_tls_open(&tls, stream->host, utc, seed);
#ifdef NX_BOARD_IR_DIAG
    nx_keys_ir_phase_set(phase);
#endif
    for (size_t i = 0; i < sizeof seed; ++i) ((volatile unsigned char *)seed)[i] = 0;
    if (!ok) {
        tls_failure((unsigned)br_ssl_engine_last_error(&tls.client.eng));
        return;
    }
    stream->tls_started = 1;
    stream->last_progress = millis();
    if (!open_tcp(stream)) end_fetch(1);
}

static int tls_step(struct fetch *stream)
{
    br_ssl_engine_context *engine = &tls.client.eng;
    unsigned state = br_ssl_engine_current_state(engine);
    size_t size;
    if (state == BR_SSL_CLOSED) {
        int error = br_ssl_engine_last_error(engine);
        if (error) tls_failure((unsigned)error);
        else response_eof(stream);
    } else if (state & BR_SSL_SENDREC) {
        const unsigned char *data = br_ssl_engine_sendrec_buf(engine, &size);
        if (size > HTTP_RX_CHUNK) size = HTTP_RX_CHUNK;
        if (size > tcp_sndbuf(stream->tcp)) size = tcp_sndbuf(stream->tcp);
        if (!size) return 0;
        err_t error = tcp_write(stream->tcp, data, (u16_t)size, TCP_WRITE_FLAG_COPY);
        if (error == ERR_MEM) return 0;
        if (error != ERR_OK) {
            end_fetch(1);
            return 0;
        }
#ifdef NX_BOARD_IR_DIAG
        enum nx_keys_ir_phase phase = nx_keys_ir_phase_set(NX_KEYS_IR_TLS);
#endif
        br_ssl_engine_sendrec_ack(engine, size);
#ifdef NX_BOARD_IR_DIAG
        nx_keys_ir_phase_set(phase);
#endif
        (void)tcp_output(stream->tcp);
        stream->last_progress = millis();
        return 1;
    } else if ((state & BR_SSL_SENDAPP) && !stream->request_sent) {
        unsigned char *data = br_ssl_engine_sendapp_buf(engine, &size);
        size_t request_size = make_request(stream);
        if (request_size > size) {
            end_fetch(1);
            return 0;
        }
        memcpy(data, net.scratch, request_size);
#ifdef NX_BOARD_IR_DIAG
        enum nx_keys_ir_phase phase = nx_keys_ir_phase_set(NX_KEYS_IR_TLS);
#endif
        br_ssl_engine_sendapp_ack(engine, request_size);
        br_ssl_engine_flush(engine, 0);
#ifdef NX_BOARD_IR_DIAG
        nx_keys_ir_phase_set(phase);
#endif
        stream->request_sent = 1;
        trace_stream("LAN HTTPS verified and GET\r\n");
        return 1;
    } else if (state & BR_SSL_RECVAPP) {
        const unsigned char *data = br_ssl_engine_recvapp_buf(engine, &size);
        if (size > HTTP_RX_CHUNK) size = HTTP_RX_CHUNK;
        unsigned token = stream->token;
        size_t used = read_response(stream, data, size);
        if (!used) return 0;
#ifdef NX_BOARD_IR_DIAG
        enum nx_keys_ir_phase phase = nx_keys_ir_phase_set(NX_KEYS_IR_TLS);
#endif
        br_ssl_engine_recvapp_ack(engine, used);
#ifdef NX_BOARD_IR_DIAG
        nx_keys_ir_phase_set(phase);
#endif
        stream->last_progress = millis();
        complete_response(stream);
        return stream->active && stream->token == token;
    } else if ((state & BR_SSL_RECVREC) && stream->input_size) {
        unsigned char *data = br_ssl_engine_recvrec_buf(engine, &size);
        size_t buffered = buffered_input_size(stream);
        if (size > buffered) size = buffered;
        memcpy(data, stream->input + stream->input_head, size);
#ifdef NX_BOARD_IR_DIAG
        enum nx_keys_ir_phase phase = nx_keys_ir_phase_set(NX_KEYS_IR_TLS);
#endif
        uint32_t ticks = net.ops.tls_ticks ? net.ops.tls_ticks() : 0;
        br_ssl_engine_recvrec_ack(engine, size);
        if (net.ops.tls_ticks) {
            uint32_t elapsed = net.ops.tls_ticks() - ticks;
            uint32_t us = elapsed / 75;
            if (us > stream->stats.tls_record_peak_us) stream->stats.tls_record_peak_us = us;
        }
#ifdef NX_BOARD_IR_DIAG
        nx_keys_ir_phase_set(phase);
#endif
        consume(stream, size);
        return 1;
    } else if (stream->eof && !stream->input_size) {
        trace_stream("LAN TLS TCP EOF without close alert\r\n");
        end_fetch(1);
    }
    return 0;
}
#endif

static void fetch_run(uint32_t now)
{
    struct fetch *stream = &net.stream;
    if (!stream->active) return;
    if (stream->failed || now - stream->last_progress >= HTTP_TIMEOUT_MS) {
        if (stream->failed) trace_stream("LAN transport failed\r\n");
#ifdef NX_BOARD_TLS
        else if (stream->secure && !stream->tls_started)
            trace_stream("LAN HTTPS time or entropy not ready\r\n");
#endif
        else if (stream->input_size) trace_stream("LAN decoder input stalled\r\n");
        else trace_stream("LAN transport timeout\r\n");
        end_fetch(1);
        return;
    }
    retry_window_ack(stream, now);
    refresh_receive_window(stream, now);
#ifdef NX_BOARD_TLS
    if (stream->secure) {
        if (!stream->tls_started) open_tls(stream);
        else if (stream->connected) {
            for (unsigned step = 0; step < 2 * HTTP_RX_STEPS; ++step) {
                if (!tls_step(stream)) break;
                if (net.ops.service) net.ops.service();
            }
        }
        return;
    }
#endif
    if (stream->input_size) {
        for (unsigned step = 0; step < HTTP_RX_STEPS && stream->input_size; ++step) {
            size_t used = read_response(stream, stream->input + stream->input_head,
                                        buffered_input_size(stream));
            if (!used) break;
            consume(stream, used);
            complete_response(stream);
        }
    } else if (stream->eof) {
        trace_stream("LAN TCP EOF\r\n");
        response_eof(stream);
    } else if (stream->connected && !stream->request_sent) {
        send_request(stream);
    }
}

void nx_net_run(void)
{
    if (!net.ethernet.attached) return;
    nx_lwip_run();
    uint32_t now = millis();
    dhcp_run(now);
    fetch_run(now);
    ntp_run(now);
}
