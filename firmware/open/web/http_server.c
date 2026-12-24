#include "http_server.h"
#include "api.h"
#include "service.h"

#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/sys.h"
#include "lwip/tcp.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum {
    PORT = 80, CLIENTS = 2, HEADER_LIMIT = 2048, STATE_LIMIT = NX_WEB_STATE_LIMIT,
    STORAGE_SIZE = STATE_LIMIT,
    SEND_WINDOW = 2048, DEADLINE_MS = 12000,
};

_Static_assert(HEADER_LIMIT + NX_WEB_IMPORT_LIMIT <= STORAGE_SIZE && STORAGE_SIZE <= UINT16_MAX,
               "HTTP buffers must fit in a pbuf copy");

enum route { PAGE, STATE, DEBUG, NETWORK, CONTROL, RECOVERY, NOT_FOUND };

struct bytes {
    const char *data;
    size_t size;
};

struct client {
    struct tcp_pcb *tcp;
    uint32_t started;
    enum route route;
    size_t used, head_size, body_size, queued, acked;
    char storage[STORAGE_SIZE];
    char response_head[320];
    struct bytes response;
    size_t response_head_size;
};

static struct {
    struct tcp_pcb *listener;
    struct client clients[CLIENTS];
    struct client *pending_network;
    struct bytes html;
    void (*changed)(void *);
    void (*debug)(void *, struct nx_web_debug *);
    void *context;
} server;

static const char json[] = "application/json; charset=utf-8";
static const char html[] = "text/html; charset=utf-8";
static const char denied[] = "{\"error\":\"Anfrage abgelehnt.\"}";
static const char ok[] = "{\"ok\":true}";

static struct bytes literal(const char *s)
{
    return (struct bytes){s, strlen(s)};
}

static bool equal(struct bytes a, const char *b)
{
    size_t n = strlen(b);
    return a.size == n && !memcmp(a.data, b, n);
}

static bool equal_folded(struct bytes a, const char *lower)
{
    if (a.size != strlen(lower)) return false;
    for (size_t i = 0; i < a.size; ++i) {
        unsigned char ch = (unsigned char)a.data[i];
        if (ch >= 'A' && ch <= 'Z') ch = (unsigned char)(ch + 'a' - 'A');
        if (ch != (unsigned char)lower[i]) return false;
    }
    return true;
}

static const char *find_byte(const char *data, size_t size, char byte)
{
    for (size_t i = 0; i < size; ++i)
        if (data[i] == byte) return data + i;
    return NULL;
}

static bool line_next(struct bytes *rest, struct bytes *line)
{
    for (size_t i = 0; i + 1 < rest->size; ++i) {
        if (rest->data[i] == '\r' && rest->data[i + 1] == '\n') {
            *line = (struct bytes){rest->data, i};
            rest->data += i + 2;
            rest->size -= i + 2;
            return true;
        }
    }
    return false;
}

static struct bytes trim(struct bytes value)
{
    while (value.size && (*value.data == ' ' || *value.data == '\t')) {
        ++value.data;
        --value.size;
    }
    while (value.size && (value.data[value.size - 1] == ' ' || value.data[value.size - 1] == '\t'))
        --value.size;
    return value;
}

static bool field_next(struct bytes line, struct bytes *name, struct bytes *value)
{
    static const char special[] = "!#$%&'*+-.^_`|~";
    size_t i = 0;
    for (; i < line.size && line.data[i] != ':'; ++i) {
        const char ch = line.data[i];
        bool alpha = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
        bool number = ch >= '0' && ch <= '9';
        if (!alpha && !number && !find_byte(special, sizeof special - 1, ch)) return false;
    }
    if (!i || i == line.size) return false;
    *name = (struct bytes){line.data, i};
    *value = trim((struct bytes){line.data + i + 1, line.size - i - 1});
    for (i = 0; i < value->size; ++i) {
        unsigned char ch = (unsigned char)value->data[i];
        if ((ch < 32 && ch != '\t') || ch == 127) return false;
    }
    return true;
}

