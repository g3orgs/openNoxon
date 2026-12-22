#include "mqtt_client.h"
#include "../app/mqtt_discovery.h"
#include "../ui/noxon_ui.h"
#include "tcp/port.h"
#include "lwip/dns.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { RADIO, BROKER, WIRE_SLOTS = 24, BROKER_PORT = 21883 };
static struct nx_lwip_ethernet peers[2];
static struct {
    uint8_t bytes[NX_LWIP_FRAME_MAX];
    size_t size;
    unsigned destination;
} wire[WIRE_SLOTS];
static unsigned head, queued, network_mode, connects, subscribes, online, offline;
static unsigned states, results, commands_acked, pings, dns_requests;
static unsigned discovered, removed;
static struct tcp_pcb *stream;
static uint32_t now = UINT32_MAX - 1000u;
static uint32_t random_state = 27921041u;
static struct nx_mqtt_config config = {
    .host = "192.0.2.11", .username = "radio", .password = "bad",
    .port = BROKER_PORT
};
static char command_topic[80] = "opennoxon/02000000000a/set";
static char availability_topic[80] = "opennoxon/02000000000a/availability";
static char state_topic[80] = "opennoxon/02000000000a/state";
static const char body[] = "{\"id\":\"wake\",\"action\":\"play\",\"preset\":1}";
static const char *radio_ip = "192.0.2.10";

static uint32_t millis(void *unused) { (void)unused; return now; }

static uint32_t random_value(void *unused)
{
    (void)unused;
    random_state = random_state * 1664525u + 1013904223u;
    return random_state;
}

static int send_frame(void *context, const uint8_t *frame, size_t size)
{
    assert(size <= sizeof wire[0].bytes);
    if (queued == WIRE_SLOTS) return 0;
    unsigned index = (head + queued++) % WIRE_SLOTS;
    wire[index].destination = context == &peers[RADIO] ? BROKER : RADIO;
    wire[index].size = size;
    memcpy(wire[index].bytes, frame, size);
    return 1;
}

static void pump(void)
{
    unsigned iterations = 0;
    while (queued) {
        assert(++iterations < 200);
        unsigned index = head;
        head = (head + 1) % WIRE_SLOTS;
        --queued;
        struct nx_lwip_ethernet *peer = &peers[wire[index].destination];
        if (netif_is_link_up(&peer->netif))
            assert(nx_lwip_receive(peer, wire[index].bytes, wire[index].size) == ERR_OK);
    }
}

static void step(unsigned ms)
{
    now += ms;
    nx_lwip_run();
    pump();
    nx_mqtt_poll(&config, radio_ip, network_mode, now);
    pump();
}

static void wait_for(enum nx_mqtt_status status)
{
    for (unsigned i = 0; i < 250 && nx_mqtt_status() != status; ++i) step(20);
    assert(nx_mqtt_status() == status);
}

static void send_bytes(const uint8_t *bytes, uint16_t size)
{
    assert(tcp_write(stream, bytes, size, TCP_WRITE_FLAG_COPY) == ERR_OK);
    assert(tcp_output(stream) == ERR_OK);
}

static void send_ack(unsigned type, const uint8_t *id, unsigned response)
{
    uint8_t suback[] = {(uint8_t)type, 3, id[0], id[1], (uint8_t)response};
    bool subscription = type == 0x90;
    if (!subscription) suback[1] = 2;
    send_bytes(suback, subscription ? sizeof suback : 4);
}

static size_t read_text(const uint8_t *bytes, size_t length, const char *wanted)
{
    size_t size = strlen(wanted);
    assert(length >= 2 && size <= length - 2 && (bytes[0] * 256u + bytes[1]) == size);
    assert(!memcmp(bytes + 2, wanted, size));
    return size + 2;
}

static const uint8_t *read_connect(const uint8_t *bytes, size_t length)
{
    static const uint8_t header[] = {0, 4, 'M', 'Q', 'T', 'T', 4, 0xee, 0, 30};
    assert(length >= sizeof header && !memcmp(bytes, header, sizeof header));
    size_t offset = sizeof header;
    offset += read_text(bytes + offset, length - offset, "noxon02000000000a");
    offset += read_text(bytes + offset, length - offset, availability_topic);
    offset += read_text(bytes + offset, length - offset, "offline");
    offset += read_text(bytes + offset, length - offset, "radio");
    offset += read_text(bytes + offset, length - offset, config.password);
    assert(length == offset);
    ++connects;
    static uint8_t reply[] = {0x20, 2, 0, 0};
    reply[3] = !strcmp(config.password, "good") ? 0 : 4;
    return reply;
}

