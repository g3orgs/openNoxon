/* Host integration test using two lwIP netifs on a deterministic in-memory wire. */
#include "http_server.h"
#include "api.h"
#include "../network/tcp/port.h"
#include "lwip/tcp.h"
#include "lwip/priv/tcp_priv.h"

#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum { PEER, RADIO, WIRE_SLOTS = 24 };
static const char settings[] = "{\"mode\":\"lan\",\"dhcp\":true,\"psk\":\"test-only-key\"}";
static char station_list[6601];
static const char command[] = "{\"key\":\"play\"}";
static const char local[] = "Host: 192.0.2.11:80\r\n";
static const char origin[] = "Origin: http://192.0.2.11\r\n";
static const char json[] = "Content-Type: application/json; charset=utf-8\r\n";
static unsigned validated, applied, controls, notifications;
static const char *last_settings;
static int language;
int nx_language(void) { return language; }

size_t nx_web_device_state(char *body, size_t capacity)
{
    static const char state[] = "{\"ip\":\"192.0.2.11\"}";
    assert(capacity >= sizeof state);
    memcpy(body, state, sizeof state - 1);
    return sizeof state - 1;
}

enum nx_web_result nx_web_device_network(const char *body, size_t size, int apply)
{
    if (size != sizeof settings - 1 || memcmp(body, settings, size))
        return NX_WEB_BAD_REQUEST;
    last_settings = body;
    if (apply) ++applied;
    else ++validated;
    return NX_WEB_OK;
}

enum nx_web_result nx_web_control(const char *body, size_t size)
{
    if (size == sizeof station_list - 1) {
        if (memcmp(body, station_list, size)) return NX_WEB_BAD_REQUEST;
    } else if (size != sizeof command - 1 || memcmp(body, command, size)) return NX_WEB_BAD_REQUEST;
    ++controls;
    return NX_WEB_OK;
}

static void changed(void *context)
{
    assert(context == &notifications);
    ++notifications;
}

struct wire_frame {
    size_t size;
    unsigned destination;
    uint8_t bytes[NX_LWIP_FRAME_MAX];
};

static unsigned interfaces[] = {PEER, RADIO};
static struct nx_lwip_ethernet netifs[2];
static struct wire_frame wire[WIRE_SLOTS], held;
static unsigned first, count;
static bool hold_ack;
static uint32_t now;
static struct connection {
    struct tcp_pcb *tcp;
    size_t used;
    bool connected, finished, reset;
    char content[71000];
} client;

static uint32_t millis(void *unused) { (void)unused; return now; }
static uint32_t random_value(void *unused) { (void)unused; return 0x9ea2644d; }

static bool pure_ack(const uint8_t *frame, size_t size)
{
    if (size < 54 || frame[12] != 8 || frame[13] || frame[23] != 6) return false;
    unsigned ip_length = (frame[14] & 15u) * 4;
    unsigned tcp = 14 + ip_length;
    if (tcp + 20 > size) return false;
    return frame[tcp + 13] == 0x10 &&
           (unsigned)(frame[16] << 8 | frame[17]) == ip_length + (frame[tcp + 12] >> 4) * 4;
}

static int send_frame(void *context, const uint8_t *frame, size_t size)
{
    unsigned source = *(const unsigned *)context;
    assert(size <= NX_LWIP_FRAME_MAX);
    bool keep = source == PEER && hold_ack && pure_ack(frame, size);
    if (!keep && count == WIRE_SLOTS) return 0;
    struct wire_frame *slot = keep ? &held : &wire[(first + count) % WIRE_SLOTS];
    slot->size = size;
    slot->destination = 1 - source;
    memcpy(slot->bytes, frame, size);
    if (!keep) ++count;
    return 1;
}

static void pump(void)
{
    for (unsigned budget = 500; count && budget; --budget) {
        struct wire_frame frame = wire[first];
        first = (first + 1) % WIRE_SLOTS;
        --count;
        assert(nx_lwip_receive(&netifs[frame.destination], frame.bytes, frame.size) == ERR_OK);
    }
    assert(!count);
}