static bool local_address(struct bytes value, const struct tcp_pcb *tcp)
{
    char address[16];
    if (!ip4addr_ntoa_r(ip_2_ip4(&tcp->local_ip), address, sizeof address)) return false;
    size_t size = strlen(address);
    if (value.size < size || memcmp(value.data, address, size)) return false;
    return value.size == size ||
           (value.size == size + 3 && !memcmp(value.data + size, ":80", 3));
}

static bool local_origin(struct bytes value, const struct tcp_pcb *tcp)
{
    return value.size >= 7 && !memcmp(value.data, "http://", 7) &&
           local_address((struct bytes){value.data + 7, value.size - 7}, tcp);
}

static bool json_type(struct bytes field)
{
    const char *separator = find_byte(field.data, field.size, ';');
    if (!separator) return equal_folded(field, "application/json");
    size_t type = (size_t)(separator - field.data);
    return equal_folded(trim((struct bytes){field.data, type}), "application/json") &&
           equal_folded(trim((struct bytes){separator + 1, field.size - type - 1}), "charset=utf-8");
}

static const char *content_length(struct bytes field, size_t *length)
{
    if (!field.size) return "400 Bad Request";
    size_t number = 0;
    for (size_t i = 0; i < field.size; ++i) {
        unsigned digit = (unsigned char)field.data[i] - (unsigned)'0';
        if (digit > 9) return "400 Bad Request";
        if (number > (NX_WEB_IMPORT_LIMIT - digit) / 10) return "413 Content Too Large";
        number = 10 * number + digit;
    }
    *length = number;
    return NULL;
}

static enum route resource(struct bytes target)
{
    size_t path_size = target.size;
    for (size_t i = 0; i < target.size; ++i) {
        unsigned char ch = (unsigned char)target.data[i];
        if (ch <= ' ' || ch >= 127 || ch == '#') return NOT_FOUND;
        if (ch == '?' && path_size == target.size) path_size = i;
    }
    target.size = path_size;
    if (equal(target, "/") || equal(target, "/index.asp")) return PAGE;
    if (equal(target, "/api/state")) return STATE;
    if (equal(target, "/api/debug")) return DEBUG;
    if (equal(target, "/api/network")) return NETWORK;
    if (equal(target, "/api/control")) return CONTROL;
    if (equal(target, "/1003/firmware_update_prepare.asp")) return RECOVERY;
    return NOT_FOUND;
}

static const char *parse_request(struct client *c)
{
    struct bytes rest = {c->storage, c->head_size}, line;
    if (!line_next(&rest, &line)) return "400 Bad Request";
    const char *target = find_byte(line.data, line.size, ' ');
    if (!target) return "400 Bad Request";
    struct bytes method = {line.data, (size_t)(target - line.data)};
    bool post = equal(method, "POST");
    if (!post && !equal(method, "GET")) return "405 Method Not Allowed";
    ++target;
    const char *version = find_byte(target, (size_t)(line.data + line.size - target), ' ');
    if (!version || version == target) return "400 Bad Request";
    struct bytes protocol = {version + 1, (size_t)(line.data + line.size - version - 1)};
    if (!equal(protocol, "HTTP/1.0") && !equal(protocol, "HTTP/1.1")) return "400 Bad Request";

    struct bytes host = {0}, origin = {0}, type = {0}, length = {0};
    while (line_next(&rest, &line) && line.size) {
        struct bytes name, value;
        if (!field_next(line, &name, &value)) return "400 Bad Request";
        struct bytes *field = NULL;
        if (equal_folded(name, "host")) field = &host;
        else if (equal_folded(name, "origin")) field = &origin;
        else if (equal_folded(name, "content-type")) field = &type;
        else if (equal_folded(name, "content-length")) field = &length;
        else if (equal_folded(name, "transfer-encoding") || equal_folded(name, "expect"))
            return "400 Bad Request";
        if (field) {
            if (field->data) return "400 Bad Request";
            *field = value;
        }
    }
    if (!host.data || !local_address(host, c->tcp)) return "403 Forbidden";
    if (post && (!origin.data || !local_origin(origin, c->tcp))) return "403 Forbidden";
    if (post && (!type.data || !json_type(type))) return "415 Unsupported Media Type";
    if (length.data) {
        const char *error = content_length(length, &c->body_size);
        if (error) return error;
    }
    if (post != (c->body_size != 0)) return "400 Bad Request";

    c->route = resource((struct bytes){target, (size_t)(version - target)});
    if (c->route == NETWORK && c->body_size > NX_WEB_REQUEST_LIMIT) return "413 Content Too Large";
    if (c->route == NOT_FOUND) return "404 Not Found";
    if (post != (c->route == NETWORK || c->route == CONTROL)) return "405 Method Not Allowed";
    return NULL;
}

