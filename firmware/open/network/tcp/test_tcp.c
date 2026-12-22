#include "port.h"
#include "radio_http.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { PEERS = 2, CLIENT = 0, SERVER = 1, WIRE_SLOTS = 24, RESPONSE_SIZE = 5773, HTTP_PORT = 8080 };
static const char request[] = "GET /stream HTTP/1.0\r\n\r\n";
static const char response_header[] =
    "HTTP/1.0 200 OK\r\nContent-Type: audio/mpeg\r\nContent-Length: 5773\r\n\r\n";
enum { HEADER_SIZE = sizeof response_header - 1, INITIAL_HTTP_FRAGMENT = 17,
       RECOVERY_SIZE = HEADER_SIZE + RESPONSE_SIZE - INITIAL_HTTP_FRAGMENT };
_Static_assert(HEADER_SIZE + RESPONSE_SIZE == TCP_WND, "The response must fill one TCP receive window");

struct wire_frame {
    size_t size;
    unsigned destination;
    uint8_t data[NX_LWIP_FRAME_MAX];
};
struct demo;
struct peer {
    struct demo *demo;
    unsigned index;
};
struct demo {
    struct nx_lwip_ethernet ethernet[PEERS];
    struct wire_frame wire[WIRE_SLOTS];
    struct peer peers[PEERS];
    uint16_t first, pending, syn, arp_request, arp_reply, tcp_frames;
    uint32_t now, random;
    uint32_t missing_seq;
    unsigned missing_size, out_of_order, retransmits, recovered;
    unsigned connected, remote_closed, server_closed, header_fragments;
    size_t request_size, response_size, response_acked;
    char request_buffer[sizeof request - 1];
    struct radio_http http;
    uint8_t wanted[HEADER_SIZE + RESPONSE_SIZE], received[RESPONSE_SIZE];
};
static struct demo demo;

static uint32_t millis(void *context)
{
    struct demo *d = context;
    return d->now;
}

static uint32_t random_value(void *context)
{
    struct demo *d = context;
    d->random ^= d->random << 13;
    d->random ^= d->random >> 17;
    d->random ^= d->random << 5;
    return d->random;
}

static int lose_first_body_segment(struct demo *d, const uint8_t *frame, unsigned tcp)
{
    unsigned ip_end = 14u + (unsigned)frame[16] * 256u + frame[17];
    unsigned data = tcp + (frame[tcp + 12] >> 4) * 4u;
    if (d->response_acked != INITIAL_HTTP_FRAGMENT || ip_end <= data) return 0;
    uint32_t seq = (uint32_t)frame[tcp + 4] << 24 | (uint32_t)frame[tcp + 5] << 16 |
                   (uint32_t)frame[tcp + 6] << 8 | frame[tcp + 7];
    if (!d->missing_size) {
        d->missing_seq = seq;
        d->missing_size = ip_end - data;
        assert(d->missing_size == TCP_MSS);
        return 1;
    }
    if (seq == d->missing_seq) {
        ++d->retransmits;
    } else if (!d->retransmits) {
        ++d->out_of_order;
        assert(seq - d->missing_seq == d->out_of_order * TCP_MSS);
    }
    return 0;
}

static int send_frame(void *context, const uint8_t *frame, size_t size)
{
    struct peer *p = context;
    struct demo *d = p->demo;
    assert(size >= 60 && size <= NX_LWIP_FRAME_MAX);
    if (frame[12] == 8 && frame[13] == 6) {
        assert(frame[20] == 0);
        if (frame[21] == 1) ++d->arp_request;
        if (frame[21] == 2) ++d->arp_reply;
    }
    if (frame[12] == 8 && frame[13] == 0 && frame[23] == 6) {
        unsigned tcp = 14u + (frame[14] & 15u) * 4u;
        assert(tcp + 13 < size);
        ++d->tcp_frames;
        if (p->index == CLIENT && (frame[tcp + 13] & 0x12u) == 2u) {
            if (++d->syn == 1) return 1; /* Simulate one dropped SYN on the wire. */
        }
        if (p->index == SERVER && lose_first_body_segment(d, frame, tcp)) return 1;
    }
    if (d->pending == WIRE_SLOTS) return 0;
    struct wire_frame *queued = &d->wire[(d->first + d->pending) % WIRE_SLOTS];
    queued->size = size;
    queued->destination = p->index == CLIENT ? SERVER : CLIENT;
    memcpy(queued->data, frame, size);
    ++d->pending;
    return 1;
}