static void advance(unsigned milliseconds)
{
    for (unsigned i = 0; i < milliseconds; i += 10) {
        pump();
        nx_lwip_run();
        now += 10;
    }
    pump();
}

static err_t peer_receive(void *context, struct tcp_pcb *tcp, struct pbuf *p, err_t err)
{
    struct connection *c = context;
    assert(err == ERR_OK);
    if (!p) {
        c->finished = true;
        c->tcp = NULL;
        tcp_arg(tcp, NULL);
        tcp_recv(tcp, NULL);
        tcp_err(tcp, NULL);
        assert(tcp_close(tcp) == ERR_OK);
        return ERR_OK;
    }
    assert(c->used + p->tot_len < sizeof c->content);
    assert(pbuf_copy_partial(p, c->content + c->used, p->tot_len, 0) == p->tot_len);
    c->used += p->tot_len;
    tcp_recved(tcp, p->tot_len);
    pbuf_free(p);
    tcp_ack_now(tcp);
    assert(tcp_output(tcp) == ERR_OK);
    return ERR_OK;
}

static void peer_error(void *context, err_t err)
{
    assert(err == ERR_RST);
    struct connection *c = context;
    c->tcp = NULL;
    c->reset = true;
}

static err_t peer_connected(void *context, struct tcp_pcb *tcp, err_t err)
{
    assert(err == ERR_OK && tcp);
    ((struct connection *)context)->connected = true;
    return ERR_OK;
}

static void connect_peer(void)
{
    assert(!client.tcp && !hold_ack);
    client = (struct connection){0};
    ip_addr_t peer, radio;
    IP_ADDR4(&peer, 192, 0, 2, 10);
    IP_ADDR4(&radio, 192, 0, 2, 11);
    client.tcp = tcp_new_ip_type(IPADDR_TYPE_V4);
    assert(client.tcp && tcp_bind(client.tcp, &peer, 0) == ERR_OK);
    tcp_bind_netif(client.tcp, &netifs[PEER].netif);
    tcp_arg(client.tcp, &client);
    tcp_recv(client.tcp, peer_receive);
    tcp_err(client.tcp, peer_error);
    tcp_nagle_disable(client.tcp);
    assert(tcp_connect(client.tcp, &radio, 80, peer_connected) == ERR_OK);
    advance(300);
    assert(client.connected);
}

static void send_request(const char *bytes)
{
    assert(tcp_write(client.tcp, bytes, (u16_t)strlen(bytes), TCP_WRITE_FLAG_COPY) == ERR_OK);
    assert(tcp_output(client.tcp) == ERR_OK);
    advance(300);
}

static void status(unsigned status)
{
    char expected[24];
    snprintf(expected, sizeof expected, "HTTP/1.1 %u ", status);
    assert(strncmp(client.content, expected, strlen(expected)) == 0);
    assert(strstr(client.content, "\r\nConnection: close\r\n"));
    assert(!strstr(client.content, "test-only-key"));
    assert(!strstr(client.content, "Access-Control-Allow-Origin:"));
}

static void post(const char *route, const char *host, const char *source, const char *type,
                 const char *body)
{
    char request[512];
    int n = snprintf(request, sizeof request, "POST %s HTTP/1.1\r\n%s%s%s"
                     "Content-Length: %zu\r\n\r\n%s", route, host, source, type, strlen(body), body);
    assert(n > 0 && (size_t)n < sizeof request);
    send_request(request);
}