static void read_publish(uint8_t kind, const uint8_t *bytes, size_t length)
{
    assert((kind & 6u) == 2u && length >= 4);
    size_t topic_length = bytes[0] * 256u + bytes[1];
    assert(topic_length < 80 && topic_length <= length - 4);
    char topic[80];
    memcpy(topic, bytes + 2, topic_length);
    topic[topic_length] = '\0';
    const uint8_t *id = bytes + 2 + topic_length, *value = id + 2;
    size_t value_length = length - topic_length - 4;
    if (!strcmp(topic, availability_topic)) {
        assert(kind & 1u);
        if (value_length == 6 && !memcmp("online", value, 6)) ++online;
        else {
            assert(value_length == 7 && !memcmp("offline", value, 7));
            ++offline;
        }
    } else if (!strcmp(topic, state_topic)) {
        assert((kind & 1u) && value_length == 2 && !memcmp("{}", value, 2));
        ++states;
    } else if (!strncmp(topic, "homeassistant/", 14)) {
        char expected_topic[NX_HA_TOPIC_BYTES], payload[NX_HA_PAYLOAD_BYTES];
        unsigned index = value_length ? discovered++ : removed++;
        size_t size = nx_mqtt_discovery(index, "02000000000a", config.base_topic, expected_topic, payload);
        assert(size && (kind & 1u) && !strcmp(topic, expected_topic));
        if (value_length) assert(value_length == size && !memcmp(payload, value, size));
    } else {
        assert(!(kind & 1u) && !strcmp(topic, "opennoxon/02000000000a/result") &&
               value_length == 2 && !memcmp("{}", value, 2));
        ++results;
    }
    send_ack(0x40, id, 0);
}

/* Fixture accepts the small packets generated by the client and responds
 * as a broker. Ethernet delivery is deferred to keep lwIP non-reentrant. */
static err_t broker_receive(void *context, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
    (void)context;
    assert(err == ERR_OK && stream == pcb);
    if (!p) {
        stream = NULL;
        tcp_err(pcb, NULL);
        assert(tcp_close(pcb) == ERR_OK);
        return ERR_OK;
    }
    uint8_t bytes[1024];
    assert(p->tot_len <= sizeof bytes);
    size_t transferred = pbuf_copy_partial(p, bytes, p->tot_len, 0);
    assert(transferred == p->tot_len);
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    for (size_t offset = 0; offset < transferred;) {
        assert(transferred - offset >= 2);
        uint8_t kind = bytes[offset++];
        size_t length = 0;
        for (unsigned shift = 0;; shift += 7) {
            assert(offset < transferred && shift < 28);
            uint8_t part = bytes[offset++];
            length |= (size_t)(part & 127u) << shift;
            if (!(part & 128u)) break;
        }
        assert(length <= transferred - offset);
        const uint8_t *value = bytes + offset;
        if (kind == 0x10) send_bytes(read_connect(value, length), 4);
        else if (kind == 0x82) {
            assert(length >= 5 && read_text(value + 2, length - 2, command_topic) == length - 3u);
            assert(value[length - 1] == 1);
            ++subscribes;
            send_ack(0x90, value, 1);
        } else if ((kind & 0xf0u) == 0x30u) read_publish(kind, value, length);
        else if (kind == 0x40) {
            assert(length == 2);
            ++commands_acked;
        } else {
            static const uint8_t pong[] = {0xd0, 0};
            assert(kind == 0xc0 && length == 0);
            ++pings;
            send_bytes(pong, sizeof pong);
        }
        offset += length;
    }
    return ERR_OK;
}

static void broker_error(void *unused, err_t err)
{
    (void)unused;
    (void)err;
    stream = NULL;
}

static err_t accept_connection(void *unused, struct tcp_pcb *pcb, err_t err)
{
    (void)unused;
    assert(err == ERR_OK && !stream);
    stream = pcb;
    tcp_nagle_disable(pcb);
    tcp_recv(pcb, broker_receive);
    tcp_err(pcb, broker_error);
    return ERR_OK;
}

