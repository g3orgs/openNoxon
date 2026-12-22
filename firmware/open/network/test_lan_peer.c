#include "test_lan_peer.h"
#include "dhcp.h"
#include "link.h"
#include "tcp/port.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { LAN_SLOTS = 24, CONNECTIONS = 4, FIRST_FRAGMENT = 17 };

struct frame {
    uint8_t bytes[NX_ETH_MAX];
    size_t size;
    int from_radio;
};

struct connection {
    struct tcp_pcb *tcp;
    const uint8_t *head, *body;
    size_t head_size, body_size, written;
    int shutdown;
};

const uint8_t nx_test_lan_mac[6] = {2, 0, 0, 0, 0, 42};
struct nx_test_lan_stats nx_test_lan_stats;

static const uint8_t router_mac[6] = {2, 0, 0, 0, 0, 1};
static const uint8_t router_ip[4] = {192, 0, 2, 1};
static const uint8_t radio_ip[4] = {192, 0, 2, 42};
static const uint8_t redirect[] =
    "HTTP/1.0 302 Found\r\nLocation: /radio.mp3\r\nContent-Length: 0\r\n\r\n";
static const char get_mp3[] = "GET /radio.mp3 HTTP/1.0\r\n";

static struct nx_lwip_ethernet router;
static struct udp_pcb *dns;
static struct tcp_pcb *listener;
static struct frame wire[LAN_SLOTS];
static struct connection connections[CONNECTIONS];
static unsigned head, queued;
static uint8_t header[112];
static size_t header_size, payload_size;
static const uint8_t *payload;

static int send_frame(int radio, const uint8_t *bytes, size_t size)
{
    if (queued == LAN_SLOTS) return 0;
    assert(size >= NX_ETH_MIN && size <= NX_ETH_MAX);
    struct frame *slot = &wire[(head + queued++) % LAN_SLOTS];
    memcpy(slot->bytes, bytes, size);
    slot->size = size;
    slot->from_radio = radio;
    return 1;
}

int nx_test_lan_transmit(void *unused, const uint8_t *bytes, size_t size)
{
    (void)unused;
    return send_frame(1, bytes, size);
}

static int router_send(void *unused, const uint8_t *bytes, size_t size)
{
    (void)unused;
    return send_frame(0, bytes, size);
}

static int dhcp_serve(const struct frame *incoming)
{
    struct nx_udp_packet request;
    if (!nx_udp_parse(incoming->bytes, incoming->size, &request) ||
        request.source.port != 68 || request.destination.port != 67)
        return 0;
    assert(request.payload_size >= 244 && request.payload[240] == 53);
    unsigned type = request.payload[242];
    assert(type == DHCP_DISCOVER || type == DHCP_REQUEST);
    if (type == DHCP_DISCOVER) {
        if (++nx_test_lan_stats.discoveries == 1) return 1;
    } else {
        ++nx_test_lan_stats.dhcp_requests;
    }

    uint8_t reply[300] = {2, 1, 6};
    memcpy(reply + 4, request.payload + 4, 4);
    memcpy(reply + 16, radio_ip, 4);
    memcpy(reply + 28, nx_test_lan_mac, 6);
    static const uint8_t options[] = {
        99, 130, 83, 99, 53, 1, DHCP_OFFER, 54, 4, 192, 0, 2, 1,
        1, 4, 255, 255, 255, 0, 3, 4, 192, 0, 2, 1, 6, 4, 192, 0, 2, 1,
        51, 4, 0, 0, 0, NX_TEST_LAN_LEASE_SECONDS, 255
    };
    memcpy(reply + 236, options, sizeof options);
    if (type == DHCP_REQUEST) reply[242] = DHCP_ACK;

    struct nx_udp_packet packet = {
        .source.port = 67,
        .destination = {{255, 255, 255, 255, 255, 255}, {255, 255, 255, 255}, 68},
        .ttl = 64,
        .payload = reply, .payload_size = sizeof reply
    };
    memcpy(packet.source.mac, router_mac, 6);
    memcpy(packet.source.ip, router_ip, 4);
    uint8_t encoded[NX_UDP_PAYLOAD_OFFSET + sizeof reply];
    size_t size = nx_udp_build(encoded, sizeof encoded, &packet);
    assert(size && router_send(NULL, encoded, size));
    return 1;
}

int nx_test_lan_receive(uint8_t *bytes, size_t capacity)
{
    for (unsigned passes = 0; queued; ++passes) {
        assert(passes < 200);
        /* Receive may synchronously enqueue replies before returning. */
        struct frame incoming = wire[head];
        head = (head + 1) % LAN_SLOTS;
        --queued;
        if (!incoming.from_radio) {
            assert(incoming.size <= capacity);
            memcpy(bytes, incoming.bytes, incoming.size);
            return (int)incoming.size;
        }
        if (!dhcp_serve(&incoming))
            assert(nx_lwip_receive(&router, incoming.bytes, incoming.size) == ERR_OK);
    }
    return 0;
}

static void dns_serve(void *unused, struct udp_pcb *pcb, struct pbuf *query,
                      const ip_addr_t *client, u16_t port)
{
    (void)unused;
    ++nx_test_lan_stats.dns_requests;
    uint8_t message[96];
    assert(query->tot_len > 16 && query->tot_len + 16u <= sizeof message);
    size_t size = pbuf_copy_partial(query, message, query->tot_len, 0);
    assert(size == query->tot_len);
    pbuf_free(query);
    message[2] = 0x81;
    message[3] = 0x80;
    message[7] = 1;
    const uint8_t answer[] = {
        0xc0, 0x0c, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 192, 0, 2, 1
    };
    memcpy(message + size, answer, sizeof answer);
    size += sizeof answer;
    struct pbuf *result = pbuf_alloc(PBUF_TRANSPORT, (u16_t)size, PBUF_RAM);
    assert(result && pbuf_take(result, message, (u16_t)size) == ERR_OK);
    assert(udp_sendto(pcb, result, client, port) == ERR_OK);
    pbuf_free(result);
}

