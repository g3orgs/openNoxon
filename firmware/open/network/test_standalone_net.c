#include "standalone_net.h"
#include "test_lan_peer.h"
#include "link.h"
#include "../ui/noxon_ui.h"
#include "lwip/priv/tcp_priv.h"
#include "lwip/stats.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { MP3_SIZE = 40 * 1024, TICK_MS = 10, SINK_BYTES_PER_TICK = 160 };

static uint32_t clock_ms;
static uint32_t rng = 0x37591a78;
static unsigned net_up, net_request, player_request, ended, error;
static unsigned body_request, largest_burst, dropped;
static uint32_t resume_at;
static int lose_packet, sink_started;
static int unicast_dhcp;
static int fail_window_ack, saw_window, forced_ack_timer;
static unsigned window_ack_failures;
static uint32_t window_ack_edge, window_ack_started, window_ack_delivered;
static size_t bytes_received, sink_credit;
static uint8_t received[MP3_SIZE], response[MP3_SIZE];
static unsigned ntp_requests;
static int ntp_during_mp3;
static uint8_t ntp_message[48];
static struct nx_udp_packet ntp_reply;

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
    if (!sink_started) {
        resume_at = clock_ms + 120;
        sink_started = 1;
    }
    if (clock_ms < resume_at) return 0;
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

static int transmit(void *context, const uint8_t *frame, size_t size)
{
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

    if (fail_window_ack && nx_test_lan_stats.http_requests == body_request &&
        size >= 54 && frame[12] == 8 && frame[13] == 0 && frame[23] == 6) {
        unsigned ip_header = (frame[14] & 15u) * 4;
        if (ip_header + 34 <= size) {
            const uint8_t *tcp = frame + 14 + ip_header;
            if (tcp[13] == TCP_ACK && !has_tcp_payload(frame, size)) {
                uint32_t ack = (uint32_t)tcp[8] << 24 | (uint32_t)tcp[9] << 16 |
                               (uint32_t)tcp[10] << 8 | tcp[11];
                uint32_t edge = ack + ((unsigned)tcp[14] << 8 | tcp[15]);
                uint32_t advance = edge - window_ack_edge;
                /* Target explicit updates from tcp_recved. A delayed ACK
                 * can already advertise a smaller increase in the window. */
                if (saw_window && advance >= TCP_WND_UPDATE_THRESHOLD &&
                    advance < UINT32_C(0x80000000)) {
                    if (window_ack_failures < 2) {
                        if (!window_ack_failures) window_ack_started = clock_ms;
                        ++window_ack_failures;
                        return 0;
                    }
                    if (!window_ack_delivered) window_ack_delivered = clock_ms;
                }
                saw_window = 1;
                window_ack_edge = edge;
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
    if (fail_window_ack && window_ack_failures == 1) {
        /* Drive the fast timer before the standalone retry is due. Its
         * failed output clears the flags that tcp_recved had set. */
        forced_ack_timer = 1;
        tcp_fasttmr();
        assert(window_ack_failures == 2);
    }
    clock_ms += TICK_MS;
}

static void play_body(int with_loss, int with_tx_pressure)
{
    ++player_request;
    unsigned expected_end = ended + 1;
    body_request = nx_test_lan_stats.http_requests + 2;
    unsigned initial_drops = lwip_stats.tcp.drop;
    uint32_t deadline = clock_ms + 7500;
    bytes_received = 0;
    dropped = largest_burst = 0;
    lose_packet = with_loss;
    fail_window_ack = with_tx_pressure;
    saw_window = forced_ack_timer = 0;
    window_ack_edge = window_ack_started = window_ack_delivered = window_ack_failures = 0;
    sink_started = 0;
    nx_net_play(player_request, "http://example.test:8080/start");
    while (ended < expected_end && clock_ms < deadline) tick();
    assert(ended == expected_end && !error && nx_test_lan_stats.http_requests == body_request);
    assert(bytes_received == MP3_SIZE && memcmp(received, response, MP3_SIZE) == 0);
    assert(largest_burst >= 3 && dropped == (unsigned)with_loss);
    if (!with_loss) assert(lwip_stats.tcp.drop == initial_drops);
    if (with_tx_pressure) {
        assert(forced_ack_timer && window_ack_failures == 2 && window_ack_delivered);
        assert(window_ack_delivered - window_ack_started <= 2 * TICK_MS);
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
    play_body(0, 0);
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

int main(void)
{
    const struct nx_net_ops ops = {
        .millis = time_now, .random = random_value, .transmit = transmit,
        .network = network_status, .mp3 = mp3_bytes, .ended = stream_done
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
    play_body(0, 0);
    play_body(1, 0);
    play_body(0, 1);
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
    test_ntp();
    nx_net_link(0);
    nx_test_lan_close();

    puts("openNoxon LAN model: DHCP broadcast/unicast, DNS, HTTP redirect, burst receive, loss and window ACK retry OK");
    return 0;
}