static void pump(struct demo *d)
{
    unsigned frames = 0;
    while (d->pending) {
        assert(++frames < 200);
        struct wire_frame *queued = &d->wire[d->first];
        d->first = (uint16_t)((d->first + 1) % WIRE_SLOTS);
        --d->pending;
        err_t error = nx_lwip_receive(&d->ethernet[queued->destination],
                                      queued->data, queued->size);
        assert(error == ERR_OK);
    }
}

static void client_error(void *context, err_t error)
{
    (void)context;
    (void)error;
    assert(!"TCP connection failed");
}

static err_t client_connected(void *context, struct tcp_pcb *pcb, err_t error)
{
    struct demo *d = context;
    assert(error == ERR_OK);
    ++d->connected;
    assert(tcp_write(pcb, request, sizeof request - 1, TCP_WRITE_FLAG_COPY) == ERR_OK);
    assert(tcp_output(pcb) == ERR_OK);
    return ERR_OK;
}

static err_t client_receive(void *context, struct tcp_pcb *pcb, struct pbuf *p, err_t error)
{
    struct demo *d = context;
    assert(error == ERR_OK);
    if (!p) {
        ++d->remote_closed;
        assert(radio_http_eof(&d->http) == RADIO_HTTP_AUDIO);
        assert(tcp_close(pcb) == ERR_OK);
        return ERR_OK;
    }
    if (d->missing_size && !d->recovered) {
        /* One retransmit must release all four segments, in order, within
         * the same receive callback. The first three arrived behind the gap. */
        assert(d->retransmits == 1 && d->out_of_order == 3);
        assert(p->tot_len == RECOVERY_SIZE && pbuf_clen(p) == 4);
        d->recovered = p->tot_len;
    }
    for (struct pbuf *fragment = p; fragment; fragment = fragment->next) {
        size_t used;
        if (d->http.result == RADIO_HTTP_MORE) ++d->header_fragments;
        enum radio_http_result result =
            radio_http_feed(&d->http, fragment->payload, fragment->len, &used);
        assert(result == RADIO_HTTP_MORE || result == RADIO_HTTP_AUDIO);
        assert(used <= fragment->len);
        size_t body = fragment->len - used;
        assert(body <= sizeof d->received - d->response_size);
        memcpy(d->received + d->response_size, (const uint8_t *)fragment->payload + used, body);
        d->response_size += body;
    }
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}

static err_t server_sent(void *context, struct tcp_pcb *pcb, u16_t acknowledged)
{
    struct demo *d = context;
    d->response_acked += acknowledged;
    if (d->response_acked == INITIAL_HTTP_FRAGMENT) {
        /* Send four segments in the remaining advertised window. */
        pcb->cwnd = TCP_WND;
        tcp_nagle_disable(pcb);
        assert(tcp_write(pcb, d->wanted + INITIAL_HTTP_FRAGMENT, RECOVERY_SIZE, TCP_WRITE_FLAG_COPY) == ERR_OK);
        assert(tcp_output(pcb) == ERR_OK);
    } else if (d->response_acked == sizeof d->wanted) {
        assert(tcp_shutdown(pcb, 0, 1) == ERR_OK);
    }
    return ERR_OK;
}

static err_t server_receive(void *context, struct tcp_pcb *pcb, struct pbuf *p, err_t error)
{
    struct demo *d = context;
    assert(error == ERR_OK);
    if (!p) {
        ++d->server_closed;
        assert(tcp_close(pcb) == ERR_OK);
        return ERR_OK;
    }
    assert(p->tot_len <= sizeof d->request_buffer - d->request_size);
    assert(pbuf_copy_partial(p, d->request_buffer + d->request_size, p->tot_len, 0) == p->tot_len);
    d->request_size += p->tot_len;
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    if (d->request_size == sizeof d->request_buffer) {
        assert(memcmp(d->request_buffer, request, d->request_size) == 0);
        tcp_sent(pcb, server_sent);
        assert(tcp_write(pcb, d->wanted, INITIAL_HTTP_FRAGMENT, TCP_WRITE_FLAG_COPY) == ERR_OK);
        assert(tcp_output(pcb) == ERR_OK);
    }
    return ERR_OK;
}