static void clear_input(struct client *c)
{
    volatile char *bytes = c->storage;
    for (size_t i = 0; i < c->used;) {
        size_t end = c->used - i > 1024 ? i + 1024 : c->used;
        while (i < end) bytes[i++] = 0;
        if (i < c->used) service_hardware();
    }
    c->used = 0;
}

static void release(struct client *c)
{
    if (server.pending_network == c) server.pending_network = NULL;
    clear_input(c);
    c->tcp = NULL;
}

static void detach(struct tcp_pcb *tcp)
{
    tcp_arg(tcp, NULL);
    tcp_recv(tcp, NULL);
    tcp_sent(tcp, NULL);
    tcp_poll(tcp, NULL, 0);
    tcp_err(tcp, NULL);
}

static err_t close_client(struct client *c, bool graceful)
{
    struct tcp_pcb *tcp = c->tcp;
    detach(tcp);
    release(c);
    if (graceful && tcp_close(tcp) == ERR_OK) return ERR_OK;
    tcp_abort(tcp);
    return ERR_ABRT;
}

static size_t response_size(const struct client *c)
{
    return c->response_head_size + c->response.size;
}

static err_t send_more(struct client *c)
{
    while (c->queued < response_size(c) && c->queued - c->acked < SEND_WINDOW) {
        const char *bytes;
        size_t count;
        if (c->queued < c->response_head_size) {
            bytes = c->response_head + c->queued;
            count = c->response_head_size - c->queued;
        } else {
            bytes = c->response.data + (c->queued - c->response_head_size);
            count = response_size(c) - c->queued;
        }
        size_t limit = SEND_WINDOW - (c->queued - c->acked);
        if (limit > tcp_sndbuf(c->tcp)) limit = tcp_sndbuf(c->tcp);
        if (!limit) break;
        if (count > limit) count = limit;
        service_hardware();
        err_t error = tcp_write(c->tcp, bytes, (u16_t)count, TCP_WRITE_FLAG_COPY);
        if (error == ERR_MEM) break;
        if (error != ERR_OK) return close_client(c, false);
        c->queued += count;
    }
    service_hardware();
    (void)tcp_output(c->tcp);
    service_hardware();
    return ERR_OK;
}

static char *append(char *out, const char *text)
{
    while (*text) *out++ = *text++;
    return out;
}

static char *append_number(char *out, size_t value)
{
    char digits[3 * sizeof value];
    unsigned n = 0;
    for (;; value /= 10) {
        digits[n++] = (char)('0' + value % 10);
        if (value < 10) break;
    }
    while (n) *out++ = digits[--n];
    return out;
}

static struct bytes debug_response(struct client *c)
{
    if (!server.debug) return literal("{\"available\":false}");
    struct nx_web_debug sample = {0};
    server.debug(server.context, &sample);
    static const char *const codecs[] = {"none", "mp3", "aac", "opus", "tone"};
    static const char *const links[] = {"offline", "lan", "wlan"};
    static const char *const transports[] = {"none", "http", "https"};
    const unsigned codec = sample.codec, link = sample.link, transport = sample.transport;
    char *out = append(c->storage, "{\"available\":true,\"playing\":");
    out = append(out, sample.playing ? "true" : "false");
    out = append(out, ",\"buffering\":");
    out = append(out, sample.buffering ? "true" : "false");
    out = append(out, ",\"codec\":\"");
    out = append(out, codec <= NX_WEB_DEBUG_TONE ? codecs[codec] : codecs[0]);
    out = append(out, "\",\"link\":\"");
    out = append(out, link <= NX_WEB_DEBUG_WLAN ? links[link] : links[0]);
    out = append(out, "\",\"transport\":\"");
    out = append(out, transport <= NX_WEB_DEBUG_HTTPS ? transports[transport] : transports[0]);
    *out++ = '"';

