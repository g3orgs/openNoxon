#include "standalone_net.h"
#include "test_lan_peer.h"
#include "link.h"
#include "../ui/noxon_ui.h"
#include "lwip/priv/tcp_priv.h"
#include "lwip/stats.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum {
    MP3_SIZE = 40 * 1024, TICK_MS = 10, SINK_BYTES_PER_TICK = 160,
    UPGRADE_PORT = 8081, PLAYLIST_PORT = 8082, SECURE_PORT = 8443,
    WINDOW_OUTAGE_MS = 4100
};

static uint32_t clock_ms;
static uint32_t rng = 0x37591a78;
static unsigned net_up, net_request, player_request, ended, error;
static unsigned body_request, largest_burst, dropped;
static uint32_t resume_at;
static int lose_packet, sink_started;
static int unicast_dhcp;
enum window_ack_case { WINDOW_ACK_NORMAL, WINDOW_ACK_BACKPRESSURE, WINDOW_ACK_LOSS,
                       WINDOW_ACK_OUTAGE };
static enum window_ack_case window_ack_case;
static int saw_window, forced_ack_timer;
static unsigned window_ack_failures;
static uint32_t window_ack_edge, window_ack_started, window_ack_delivered;
static uint32_t window_resends_before_delivery;
static size_t bytes_received, sink_credit;
static uint8_t received[MP3_SIZE], response[MP3_SIZE];
static unsigned ntp_requests;
static int ntp_during_mp3;
static uint8_t ntp_message[48];
static struct nx_udp_packet ntp_reply;
static unsigned upgrades, secure_payloads;
static unsigned playlist_gets, playlist_loops, playlist_stream_gets[2];
static const uint8_t playlist_mp3[2][8] = {
    {0xff, 0xfb, 0x90, 0x64, 0x11, 0x22, 0x33, 0x44},
    {0xff, 0xfb, 0x90, 0x64, 0x55, 0x66, 0x77, 0x88}
};
static unsigned aac_stream_gets;
static int expected_aac;
static unsigned opus_redirects, opus_stream_gets;
static int expected_opus;
#define AAC_INPUT_PATH "/live/aac-64/&utm_source=radio.menu/play.m3u"
#define PLAYLIST_HOST "http://example.test:8082"
#define OPUS_INPUT_PATH "/dlf/01/high/opus/stream.opus?aggregator=web"
#define OPUS_CDN_HOST "cdn.test:8082"
#define OPUS_CDN_PATH "/ard/dlf/01/opus/64/stream.opus?aggregator=web&sid=fixture"
static const char aac_url[] = PLAYLIST_HOST "/cdn/live.aac?token="
    "b79c72cd5b7448daa46bb2b287065e52bab216d7f47d491abb44c3c28bc7c30a"
    "81f887508a2a4c939b59b27485b2aacbd7102afed572441aaf5bea6a1a81883d"
    "16271265a64842ddb75eea3d8d73790ca6eef258ecf042898facb66eb5fb1234"
    "&codec=AAC&source=synthetic%2Fplaylist&bitrate=64";
static const uint8_t playlist_aac[] = {0xff, 0xf1, 0x50, 0x80, 0x01, 0x1f, 0xfc, 0x42};
/* Test transport of raw Ogg bytes; decoding is covered by the codec tests. */
static const char opus_body[] = "OggS\0\x02" "OpusHead";
#ifdef NX_BOARD_TLS
static unsigned seed_requests;
static int seed_result;

static int test_tls_seed(void *unused, uint8_t seed[32])
{
    (void)unused;
    ++seed_requests;
    if (seed_result > 0) memset(seed, 0xa5, 32);
    return seed_result;
}
#endif

static void ntp_time(uint32_t utc)
{
    uint32_t seconds = utc + UINT32_C(2208988800);
    for (unsigned i = 0; i < 4; ++i) ntp_message[40 + i] = (uint8_t)(seconds >> (24 - 8 * i));
}

static void deliver_time(void)
{
    uint8_t frame[NX_ETH_MAX];
    size_t size = nx_udp_build(frame, sizeof frame, &ntp_reply);
    assert(size);
    nx_net_receive(frame, size);
}

static uint32_t time_now(void *unused)
{
    (void)unused;
    return clock_ms;
}