static err_t accept_peer(void *context, struct tcp_pcb *pcb, err_t error)
{
    assert(error == ERR_OK);
    tcp_arg(pcb, context);
    tcp_recv(pcb, server_receive);
    return ERR_OK;
}

int main(void)
{
    demo.random = 0x4ab18d2e;
    const struct nx_lwip_time time = {millis, random_value, &demo};
    assert(nx_lwip_start(&time));
    assert(!nx_lwip_start(&time));

    radio_http_init(&demo.http);
    memcpy(demo.wanted, response_header, HEADER_SIZE);
    for (size_t i = HEADER_SIZE; i < sizeof demo.wanted; ++i)
        demo.wanted[i] = (uint8_t)i;
    demo.wanted[HEADER_SIZE] = 0xff;
    demo.wanted[HEADER_SIZE + 1] = 0xfb;

    ip_addr_t addresses[PEERS];
    for (unsigned i = 0; i < PEERS; ++i) {
        demo.peers[i].demo = &demo;
        demo.peers[i].index = i;
        uint8_t last = (uint8_t)(10 + i);
        const uint8_t mac[6] = {2, 0, 0, 0, 0, last};
        const struct nx_lwip_ipv4 ip = {{192, 0, 2, last}, {255, 255, 255, 0}, {0}};
        IP_ADDR4(&addresses[i], 192, 0, 2, last);
        assert(nx_lwip_attach(&demo.ethernet[i], mac, &ip, send_frame, &demo.peers[i]));
        assert(!nx_lwip_attach(&demo.ethernet[i], mac, &ip, send_frame, &demo.peers[i]));
        assert(nx_lwip_receive(&demo.ethernet[i], demo.wire[0].data, 60) == ERR_IF);
        nx_lwip_link(&demo.ethernet[i], 1);
    }

    struct tcp_pcb *listener = tcp_new_ip_type(IPADDR_TYPE_V4);
    assert(listener && tcp_bind(listener, &addresses[SERVER], HTTP_PORT) == ERR_OK);
    tcp_bind_netif(listener, &demo.ethernet[SERVER].netif);
    listener = tcp_listen(listener);
    assert(listener);
    tcp_arg(listener, &demo);
    tcp_accept(listener, accept_peer);

    struct tcp_pcb *client = tcp_new_ip_type(IPADDR_TYPE_V4);
    assert(client && tcp_bind(client, &addresses[CLIENT], 0) == ERR_OK);
    tcp_bind_netif(client, &demo.ethernet[CLIENT].netif);
    tcp_arg(client, &demo);
    tcp_err(client, client_error);
    tcp_recv(client, client_receive);
    assert(tcp_connect(client, &addresses[SERVER], HTTP_PORT, client_connected) == ERR_OK);

    for (; demo.now < 20000; demo.now += 10) {
        pump(&demo);
        nx_lwip_run();
        if (demo.remote_closed && demo.server_closed) break;
    }
    assert(demo.syn >= 2 && demo.arp_request && demo.arp_reply && demo.tcp_frames >= 8);
    assert(demo.connected == 1 && demo.request_size == sizeof demo.request_buffer);
    assert(demo.http.status == 200 && demo.http.has_content_length &&
           demo.http.content_length == RESPONSE_SIZE && demo.header_fragments >= 2);
    assert(demo.response_size == sizeof demo.received);
    assert(demo.recovered == RECOVERY_SIZE && demo.retransmits == 1);
    assert(memcmp(demo.received, demo.wanted + HEADER_SIZE, sizeof demo.received) == 0);
    assert(demo.remote_closed == 1 && demo.server_closed == 1);
    assert(tcp_close(listener) == ERR_OK);
    printf("openNoxon lwIP NO_SYS: ARP, SYN retry, TCP gap recovery and %u HTTP body bytes, wire frames=%u\n",
           (unsigned)demo.response_size, (unsigned)demo.tcp_frames);
    return 0;
}