    /* Fixed field names and at most ten digits per number. */
    const struct { const char *key; uint32_t value; bool valid; } numbers[] = {
        {"source_hz", sample.source_hz, true},
        {"output_hz", sample.output_hz, true},
        {"input_kbps", sample.input_kbps, sample.rate_sample},
        {"compressed_bytes", sample.compressed_bytes, true},
        {"pcm_frames", sample.pcm_frames, true},
        {"gaps", sample.gaps, true},
        {"underruns", sample.underruns, true},
        {"tcp_buffer_bytes", sample.tcp_buffer_bytes, true},
        {"tcp_window_retries", sample.tcp_window_retries, true},
        {"tcp_pause_ms", sample.tcp_pause_ms, true},
        {"decoder_us", sample.decoder_us, true},
        {"cpu_audio_pct", sample.cpu_audio_pct, sample.cpu_sample},
        {"cpu_net_pct", sample.cpu_net_pct, sample.cpu_sample},
        {"cpu_wlan_pct", sample.cpu_wlan_pct, sample.cpu_sample},
    };
    _Static_assert(STORAGE_SIZE >= 120 + 32 * (sizeof numbers / sizeof numbers[0]),
                   "Debug JSON must fit in client storage");
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; ++i) {
        out = append(out, ",\"");
        out = append(out, numbers[i].key);
        out = append(out, "\":");
        out = numbers[i].valid ? append_number(out, numbers[i].value) : append(out, "null");
    }
    *out++ = '}';
    c->used = (size_t)(out - c->storage);
    return (struct bytes){c->storage, c->used};
}

static err_t reply(struct client *c, const char *status, const char *type, struct bytes body)
{
    c->response = body;
    char *out = append(c->response_head, "HTTP/1.1 ");
    out = append(out, status);
    out = append(out, "\r\nContent-Type: ");
    out = append(out, type);
    out = append(out, "\r\nContent-Length: ");
    out = append_number(out, body.size);
    out = append(out, "\r\nConnection: close\r\nCache-Control: no-store\r\n"
                      "X-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n"
                      "Referrer-Policy: no-referrer\r\n\r\n");
    c->response_head_size = (size_t)(out - c->response_head);
    return send_more(c);
}

static err_t refuse(struct client *c, const char *status)
{
    clear_input(c);
    return reply(c, status, json, literal(denied));
}

static void notify(void)
{
    if (server.changed) server.changed(server.context);
}

static err_t dispatch(struct client *c)
{
    service_hardware();
    if (c->route == PAGE || c->route == RECOVERY) {
        clear_input(c);
        return reply(c, "200 OK", html, c->route == PAGE ? server.html : literal(nx_web_recovery_page()));
    }
    if (c->route == STATE) {
        clear_input(c);
        c->used = nx_web_device_state(c->storage, STATE_LIMIT);
        if (!c->used || c->used > STATE_LIMIT) {
            c->used = STATE_LIMIT;
            return refuse(c, "500 Internal Server Error");
        }
        return reply(c, "200 OK", json, (struct bytes){c->storage, c->used});
    }
    if (c->route == DEBUG) {
        clear_input(c);
        return reply(c, "200 OK", json, debug_response(c));
    }
    if (server.pending_network) return refuse(c, "409 Conflict");

    const char *body = c->storage + c->head_size;
    enum nx_web_result result = c->route == NETWORK ?
        nx_web_device_network(body, c->body_size, 0) : nx_web_control(body, c->body_size);
    if (result != NX_WEB_OK) return refuse(c, "400 Bad Request");
    if (c->route == NETWORK) server.pending_network = c;
    else {
        clear_input(c);
        notify();
    }
    return reply(c, "200 OK", json, literal(ok));
}

static bool expired(struct client *c)
{
    return (uint32_t)(sys_now() - c->started) >= DEADLINE_MS;
}