static void write_response(struct connection *c)
{
    while (c->written < c->head_size + c->body_size) {
        size_t in_header = c->written < c->head_size;
        size_t offset = in_header ? c->written : c->written - c->head_size;
        const uint8_t *bytes = in_header ? c->head : c->body;
        size_t remaining = (in_header ? c->head_size : c->body_size) - offset;
        size_t available = tcp_sndbuf(c->tcp);
        if (remaining > available) remaining = available;
        if (!c->written && remaining > FIRST_FRAGMENT) remaining = FIRST_FRAGMENT;
        if (!remaining) break;
        err_t error = tcp_write(c->tcp, bytes + offset, (u16_t)remaining, TCP_WRITE_FLAG_COPY);
        if (error == ERR_MEM) break;
        assert(error == ERR_OK);
        c->written += remaining;
        if (c->written == FIRST_FRAGMENT) break;
    }
    if (!c->shutdown && c->written == c->head_size + c->body_size) {
        err_t error = tcp_shutdown(c->tcp, 0, 1);
        assert(error == ERR_OK || error == ERR_MEM);
        c->shutdown = error == ERR_OK;
    }
    assert(tcp_output(c->tcp) == ERR_OK);
}

static err_t http_sent(void *context, struct tcp_pcb *tcp, u16_t size)
{
    (void)tcp;
    (void)size;
    write_response(context);
    return ERR_OK;
}

static void http_closed(void *context, err_t state)
{
    (void)state;
    struct connection *c = context;
    c->tcp = NULL;
}

static err_t http_receive(void *context, struct tcp_pcb *tcp, struct pbuf *p, err_t state)
{
    struct connection *c = context;
    assert(state == ERR_OK);
    if (!p) {
        tcp_err(tcp, NULL);
        tcp_sent(tcp, NULL);
        tcp_recv(tcp, NULL);
        c->tcp = NULL;
        if (tcp_close(tcp) != ERR_OK) {
            tcp_abort(tcp);
            return ERR_ABRT;
        }
        return ERR_OK;
    }
    char query[128] = {0};
    assert(p->tot_len < sizeof query);
    assert(pbuf_copy_partial(p, query, p->tot_len, 0) == p->tot_len);
    assert(strstr(query, "\r\nIcy-MetaData: 0\r\n"));
    tcp_recved(tcp, p->tot_len);
    pbuf_free(p);
    if (!nx_test_lan_stats.http_requests++)
        memcpy(nx_test_lan_stats.first_request, query, sizeof query);

    if (strncmp(query, get_mp3, sizeof get_mp3 - 1) == 0) {
        c->head = header;
        c->head_size = header_size;
        c->body = payload;
        c->body_size = payload_size;
    } else {
        c->head = redirect;
        c->head_size = sizeof redirect - 1;
    }
    tcp_sent(tcp, http_sent);
    write_response(c);
    return ERR_OK;
}

static err_t http_accept(void *unused, struct tcp_pcb *tcp, err_t state)
{
    (void)unused;
    assert(state == ERR_OK);
    for (unsigned i = 0; i < CONNECTIONS; ++i) {
        struct connection *c = &connections[i];
        if (c->tcp) continue;
        *c = (struct connection){.tcp = tcp};
        tcp_arg(tcp, c);
        tcp_err(tcp, http_closed);
        tcp_recv(tcp, http_receive);
        return ERR_OK;
    }
    tcp_abort(tcp);
    return ERR_ABRT;
}

void nx_test_lan_start(unsigned port, const uint8_t *body, size_t body_size)
{
    const struct nx_lwip_ipv4 ip = {{192, 0, 2, 1}, {255, 255, 255, 0}, {0}};
    assert(body && port && port <= UINT16_MAX);
    payload = body;
    payload_size = body_size;
    int written = snprintf((char *)header, sizeof header,
                           "HTTP/1.0 200 OK\r\nContent-Type: audio/mpeg\r\nContent-Length: %zu\r\n\r\n",
                           body_size);
    assert(written > 0 && (size_t)written < sizeof header);
    header_size = (size_t)written;

    assert(nx_lwip_attach(&router, router_mac, &ip, router_send, NULL));
    nx_lwip_link(&router, 1);
    /* Prefer the station interface for the test's unbound DNS client. Real
     * firmware has only that interface and needs no route-order override. */
    assert(netif_list == &router.netif && router.netif.next == netif_default);
    netif_list = netif_default;
    netif_default->next = &router.netif;
    router.netif.next = NULL;

    ip_addr_t router_address;
    IP_ADDR4(&router_address, 192, 0, 2, 1);
    dns = udp_new_ip_type(IPADDR_TYPE_V4);
    assert(dns && udp_bind(dns, &router_address, 53) == ERR_OK);
    udp_bind_netif(dns, &router.netif);
    udp_recv(dns, dns_serve, NULL);
    listener = tcp_new_ip_type(IPADDR_TYPE_V4);
    assert(listener && tcp_bind(listener, &router_address, (u16_t)port) == ERR_OK);
    tcp_bind_netif(listener, &router.netif);
    listener = tcp_listen(listener);
    assert(listener);
    tcp_accept(listener, http_accept);
}

void nx_test_lan_close(void)
{
    for (unsigned i = 0; i < CONNECTIONS; ++i) {
        struct tcp_pcb *tcp = connections[i].tcp;
        if (tcp) tcp_abort(tcp);
    }
    assert(tcp_close(listener) == ERR_OK);
    udp_remove(dns);
}