static uint32_t random_value(void *unused)
{
    (void)unused;
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static void network_status(void *unused, unsigned request, int state, const char *address)
{
    (void)unused;
    assert(request == net_request);
    if (state == NX_NET_UP) {
        assert(strcmp(address, "192.0.2.42") == 0);
        ++net_up;
    } else {
        assert(state == NX_NET_DOWN || state == NX_NET_CONNECTING);
        assert(!*address);
    }
}

static size_t mp3_bytes(void *unused, unsigned request, const uint8_t *data, size_t size)
{
    (void)unused;
    assert(request == player_request);
    assert(nx_net_stream_is_aac(request) == expected_aac);
    assert(!nx_net_stream_is_aac(request + 1));
    assert(nx_net_stream_is_opus(request) == expected_opus);
    assert(!nx_net_stream_is_opus(request + 1));
    if (!sink_started) {
        resume_at = clock_ms + 120;
        sink_started = 1;
    }
    if (clock_ms < resume_at) return 0;
    /* No further window credit can hide the lost reopening ACK. */
    if ((window_ack_case == WINDOW_ACK_LOSS || window_ack_case == WINDOW_ACK_OUTAGE) &&
        window_ack_failures && !window_ack_delivered) return 0;
    if (size > sink_credit) size = sink_credit;
    assert(size <= sizeof received - bytes_received);
    memcpy(received + bytes_received, data, size);
    bytes_received += size;
    sink_credit -= size;
    return size;
}

static void stream_done(void *unused, unsigned request, int failed)
{
    (void)unused;
    assert(request == player_request);
    ++ended;
    error = failed;
}

static int has_tcp_payload(const uint8_t *frame, size_t size)
{
    if (size < 54 || frame[12] != 8 || frame[13] != 0 || frame[23] != 6)
        return 0;
    unsigned ip_header = (frame[14] & 15u) * 4;
    unsigned ip_size = ((unsigned)frame[16] << 8) | frame[17];
    if (ip_header + 34 > size || 14 + ip_size > size) return 0;
    unsigned tcp_header = (frame[14 + ip_header + 12] >> 4) * 4;
    return ip_size > ip_header + tcp_header;
}

static int forward_window_ack(const uint8_t *tcp)
{
    unsigned window = (unsigned)tcp[14] << 8 | tcp[15];
    uint32_t ack = (uint32_t)tcp[8] << 24 | (uint32_t)tcp[9] << 16 |
                   (uint32_t)tcp[10] << 8 | tcp[11];
    uint32_t edge = ack + window;
    uint32_t advance = edge - window_ack_edge;
    int reopens = saw_window && advance >= TCP_WND_UPDATE_THRESHOLD &&
                  advance < UINT32_C(0x80000000);
    if (window_ack_case == WINDOW_ACK_LOSS || window_ack_case == WINDOW_ACK_OUTAGE) {
        if (!window_ack_failures && window <= TCP_MSS) saw_window = 1;
        if (!window_ack_failures && window >= TCP_WND_UPDATE_THRESHOLD && reopens) {
            window_ack_edge = edge;
            window_ack_started = clock_ms;
            ++window_ack_failures;
            return 1; /* Accepted by linkoutput, but lost before reaching the peer. */
        }
        if (window_ack_failures && !window_ack_delivered &&
            window >= TCP_WND_UPDATE_THRESHOLD && edge == window_ack_edge) {
            if (window_ack_case == WINDOW_ACK_OUTAGE &&
                clock_ms - window_ack_started < WINDOW_OUTAGE_MS) {
                ++window_ack_failures;
                return 1;
            }
            window_ack_delivered = clock_ms;
            window_resends_before_delivery = nx_net_stream_stats().window_resends;
        }
        if (!window_ack_failures) window_ack_edge = edge;
    } else {
        /* Target explicit updates from tcp_recved. A delayed ACK
         * can already advertise a smaller increase in the window. */
        if (reopens && window_ack_failures < 2) {
            if (!window_ack_failures) window_ack_started = clock_ms;
            ++window_ack_failures;
            return 0;
        }
        if (reopens && !window_ack_delivered) window_ack_delivered = clock_ms;
        saw_window = 1;
        window_ack_edge = edge;
    }
    return -1;
}

static int transmit(void *context, const uint8_t *frame, size_t size)
{
    if (has_tcp_payload(frame, size)) {
        const uint8_t *tcp = frame + 14 + (frame[14] & 15u) * 4;
        if (((unsigned)tcp[2] << 8 | tcp[3]) == SECURE_PORT) ++secure_payloads;
    }
    struct nx_udp_packet packet;
    int udp = nx_udp_parse(frame, size, &packet);
    if (udp && packet.destination.port == 123) {
        assert(packet.source.port >= 49152 && packet.checksummed);
        assert(packet.payload_size == 48 && packet.payload[0] == 0x23);
        assert(memcmp(packet.payload + 40, (uint8_t[8]){0}, 8));
        assert(!memcmp(packet.destination.ip, (uint8_t[]){192, 0, 2, 1}, 4));
        ++ntp_requests;
        memset(ntp_message, 0, sizeof ntp_message);
        ntp_message[0] = 0x24;
        ntp_message[1] = 2;
        memcpy(ntp_message + 24, packet.payload + 40, 8);
        ntp_time(1780000000u);
        ntp_reply = (struct nx_udp_packet){
            .source = packet.destination, .destination = packet.source, .ttl = 64,
            .payload = ntp_message, .payload_size = sizeof ntp_message
        };
        return 1; /* deliver_time() runs outside the transmit callback. */
    }
    if (udp && packet.source.port == 68 && packet.destination.port == 67) {
        static const uint8_t broadcast[] = {255, 255, 255, 255, 255, 255};
        assert(packet.checksummed && packet.payload_size >= 12);
        assert(!memcmp(packet.destination.mac, broadcast, sizeof packet.destination.mac) &&
               !memcmp(packet.destination.ip, broadcast, sizeof packet.destination.ip));
        assert(packet.payload[10] == (unicast_dhcp ? 0 : 0x80) && packet.payload[11] == 0);
    }

    if (window_ack_case != WINDOW_ACK_NORMAL && nx_test_lan_stats.http_requests == body_request &&
        size >= 54 && frame[12] == 8 && frame[13] == 0 && frame[23] == 6) {
        unsigned ip_header = (frame[14] & 15u) * 4;
        if (ip_header + 34 <= size) {
            const uint8_t *tcp = frame + 14 + ip_header;
            if (tcp[13] == TCP_ACK && !has_tcp_payload(frame, size)) {
                int result = forward_window_ack(tcp);
                if (result >= 0) return result;
            }
        }
    }
    return nx_test_lan_transmit(context, frame, size);
}

static size_t unicast_reply(uint8_t *frame, size_t size)
{
    struct nx_udp_packet packet;
    if (!nx_udp_parse(frame, size, &packet) || packet.source.port != 67 || packet.destination.port != 68)
        return size;
    assert(packet.payload_size >= 20);
    memcpy(packet.destination.mac, nx_test_lan_mac, sizeof packet.destination.mac);
    memcpy(packet.destination.ip, packet.payload + 16, sizeof packet.destination.ip); /* yiaddr */
    size = nx_udp_build(frame, NX_ETH_MAX, &packet);
    assert(size);
    return size;
}

static void tick(void)
{
    uint8_t frame[NX_ETH_MAX];
    unsigned burst = 0;
    int bytes;
    sink_credit = SINK_BYTES_PER_TICK;
    while ((bytes = nx_test_lan_receive(frame, sizeof frame)) > 0) {
        if (body_request && nx_test_lan_stats.http_requests == body_request &&
            has_tcp_payload(frame, (size_t)bytes)) {
            ++burst;
            /* In the outage case even peer window probes were lost.
             * Only a later locally generated window report can resume. */
            if (window_ack_case == WINDOW_ACK_OUTAGE && window_ack_failures &&
                !window_ack_delivered) continue;
            if (lose_packet && !dropped && bytes_received >= 4096) {
                ++dropped;
                continue;
            }
        }
        size_t size = (size_t)bytes;
        if (unicast_dhcp) size = unicast_reply(frame, size);
        nx_net_receive(frame, size);
    }
    if (burst > largest_burst) largest_burst = burst;
    nx_net_run();
    if (ntp_during_mp3 && ntp_requests && bytes_received && bytes_received < MP3_SIZE) {
        ntp_during_mp3 = 0;
        deliver_time();
    }
    if (window_ack_case == WINDOW_ACK_BACKPRESSURE && window_ack_failures == 1) {
        /* Drive the fast timer before the standalone retry is due. Its
         * failed output clears the flags that tcp_recved had set. */
        forced_ack_timer = 1;
        tcp_fasttmr();
        assert(window_ack_failures == 2);
    }
    if (window_ack_delivered == clock_ms) {
        if (window_ack_case == WINDOW_ACK_LOSS)
            assert(nx_net_stream_stats().window_resends == 1);
        else if (window_ack_case == WINDOW_ACK_OUTAGE)
            assert(nx_net_stream_stats().window_resends == window_resends_before_delivery + 1);
    }
    clock_ms += TICK_MS;
}

static void play_body(int with_loss, enum window_ack_case ack_case)
{
    ++player_request;
    unsigned expected_end = ended + 1;
    body_request = nx_test_lan_stats.http_requests + 2;
    unsigned initial_drops = lwip_stats.tcp.drop;
    uint32_t deadline = clock_ms + (ack_case == WINDOW_ACK_OUTAGE ? 10000 : 7500);
    bytes_received = 0;
    dropped = largest_burst = 0;
    lose_packet = with_loss;
    window_ack_case = ack_case;
    saw_window = forced_ack_timer = 0;
    window_ack_edge = window_ack_started = window_ack_delivered = window_ack_failures = 0;
    window_resends_before_delivery = 0;
    sink_started = 0;
    nx_net_play(player_request, with_loss ? "HtTp://example.test:8080/start" :
                                          "http://example.test:8080/start");
    assert(nx_net_stream_transport(player_request) == NX_NET_STREAM_HTTP);
    assert(nx_net_stream_transport(player_request + 1) == NX_NET_STREAM_NONE);
    while (ended < expected_end && clock_ms < deadline) tick();
    assert(ended == expected_end && !error && nx_test_lan_stats.http_requests == body_request);
    assert(nx_net_stream_transport(player_request) == NX_NET_STREAM_NONE);
    assert(bytes_received == MP3_SIZE && memcmp(received, response, MP3_SIZE) == 0);
    assert(largest_burst >= 3 && dropped == (unsigned)with_loss);
    if (!with_loss) assert(lwip_stats.tcp.drop == initial_drops);
    if (ack_case == WINDOW_ACK_BACKPRESSURE) {
        assert(forced_ack_timer && window_ack_failures == 2 && window_ack_delivered);
        assert(window_ack_delivered - window_ack_started <= 2 * TICK_MS);
    } else if (ack_case == WINDOW_ACK_LOSS) {
        assert(window_ack_failures == 1 && window_ack_delivered);
        assert(window_ack_delivered - window_ack_started <= 30 * TICK_MS);
        assert(nx_net_stream_stats().window_resends > 0);
        printf("TCP window refresh: reopening ACK recovered after %u ms\n",
               (unsigned)(window_ack_delivered - window_ack_started));
    } else if (ack_case == WINDOW_ACK_OUTAGE) {
        assert(window_ack_failures >= 5 && window_ack_delivered);
        assert(window_ack_delivered - window_ack_started >= WINDOW_OUTAGE_MS);
        assert(window_ack_delivered - window_ack_started <= WINDOW_OUTAGE_MS + 2000);
        printf("TCP window refresh: recovered after losing %u ACKs across a %u ms outage\n",
               window_ack_failures, WINDOW_OUTAGE_MS);
    }
    body_request = 0;
}

static void wait_ntp(unsigned expected)
{
    for (int i = 0; i < 30 && ntp_requests < expected; ++i) tick();
    assert(ntp_requests == expected);
}

static void test_ntp(void)
{
    uint32_t utc = 0;
    unsigned udp_before = MEMP_STATS_GET(used, MEMP_UDP_PCB);
    assert(!ntp_requests && !nx_net_ntp_take(&utc));
    assert(!nx_net_ntp_set_server(NULL) && !nx_net_ntp_set_server("http://clock.test"));
    assert(!nx_net_ntp_set_server("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
    assert(nx_net_ntp_set_server("clock.test"));
    unsigned dns = nx_test_lan_stats.dns_requests;
    ntp_during_mp3 = 1;
    play_body(0, WINDOW_ACK_NORMAL);
    assert(!ntp_during_mp3 && ntp_requests == 1 && nx_test_lan_stats.dns_requests == dns + 1);
    assert(nx_net_ntp_take(&utc) && utc == 1780000000u && !nx_net_ntp_take(&utc));
    assert(nx_net_ntp_set_server("clock.test"));
    for (int i = 0; i < 10; ++i) tick();
    assert(ntp_requests == 1);

    /* A DNS completion for a disabled source must not trigger a UDP request. */
    assert(nx_net_ntp_set_server("later.test"));
    nx_net_run();
    assert(nx_net_ntp_set_server(""));
    for (int i = 0; i < 10; ++i) tick();
    assert(ntp_requests == 1 && nx_test_lan_stats.dns_requests == dns + 2);

    /* Switch layer-two identity in exactly the way a WLAN handover does.
     * The synthetic wire exercises the shared stack, not a radio driver. */
    nx_net_link(0);
    const uint8_t second_mac[] = {2, 0, 0, 0, 0, 43};
    assert(nx_net_use_mac(second_mac));
    const struct nx_net_ipv4 manual = {{192, 0, 2, 42}, {255, 255, 255, 0}, {192, 0, 2, 1}, {0}};
    nx_net_configure(++net_request, 0, &manual);
    assert(nx_net_ntp_set_server("192.0.2.1"));
    tick();
    tick();
    assert(ntp_requests == 1);
    nx_net_link(1);
    wait_ntp(2);
    assert(!memcmp(ntp_reply.destination.mac, second_mac, 6));
    ntp_reply.payload_size = 47;
    deliver_time();
    ntp_reply.payload_size = 48;
    ntp_reply.source.port = 124;
    deliver_time();
    ntp_reply.source.port = 123;
    ntp_reply.source.ip[3] = 2;
    deliver_time();
    ntp_reply.source.ip[3] = 1;
    ntp_message[24] ^= 1;
    deliver_time(); /* wrong origin */
    ntp_message[24] ^= 1;
    ntp_message[1] = 16;
    deliver_time();
    ntp_message[1] = 1;
    ntp_message[0] = 0xe4;
    deliver_time(); /* unsynchronised */
    ntp_message[0] = 0x23;
    deliver_time(); /* client mode */
    ntp_message[0] = 0x1c;
    memset(ntp_message + 40, 0, 8);
    deliver_time();
    assert(!nx_net_ntp_take(&utc));
    ntp_time(2200000000u); /* NTP era 1, beyond the 2036 wrap */
    deliver_time();
    assert(nx_net_ntp_take(&utc) && utc == 2200000000u);

    clock_ms += 3600000;
    wait_ntp(3);
    clock_ms += 3001;
    deliver_time(); /* too late, even before the next timer poll */
    assert(!nx_net_ntp_take(&utc));
    tick();
    clock_ms += 60000;
    tick();
    assert(ntp_requests == 3);
    clock_ms += 4000;
    wait_ntp(4);
    ntp_message[1] = 0;
    memcpy(ntp_message + 12, "RATE", 4);
    deliver_time();
    clock_ms += 3600000;
    tick();
    tick();
    assert(ntp_requests == 4 && !nx_net_ntp_take(&utc));
    clock_ms += 3600000;
    wait_ntp(5);
    nx_net_link(0);
    assert(nx_net_use_mac(nx_test_lan_mac));
    nx_net_link(1);
    deliver_time();
    assert(!nx_net_ntp_take(&utc));
    wait_ntp(6);
    assert(!memcmp(ntp_reply.destination.mac, nx_test_lan_mac, 6));
    deliver_time();
    assert(nx_net_ntp_take(&utc) && utc == 1780000000u);
    assert(nx_net_ntp_set_server(""));
    assert(MEMP_STATS_GET(used, MEMP_UDP_PCB) == udp_before);
    puts("SNTP: DNS during MP3, Ethernet link, IPv4, invalid replies, 2036, timeout and backoff OK");
}

static err_t close_fixture_connection(struct tcp_pcb *tcp)
{
    tcp_recv(tcp, NULL);
    if (tcp_close(tcp) == ERR_OK) return ERR_OK;
    tcp_abort(tcp);
    return ERR_ABRT;
}

static struct tcp_pcb *listen_fixture(unsigned port, tcp_accept_fn accept)
{
    ip_addr_t address;
    IP_ADDR4(&address, 192, 0, 2, 1);
    struct tcp_pcb *listener = tcp_new_ip_type(IPADDR_TYPE_V4);
    assert(listener && tcp_bind(listener, &address, (u16_t)port) == ERR_OK);
    tcp_bind_netif(listener, netif_default->next);
    listener = tcp_listen(listener);
    assert(listener);
    tcp_accept(listener, accept);
    return listener;
}

static struct tcp_pcb *paused_peer;
static const char paused_body[] = "mp3 test";

static err_t serve_partial_audio(void *unused, struct tcp_pcb *tcp, struct pbuf *p, err_t state)
{
    (void)unused;
    assert(state == ERR_OK);
    if (!p) {
        paused_peer = NULL;
        return close_fixture_connection(tcp);
    }
    assert(!paused_peer);
    tcp_recved(tcp, p->tot_len);
    pbuf_free(p);
    paused_peer = tcp;
    static const char header[] =
        "HTTP/1.0 200 OK\r\nContent-Type: audio/mpeg\r\nContent-Length: 8\r\n\r\n";
    assert(tcp_write(tcp, header, sizeof header - 1, TCP_WRITE_FLAG_COPY) == ERR_OK);
    assert(tcp_write(tcp, paused_body, 4, TCP_WRITE_FLAG_COPY) == ERR_OK);
    assert(tcp_output(tcp) == ERR_OK);
    return ERR_OK;
}

static err_t accept_partial_audio(void *unused, struct tcp_pcb *tcp, err_t state)
{
    (void)unused;
    assert(state == ERR_OK);
    tcp_recv(tcp, serve_partial_audio);
    return ERR_OK;
}

static void test_idle_window_refresh(void)
{
    struct tcp_pcb *listener = listen_fixture(8083, accept_partial_audio);
    const unsigned previous = ended;
    const uint32_t started = clock_ms;
    bytes_received = 0;
    sink_started = 0;
    nx_net_play(++player_request, "http://192.0.2.1:8083/partial");
    /* A short burst never closes the receive window. The peer sends more
     * only after the client has advertised its open receive window again. */
    while (!nx_net_stream_stats().window_resends && clock_ms - started < 3500) tick();
    assert(paused_peer && ended == previous && bytes_received == 4);
    assert(nx_net_stream_stats().window_resends == 1 && clock_ms - started >= 2500);
    assert(tcp_write(paused_peer, paused_body + 4, 4, TCP_WRITE_FLAG_COPY) == ERR_OK);
    assert(tcp_output(paused_peer) == ERR_OK);
    while (ended == previous && clock_ms - started < 4000) tick();
    assert(ended == previous + 1 && !error && bytes_received == sizeof paused_body - 1);
    assert(!memcmp(received, paused_body, bytes_received));
    while (paused_peer && clock_ms - started < 4500) tick();
    assert(!paused_peer && tcp_close(listener) == ERR_OK);
}

static err_t serve_upgrade(void *unused, struct tcp_pcb *tcp, struct pbuf *p, err_t state)
{
    (void)unused;
    assert(state == ERR_OK);
    if (!p) return close_fixture_connection(tcp);

    static const char request[] = "GET /secure HTTP/1.0\r\n";
    char first[sizeof request - 1];
    assert(pbuf_copy_partial(p, first, sizeof first, 0) == sizeof first);
    assert(!memcmp(first, request, sizeof first));
    tcp_recved(tcp, p->tot_len);
    pbuf_free(p);
    ++upgrades;

    static const char redirect[] =
        "HTTP/1.0 302 Found\r\nLocation: HtTpS://secure.test:8443/audio\r\nContent-Length: 0\r\n\r\n";
    assert(tcp_write(tcp, redirect, sizeof redirect - 1, TCP_WRITE_FLAG_COPY) == ERR_OK);
    assert(tcp_output(tcp) == ERR_OK);
    return ERR_OK;
}

static err_t accept_upgrade(void *unused, struct tcp_pcb *tcp, err_t state)
{
    (void)unused;
    assert(state == ERR_OK);
    tcp_recv(tcp, serve_upgrade);
    return ERR_OK;
}

static void wait_secure_failure(unsigned previous, size_t body_before)
{
    uint32_t deadline = clock_ms + 1000;
    while (ended == previous && clock_ms < deadline) tick();
    assert(ended == previous + 1 && error);
    assert(bytes_received == body_before && secure_payloads == 0);
}

static void test_https_prerequisites(void)
{
    unsigned previous = ended;
    size_t body_before = bytes_received;
    nx_net_play(++player_request, "hTtPs://secure.test:8443/audio");
#ifdef NX_BOARD_TLS
    assert(nx_net_stream_transport(player_request) == NX_NET_STREAM_HTTPS);
    for (unsigned i = 0; i < 10; ++i) tick();
    assert(seed_requests && ended == previous && !secure_payloads);
    seed_result = -1;
#endif
    wait_secure_failure(previous, body_before);

    struct tcp_pcb *listener = listen_fixture(UPGRADE_PORT, accept_upgrade);

    previous = ended;
#ifdef NX_BOARD_TLS
    unsigned seeds_before = seed_requests;
#endif
    nx_net_play(++player_request, "http://example.test:8081/secure");
    wait_secure_failure(previous, body_before);
    assert(upgrades == 1 && tcp_close(listener) == ERR_OK);
#ifdef NX_BOARD_TLS
    assert(seed_requests == seeds_before + 1);

    /* A user-set display time has no date for certificate validation. */
    nx_init();
    const struct nx_clock_config manual = {.server = "clock.test"};
    assert(nx_clock_configure(&manual, "12:00"));
    previous = ended;
    seeds_before = seed_requests;
    seed_result = 1;
    nx_net_play(++player_request, "https://secure.test:8443/audio");
    for (unsigned i = 0; i < 10; ++i) tick();
    assert(seed_requests == seeds_before + 1 && ended == previous && !secure_payloads);
    nx_net_stop(player_request);
    tick();
    assert(ended == previous);
#endif
    puts("HTTPS: mixed-case URLs, HTTP redirect and no plaintext without TLS prerequisites OK");
}

static err_t serve_playlist(void *unused, struct tcp_pcb *tcp, struct pbuf *p, err_t state)
{
    (void)unused;
    assert(state == ERR_OK);
    if (!p) return close_fixture_connection(tcp);

    char request[512] = {0};
    assert(p->tot_len < sizeof request);
    assert(pbuf_copy_partial(p, request, p->tot_len, 0) == p->tot_len);
    tcp_recved(tcp, p->tot_len);
    pbuf_free(p);
    assert(!strncmp(request, "GET ", 4));
    char *path = request + 4;
    char *end = strchr(path, ' ');
    assert(end);
    *end = '\0';

    if (!strcmp(path, OPUS_INPUT_PATH)) {
        static const char redirect[] = "HTTP/1.0 302 Found\r\n"
            "Location: http://" OPUS_CDN_HOST OPUS_CDN_PATH "\r\nContent-Length: 0\r\n\r\n";
        ++opus_redirects;
        assert(tcp_write(tcp, redirect, sizeof redirect - 1, TCP_WRITE_FLAG_COPY) == ERR_OK);
        assert(tcp_output(tcp) == ERR_OK);
        return ERR_OK;
    }

    const void *body;
    size_t body_size;
    const char *type;
    int close_delimited = 0;
    if (!strcmp(path, "/station/pick.m3u?list=1")) {
        static const char first[] = "#EXTM3U\r\n" OPUS_INPUT_PATH "\r\n"
            "/alternative/aacp\r\n../audio/one.mp3\r\n";
        static const char second[] = "#EXTM3U\nsecond.mp3?keep=yes\n";
        close_delimited = ++playlist_gets == 2;
        type = close_delimited ? "audio/x-mpegurl" : "text/plain";
        body = close_delimited ? second : first;
        body_size = close_delimited ? sizeof second - 1 : sizeof first - 1;
    } else if (!strcmp(path, "/station/loop.m3u")) {
        static const char loop[] = "#EXTM3U\nloop.m3u\n";
        ++playlist_loops;
        type = "audio/x-mpegurl";
        body = loop;
        body_size = sizeof loop - 1;
    } else if (!strcmp(path, AAC_INPUT_PATH)) {
        /* A plain M3U with one long URL and no final newline. */
        type = "text/plain";
        body = aac_url;
        body_size = sizeof aac_url - 1;
    } else if (!strcmp(path, aac_url + sizeof PLAYLIST_HOST - 1)) {
        ++aac_stream_gets;
        type = "audio/aac";
        body = playlist_aac;
        body_size = sizeof playlist_aac;
    } else if (!strcmp(path, "/station/opus.m3u")) {
        static const char opus_playlist[] = "#EXTM3U\n.." OPUS_INPUT_PATH "\n";
        type = "text/plain";
        body = opus_playlist;
        body_size = sizeof opus_playlist - 1;
    } else if (!strcmp(path, OPUS_CDN_PATH)) {
        assert(strstr(end + 1, "\r\nHost: " OPUS_CDN_HOST "\r\n"));
        ++opus_stream_gets;
        close_delimited = 1;
        type = "application/ogg";
        body = opus_body;
        body_size = sizeof opus_body - 1;
    } else {
        unsigned index = strcmp(path, "/audio/one.mp3") != 0;
        assert(!index || !strcmp(path, "/station/second.mp3?keep=yes"));
        ++playlist_stream_gets[index];
        type = "audio/mpeg";
        body = playlist_mp3[index];
        body_size = sizeof playlist_mp3[index];
    }

    char header[128];
    int size;
    if (close_delimited)
        size = snprintf(header, sizeof header, "HTTP/1.0 200 OK\r\nContent-Type: %s\r\n\r\n", type);
    else
        size = snprintf(header, sizeof header, "HTTP/1.0 200 OK\r\nContent-Type: %s\r\n"
                        "Content-Length: %zu\r\n\r\n", type, body_size);
    assert(size > 0 && (size_t)size < sizeof header);
    assert(tcp_write(tcp, header, (u16_t)size, TCP_WRITE_FLAG_COPY) == ERR_OK);
    assert(tcp_write(tcp, body, (u16_t)body_size, TCP_WRITE_FLAG_COPY) == ERR_OK);
    /* A finite response must be acted on even when the peer leaves TCP open. */
    if (close_delimited) assert(tcp_shutdown(tcp, 0, 1) == ERR_OK);
    assert(tcp_output(tcp) == ERR_OK);
    return ERR_OK;
}

static err_t accept_playlist(void *unused, struct tcp_pcb *tcp, err_t state)
{
    (void)unused;
    assert(state == ERR_OK);
    tcp_recv(tcp, serve_playlist);
    return ERR_OK;
}

static void test_opus_fetch(void)
{
    static const char *const urls[] = {
        PLAYLIST_HOST OPUS_INPUT_PATH, PLAYLIST_HOST "/station/opus.m3u"
    };
#ifdef NOXON_OPUS
    expected_opus = 1;
#endif
    assert(!opus_redirects && !opus_stream_gets);
    for (unsigned attempt = 0; attempt < sizeof urls / sizeof urls[0]; ++attempt) {
        unsigned previous = ended;
        uint32_t deadline = clock_ms + 1000;
        bytes_received = 0;
        sink_started = 0;
        nx_net_play(++player_request, urls[attempt]);
        while (ended == previous && clock_ms < deadline) tick();
        assert(ended == previous + 1 && !nx_net_stream_is_opus(player_request));
#ifdef NOXON_OPUS
        assert(opus_redirects == attempt + 1 && opus_stream_gets == attempt + 1);
        assert(!error && bytes_received == sizeof opus_body - 1 &&
               !memcmp(received, opus_body, bytes_received));
#else
        assert(opus_redirects == 1 && opus_stream_gets == 1 && error && !bytes_received);
#endif
    }
    expected_opus = 0;
    puts("Ogg Opus: redirect, MIME, playlist resolution and compile-time selection OK");
}

static void test_playlists(void)
{
    struct tcp_pcb *listener = listen_fixture(PLAYLIST_PORT, accept_playlist);
    window_ack_case = WINDOW_ACK_NORMAL;
    for (unsigned attempt = 0; attempt < 2; ++attempt) {
        unsigned previous = ended;
        uint32_t deadline = clock_ms + 1000;
        bytes_received = 0;
        sink_started = 0;
        nx_net_play(++player_request, "http://example.test:8082/station/pick.m3u?list=1");
        while (ended == previous && clock_ms < deadline) tick();
        assert(ended == previous + 1 && !error);
        assert(playlist_gets == attempt + 1 && playlist_stream_gets[attempt] == 1);
        assert(bytes_received == sizeof playlist_mp3[attempt] &&
               !memcmp(received, playlist_mp3[attempt], bytes_received));
    }
    unsigned previous = ended;
    size_t body_before = bytes_received;
    uint32_t deadline = clock_ms + 1000;
    nx_net_play(++player_request, "http://example.test:8082/station/loop.m3u");
    while (ended == previous && clock_ms < deadline) tick();
    assert(ended == previous + 1 && error && bytes_received == body_before);
    assert(playlist_loops > 1 && playlist_loops < 10);

    bytes_received = 0;
    sink_started = 0;
#ifdef NOXON_AAC
    expected_aac = 1;
#endif
    previous = ended;
    deadline = clock_ms + 1000;
    nx_net_play(++player_request, PLAYLIST_HOST AAC_INPUT_PATH);
    while (ended == previous && clock_ms < deadline) tick();
    assert(ended == previous + 1 && !nx_net_stream_is_aac(player_request));
#ifdef NOXON_AAC
    assert(aac_stream_gets == 1 && !error && bytes_received == sizeof playlist_aac);
    assert(!memcmp(received, playlist_aac, bytes_received));
#else
    assert(!aac_stream_gets && error && !bytes_received);
#endif
    expected_aac = 0;

    test_opus_fetch();
    assert(tcp_close(listener) == ERR_OK);
    puts("M3U: relative MP3, optional AAC, finite and close-delimited bodies, refresh and bounded loop OK");
}

int main(void)
{
    const struct nx_net_ops ops = {
        .millis = time_now, .random = random_value, .transmit = transmit,
        .network = network_status, .mp3 = mp3_bytes, .ended = stream_done,
#ifdef NX_BOARD_TLS
        .tls_seed = test_tls_seed,
#endif
    };
    assert(nx_net_init(&ops, nx_test_lan_mac));
    for (size_t i = 0; i < sizeof response; ++i) response[i] = (uint8_t)random_value(NULL);
    nx_test_lan_start(8080, response, sizeof response);

    net_request = 1;
    nx_net_configure(net_request, 1, NULL);
    nx_net_link(1);
    while (!net_up && clock_ms < 3500) tick();
    assert(net_up == 1 && nx_test_lan_stats.discoveries == 2 && nx_test_lan_stats.dhcp_requests == 1);
    uint32_t bound_at = clock_ms;

    player_request = 1;
    play_body(0, WINDOW_ACK_NORMAL);
    play_body(1, WINDOW_ACK_NORMAL);
    play_body(0, WINDOW_ACK_BACKPRESSURE);
    assert(nx_test_lan_stats.dns_requests == 1);

    /* A Stop with DNS in flight cancels the later callback. */
    ++player_request;
    nx_net_play(player_request, "http://other.test:8080/start");
    nx_net_stop(player_request);
    for (unsigned i = 0; i < 50; ++i) tick();
    assert(nx_test_lan_stats.dns_requests == 2 && nx_test_lan_stats.http_requests == 6 && ended == 3);

    while (net_up == 1 && clock_ms - bound_at < (NX_TEST_LAN_LEASE_SECONDS + 4) * 1000u) tick();
    assert(net_up == 2 && nx_test_lan_stats.discoveries == 3 && nx_test_lan_stats.dhcp_requests == 2);

    /* Rebind with unicast OFFER/ACK before the radio has an IP, then restore
     * the default for LAN and verify the broadcast DHCP path on a new lease. */
    for (int unicast = 1; unicast >= 0; --unicast) {
        nx_net_link(0);
        unicast_dhcp = unicast;
        nx_net_dhcp_request_unicast(unicast_dhcp);
        unsigned expected_up = net_up + 1;
        nx_net_configure(++net_request, 1, NULL);
        nx_net_link(1);
        uint32_t deadline = clock_ms + 1000;
        while (net_up < expected_up && clock_ms < deadline) tick();
        assert(net_up == expected_up);
    }
    assert(nx_test_lan_stats.discoveries == 5 && nx_test_lan_stats.dhcp_requests == 4);
    play_body(0, WINDOW_ACK_LOSS);
    test_https_prerequisites();
    test_playlists();
    test_ntp();
    /* These tests introduce several seconds of TCP silence. Keep the
     * fixture's 12 s DHCP lease from interrupting those artificial delays. */
    const struct nx_net_ipv4 fixed = {
        {192, 0, 2, 42}, {255, 255, 255, 0}, {192, 0, 2, 1}, {192, 0, 2, 1}
    };
    nx_net_configure(++net_request, 0, &fixed);
    play_body(0, WINDOW_ACK_OUTAGE);
    test_idle_window_refresh();
    nx_net_link(0);
    nx_test_lan_close();

    puts("openNoxon LAN model: DHCP broadcast/unicast, DNS, HTTP redirect, burst receive, loss and window ACK retry OK");
    return 0;
}