static void debug_snapshot(void *context, struct nx_web_debug *debug)
{
    assert(context == &notifications);
    *debug = (struct nx_web_debug){
        .playing = true, .buffering = true, .rate_sample = true,
        .codec = NX_WEB_DEBUG_OPUS, .link = NX_WEB_DEBUG_WLAN,
        .transport = NX_WEB_DEBUG_HTTPS,
        .source_hz = 48000, .output_hz = 44100, .input_kbps = 0,
        .compressed_bytes = 32768, .pcm_frames = 4096,
        .gaps = UINT32_MAX, .underruns = 1, .tcp_buffer_bytes = 1500,
        .tcp_window_retries = 4, .tcp_pause_ms = 250, .decoder_us = 12500,
    };
}

int main(void)
{
    static char page[70000];
    memset(page, 'p', sizeof page);
    const struct nx_lwip_time time = {millis, random_value, NULL};
    const struct nx_lwip_ipv4 peer = {{192, 0, 2, 10}, {255, 255, 255, 0}, {0}};
    const struct nx_lwip_ipv4 radio = {{192, 0, 2, 11}, {255, 255, 255, 0}, {0}};
    const struct nx_lwip_ipv4 no_address = {{0}, {0}, {0}};
    const uint8_t peer_mac[] = {2, 0, 0, 0, 0, 10}, radio_mac[] = {2, 0, 0, 0, 0, 11};
    assert(nx_lwip_start(&time));
    assert(nx_lwip_attach(&netifs[PEER], peer_mac, &peer, send_frame, &interfaces[PEER]));
    assert(nx_lwip_attach(&netifs[RADIO], radio_mac, &no_address, send_frame, &interfaces[RADIO]));
    netif_set_default(&netifs[RADIO].netif);
    assert(nx_web_http_start(page, sizeof page, changed, &notifications));
    nx_lwip_link(&netifs[PEER], 1);
    nx_lwip_link(&netifs[RADIO], 1);
    nx_lwip_set_ipv4(&netifs[RADIO], &radio);

    connect_peer();
    send_request("GET /index.asp HTTP/1.0\r\nHost: 192.0.2.11\r\n\r");
    assert(!client.used);
    send_request("\n");
    assert(client.finished);
    status(200);
    const char *body = strstr(client.content, "\r\n\r\n");
    assert(body && !memcmp(body + 4, page, sizeof page));
    assert(client.used == (size_t)(body + 4 - client.content) + sizeof page);

    connect_peer();
    send_request("GET /api/state HTTP/1.1\r\nHost: 192.0.2.11\r\n\r\n");
    status(200);
    assert(client.finished && strstr(client.content, "{\"ip\":\"192.0.2.11\"}"));

    connect_peer();
    send_request("GET /api/debug HTTP/1.1\r\nHost: 192.0.2.11\r\n\r\n");
    status(200);
    assert(client.finished && strstr(client.content, "{\"available\":false}"));
    nx_web_http_set_debug(debug_snapshot);
    connect_peer();
    send_request("GET /api/debug HTTP/1.1\r\nHost: 192.0.2.11\r\n\r\n");
    status(200);
    assert(client.finished && strstr(client.content, "Cache-Control: no-store"));
    assert(strstr(client.content,
                  "{\"available\":true,\"playing\":true,\"buffering\":true,\"codec\":\"opus\",\"link\":\"wlan\","
                  "\"transport\":\"https\","
                  "\"source_hz\":48000,\"output_hz\":44100,\"input_kbps\":0,\"compressed_bytes\":32768,"
                  "\"pcm_frames\":4096,\"gaps\":4294967295,\"underruns\":1,\"tcp_buffer_bytes\":1500,"
                  "\"tcp_window_retries\":4,\"tcp_pause_ms\":250,\"decoder_us\":12500,\"cpu_audio_pct\":null,"
                  "\"cpu_net_pct\":null,\"cpu_wlan_pct\":null}"));
    connect_peer();
    post("/api/debug", local, origin, json, "{}");
    status(405);
    connect_peer();
    send_request("GET /api/debug HTTP/1.1\r\nHost: other.test\r\n\r\n");
    status(403);
    assert(!notifications);

    static const char *const timing[] = {"eine Sekunde", "one second", "un segundo", "une seconde"};
    for (language = 0; language < 4; ++language) {
        connect_peer();
        send_request(language == 0 ?
            "GET /1003/firmware_update_prepare.asp HTTP/1.1\r\nHost: 192.0.2.11\r\n\r\n" :
            "GET /1003/firmware_update_prepare.asp?dlang=1003/ HTTP/1.1\r\nHost: 192.0.2.11\r\n\r\n");
        status(200);
        const char *backup = strstr(client.content, "../#exportSettings");
        const char *reset = strstr(client.content, "Reset");
        assert(client.finished && backup && reset && backup < reset);
        assert(strstr(backup, "../#exportCsv") && strstr(backup, "6856"));
        assert(strstr(reset, timing[language]) && strstr(reset, "DHCP") && strstr(reset, ".bcd"));
    }
    language = 0;

    connect_peer();
    post("/api/network", "Host: other.test\r\n", origin, json, settings);
    status(403);
    connect_peer();
    post("/api/network", local, "Origin: http://192.0.2.11:81\r\n", json, settings);
    status(403);
    connect_peer();
    post("/api/network", local, origin, "Content-Type: text/plain\r\n", settings);
    status(415);
    connect_peer();
    send_request("GET / HTTP/1.1\r\nHost: 192.0.2.11\r\nHost: 192.0.2.11\r\n\r\n");
    status(400);
    connect_peer();
    send_request("POST /api/network HTTP/1.1\r\nHost: 192.0.2.11\r\n"
                 "Origin: http://192.0.2.11\r\nContent-Type: application/json\r\n"
                 "Content-Length: 2\r\nTransfer-Encoding: chunked\r\n\r\n{}");
    status(400);
    assert(!validated && !applied && !notifications);

    connect_peer();
    hold_ack = true;
    post("/api/network", local, origin, json, settings);
    status(200);
    assert(!client.finished && validated == 1 && !applied && !notifications && held.size);
    hold_ack = false;
    assert(nx_lwip_receive(&netifs[RADIO], held.bytes, held.size) == ERR_OK);
    advance(300);
    assert(client.finished && applied == 1 && notifications == 1);
    for (size_t i = 0; i < sizeof settings - 1; ++i) assert(!last_settings[i]);

    connect_peer();
    hold_ack = true;
    post("/api/network", local, origin, json, settings);
    status(200);
    assert(validated == 2 && applied == 1);
    hold_ack = false;
    tcp_err(client.tcp, NULL);
    tcp_abort(client.tcp);
    client.tcp = NULL;
    advance(300);
    assert(applied == 1 && notifications == 1);
    for (size_t i = 0; i < sizeof settings - 1; ++i) assert(!last_settings[i]);

    connect_peer();
    post("/api/control", local, origin, json, command);
    status(200);
    assert(client.finished && controls == 1 && notifications == 2);

    /* A whole escaped station list is larger than the normal command
     * limit. Submit it across TCP segments; notify only once at the end. */
    connect_peer();
    char headers[256];
    memset(station_list, 'x', sizeof station_list - 1);
    snprintf(headers, sizeof headers, "POST /api/control HTTP/1.1\r\n%s%s%s"
             "Content-Length: %zu\r\n\r\n", local, origin, json, sizeof station_list - 1);
    send_request(headers);
    for (unsigned part = 0; part < 6; ++part) {
        assert(!client.used && controls == 1);
        send_request(station_list + (sizeof station_list - 1) - 1100);
    }
    status(200);
    assert(client.finished && controls == 2 && notifications == 3);

    connect_peer();
    send_request("GET / HTTP/1.1\r\nHost: 192.0.2.11\r\n");
    advance(13000);
    assert(client.reset && !client.used);
    puts("openNoxon lwIP HTTP: routes, request fragmentation, checked origin, ACK-gated network, cleanup");
    return 0;
}