static void answer_dns(void *unused, struct udp_pcb *server, struct pbuf *query,
                       const ip_addr_t *client, u16_t port)
{
    (void)unused;
    static const uint8_t question[] = {6, 'b', 'r', 'o', 'k', 'e', 'r', 4, 't', 'e', 's', 't',
                                       0, 0, 1, 0, 1};
    static const uint8_t a_record[] = {0xc0, 12, 0, 1, 0, 1, 0, 0, 1, 0, 0, 4, 192, 0, 2, 11};
    enum { DNS_HEADER = 12, QUERY_SIZE = DNS_HEADER + sizeof question };
    uint8_t bytes[QUERY_SIZE + sizeof a_record];
    assert(query->tot_len == QUERY_SIZE);
    assert(pbuf_copy_partial(query, bytes, QUERY_SIZE, 0) == QUERY_SIZE);
    pbuf_free(query);
    assert(!memcmp(bytes + DNS_HEADER, question, sizeof question));
    bytes[2] = 0x81;
    bytes[3] = 0x80;
    bytes[7] = 1;
    memcpy(bytes + QUERY_SIZE, a_record, sizeof a_record);
    struct pbuf *answer = pbuf_alloc(PBUF_TRANSPORT, sizeof bytes, PBUF_RAM);
    assert(answer && pbuf_take(answer, bytes, sizeof bytes) == ERR_OK);
    assert(udp_sendto(server, answer, client, port) == ERR_OK);
    pbuf_free(answer);
    ++dns_requests;
}

static void publish_command(const char *topic, const char *payload, size_t length,
                            bool retained, bool split)
{
    static unsigned packet_id;
    size_t topic_length = strlen(topic), remaining = 4 + topic_length + length;
    uint8_t packet[384], *out = packet;
    assert(remaining + 4 <= sizeof packet);
    *out++ = retained ? 0x33 : 0x32;
    if (remaining > 127) *out++ = (uint8_t)((remaining & 127u) | 128u);
    *out++ = (uint8_t)(remaining > 127 ? remaining >> 7 : remaining);
    *out++ = 0;
    *out++ = (uint8_t)topic_length;
    memcpy(out, topic, topic_length);
    out += topic_length;
    ++packet_id;
    *out++ = 0;
    *out++ = (uint8_t)packet_id;
    memcpy(out, payload, length);
    if (split) {
        send_bytes(packet, (uint16_t)(out - packet + 1));
        pump();
        char partial[NX_MQTT_COMMAND_MAX + 1];
        assert(!nx_mqtt_take(partial));
        send_bytes(out + 1, (uint16_t)(length - 1));
    } else send_bytes(packet, (uint16_t)(out - packet + length));
    pump();
}