static err_t receive(void *context, struct tcp_pcb *tcp, struct pbuf *p, err_t error)
{
    struct client *c = context;
    if (error != ERR_OK || expired(c) || (p && c->response_head_size)) {
        if (p) pbuf_free(p);
        return close_client(c, false);
    }
    if (!p) return c->response_head_size ? ERR_OK : close_client(c, true);

    size_t before = c->used;
    u16_t size = p->tot_len;
    bool fits = size <= sizeof c->storage - before;
    u16_t copied = fits ? pbuf_copy_partial(p, c->storage + before, size, 0) : 0;
    c->used += copied;
    tcp_recved(tcp, size);
    pbuf_free(p);
    service_hardware();
    if (!fits) return refuse(c, "413 Content Too Large");
    if (copied != size) return close_client(c, false);

    if (!c->head_size) {
        size_t limit = c->used < HEADER_LIMIT ? c->used : HEADER_LIMIT;
        for (size_t i = before >= 3 ? before - 3 : 0; i + 4 <= limit; ++i) {
            if (!memcmp(c->storage + i, "\r\n\r\n", 4)) {
                c->head_size = i + 4;
                break;
            }
        }
        if (!c->head_size) return c->used < HEADER_LIMIT ? ERR_OK :
                                  refuse(c, "431 Request Header Fields Too Large");
        const char *status = parse_request(c);
        if (status) return refuse(c, status);
    }
    size_t total = c->head_size + c->body_size;
    if (c->used < total) return ERR_OK;
    if (c->used > total) return refuse(c, "400 Bad Request");
    return dispatch(c);
}

static err_t sent(void *context, struct tcp_pcb *tcp, u16_t length)
{
    (void)tcp;
    struct client *c = context;
    if (expired(c) || length > c->queued - c->acked) return close_client(c, false);
    c->acked += length;
    if (c->acked != response_size(c)) return send_more(c);

    if (server.pending_network == c &&
        nx_web_device_network(c->storage + c->head_size, c->body_size, 1) == NX_WEB_OK) notify();
    return close_client(c, true);
}

static err_t poll(void *context, struct tcp_pcb *tcp)
{
    (void)tcp;
    struct client *c = context;
    if (expired(c)) return close_client(c, false);
    return c->response_head_size ? send_more(c) : ERR_OK;
}

static void failed(void *context, err_t error)
{
    (void)error;
    release(context);
}

static err_t accept_client(void *context, struct tcp_pcb *tcp, err_t error)
{
    (void)context;
    if (!tcp) return ERR_MEM;
    if (error == ERR_OK && !ip4_addr_isany(ip_2_ip4(&tcp->local_ip))) {
        for (unsigned i = 0; i < CLIENTS; ++i) {
            struct client *c = &server.clients[i];
            if (c->tcp) continue;
            c->tcp = tcp;
            c->started = sys_now();
            c->used = c->head_size = c->body_size = c->queued = c->acked = 0;
            c->response = (struct bytes){0};
            c->response_head_size = 0;
            tcp_arg(tcp, c);
            tcp_recv(tcp, receive);
            tcp_sent(tcp, sent);
            tcp_poll(tcp, poll, 2);
            tcp_err(tcp, failed);
            return ERR_OK;
        }
    }
    tcp_abort(tcp);
    return ERR_ABRT;
}

int nx_web_http_start(const char *page, size_t size, void (*changed)(void *), void *context)
{
    if (!page || !size || size > SIZE_MAX - sizeof server.clients[0].response_head ||
        server.listener || !netif_default) return 0;
    struct tcp_pcb *tcp = tcp_new_ip_type(IPADDR_TYPE_V4);
    if (!tcp) return 0;
    if (tcp_bind(tcp, IP4_ADDR_ANY, PORT) != ERR_OK) {
        tcp_close(tcp);
        return 0;
    }
    tcp_bind_netif(tcp, netif_default);
    server.listener = tcp_listen_with_backlog(tcp, CLIENTS);
    if (!server.listener) {
        tcp_close(tcp);
        return 0;
    }
    server.html = (struct bytes){page, size};
    server.changed = changed;
    server.context = context;
    tcp_accept(server.listener, accept_client);
    return 1;
}

void nx_web_http_set_debug(void (*snapshot)(void *, struct nx_web_debug *))
{
    server.debug = snapshot;
}