int main(void)
{
    const struct nx_lwip_time time = {millis, random_value, NULL};
    assert(nx_lwip_start(&time));
    for (int i = BROKER; i >= RADIO; --i) {
        const uint8_t mac[] = {2, 0, 0, 0, 0, (uint8_t)(10 + i)};
        const struct nx_lwip_ipv4 ip = {{192, 0, 2, (uint8_t)(10 + i)}, {255, 255, 255, 0}, {0}};
        assert(nx_lwip_attach(&peers[i], mac, &ip, send_frame, &peers[i]));
        nx_lwip_link(&peers[i], 1);
    }
    netif_set_default(&peers[RADIO].netif);
    struct tcp_pcb *listener = tcp_new_ip_type(IPADDR_TYPE_V4);
    assert(listener && tcp_bind(listener, netif_ip_addr4(&peers[BROKER].netif), BROKER_PORT) == ERR_OK);
    tcp_bind_netif(listener, &peers[BROKER].netif);
    listener = tcp_listen(listener);
    assert(listener);
    tcp_accept(listener, accept_connection);
    struct udp_pcb *dns_server = udp_new();
    assert(dns_server && udp_bind(dns_server, netif_ip_addr4(&peers[BROKER].netif), 53) == ERR_OK);
    udp_bind_netif(dns_server, &peers[BROKER].netif);
    udp_recv(dns_server, answer_dns, NULL);
    dns_setserver(0, netif_ip_addr4(&peers[BROKER].netif));

    nx_mqtt_init(peers[RADIO].mac);
    assert(!strcmp(nx_mqtt_device_id(), "02000000000a"));
    assert(!strcmp(nx_mqtt_base_topic(), "opennoxon/02000000000a"));
    step(20);
    assert(nx_mqtt_status() == NX_MQTT_DISABLED && connects == 0);
    config.enabled = 1;
    wait_for(NX_MQTT_AUTH_FAILED);
    assert(connects == 1 && subscribes == 0);
    memcpy(config.password, "good", 5);
    memcpy(config.host, "broker.test", sizeof("broker.test"));
    wait_for(NX_MQTT_ONLINE);
    assert(dns_requests == 1 && connects == 2 && subscribes == 1 && online == 1);

    char command[NX_MQTT_COMMAND_MAX + 1];
    publish_command(command_topic, body, strlen(body), true, false);
    assert(!nx_mqtt_take(command));
    publish_command("unknown/topic", body, strlen(body), false, false);
    assert(!nx_mqtt_take(command));
    char longest[NX_MQTT_COMMAND_MAX + 1];
    memset(longest, 'A', sizeof longest);
    publish_command(command_topic, longest, sizeof longest, false, false);
    assert(!nx_mqtt_take(command));
    publish_command(command_topic, longest, NX_MQTT_COMMAND_MAX, false, true);
    assert(nx_mqtt_take(command) == NX_MQTT_COMMAND_MAX &&
           !memcmp(command, longest, NX_MQTT_COMMAND_MAX) && !command[NX_MQTT_COMMAND_MAX]);
    publish_command(command_topic, body, strlen(body), false, false);
    assert(nx_mqtt_take(command) == strlen(body) && !strcmp(command, body));
    assert(!nx_mqtt_take(command) && commands_acked == 5);
    assert(nx_mqtt_publish(NX_MQTT_STATE, "{}", 2));
    assert(nx_mqtt_publish(NX_MQTT_RESULT, "{}", 2));
    for (unsigned i = 0; i < 340; ++i) step(100);
    assert(states == 1 && results == 1 && pings >= 1 && nx_mqtt_status() == NX_MQTT_ONLINE);

    /* A broker-side restart disconnects without changing radio settings. */
    tcp_abort(stream);
    pump();
    wait_for(NX_MQTT_UNREACHABLE);
    step(100);
    assert(connects == 2);
    wait_for(NX_MQTT_ONLINE);
    assert(connects == 3 && subscribes == 2 && online == 2);

    ++network_mode;
    step(20);
    wait_for(NX_MQTT_ONLINE);
    assert(connects == 4 && subscribes == 3 && online == 3);

    radio_ip = "192.0.2.12";
    struct nx_lwip_ipv4 new_ip = {{192, 0, 2, 12}, {255, 255, 255, 0}, {0}};
    nx_lwip_set_ipv4(&peers[RADIO], &new_ip);
    step(20);
    wait_for(NX_MQTT_ONLINE);
    assert(connects == 5 && subscribes == 4 && online == 4);
    assert(!strcmp(nx_mqtt_device_id(), "02000000000a"));

    config.enabled = 0;
    step(20);
    assert(nx_mqtt_status() == NX_MQTT_DISABLED && offline == 1 && !stream);

    /* A full-length path must fit subscriptions, the Last Will and the
     * discovery ring. Changing only discovery must keep the session. */
    memset(config.base_topic, 'a', sizeof config.base_topic - 1);
    snprintf(command_topic, sizeof command_topic, "%s/set", config.base_topic);
    snprintf(availability_topic, sizeof availability_topic, "%s/availability", config.base_topic);
    snprintf(state_topic, sizeof state_topic, "%s/state", config.base_topic);
    config.enabled = config.discovery = 1;
    wait_for(NX_MQTT_ONLINE);
    assert(connects == 6 && subscribes == 5 && online == 5);
    for (unsigned i = 0; i < 250 && discovered != NX_HA_ENTITIES; ++i) step(20);
    assert(discovered == NX_HA_ENTITIES);
    assert(!strcmp(nx_mqtt_base_topic(), config.base_topic));
    publish_command("opennoxon/02000000000a/set", body, strlen(body), false, false);
    assert(!nx_mqtt_take(command));
    publish_command(command_topic, body, strlen(body), false, false);
    assert(nx_mqtt_take(command) == strlen(body) && !strcmp(command, body));
    config.discovery = 0;
    for (unsigned i = 0; i < 250 && removed != NX_HA_ENTITIES; ++i) step(20);
    assert(removed == NX_HA_ENTITIES && nx_mqtt_status() == NX_MQTT_ONLINE && connects == 6);
    puts("openNoxon lwIP MQTT: auth, DNS, retained filter, fragmented commands, QoS, availability, keep-alive, reconnect and Home Assistant discovery on a custom topic path passed");
    return 0;
}
