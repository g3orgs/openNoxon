#include "mqtt_client.h"
#include "../app/mqtt_discovery.h"
#include "../ui/noxon_ui.h"

#include "lwip/apps/mqtt.h"
#include "lwip/apps/mqtt_priv.h"
#include "lwip/dns.h"
#include "lwip/ip4_addr.h"
#include "lwip/netif.h"
#include <string.h>

enum {
    RETRY_MIN_MS = 2000, RETRY_AUTH_MS = 30000, RETRY_MAX_MS = 60000,
    CONNECT_TIMEOUT_MS = 12000, KEEP_ALIVE_SECONDS = 30,
    COMMAND_SLOTS = 2,
    TOPIC_BYTES = NX_MQTT_BASE_BYTES + sizeof("/availability") - 1,
    TOPIC_AVAILABILITY = 2, TOPIC_COMMAND = 3
};

/* CONNECT carries the longest configured username and password along with
 * the Last Will. Leave room for maximum PUBLISH topic, packet ID and header. */
_Static_assert(MQTT_OUTPUT_RINGBUF_SIZE > TOPIC_BYTES + NX_MQTT_PUBLISH_MAX + 8,
               "MQTT output ring must fit a full status message");
_Static_assert(MQTT_OUTPUT_RINGBUF_SIZE > NX_HA_TOPIC_BYTES + NX_HA_PAYLOAD_BYTES + 8,
               "MQTT output ring must fit Home Assistant discovery");
_Static_assert(MQTT_VAR_HEADER_BUFFER_LEN > TOPIC_BYTES + 8,
               "MQTT receive header must fit command topic");

enum mqtt_phase {
    IDLE, RETRY, RESOLVING, CONNECT_START, CONNECTING, SUBSCRIBE_START,
    SUBSCRIBING, ANNOUNCING, ONLINE, FAILED
};

static struct {
    mqtt_client_t *client;
    struct nx_mqtt_config config;
    ip_addr_t address, broker;
    uint32_t deadline, retry, generation;
    unsigned mode;
    enum mqtt_phase phase;
    enum nx_mqtt_status status;
    char client_id[sizeof("noxon001122334455")];
    char base[NX_MQTT_BASE_BYTES];
    char topics[4][TOPIC_BYTES];
    char commands[COMMAND_SLOTS][NX_MQTT_COMMAND_MAX + 1];
    size_t sizes[COMMAND_SLOTS];
    unsigned command_head, command_count;
    size_t expected, received;
    unsigned discovery_next, discovery_generation;
    bool discovery_pending, discovery_clear;
} mqtt;

static bool elapsed(uint32_t now, uint32_t deadline)
{
    return (int32_t)(now - deadline) >= 0;
}

static void discard_commands(void)
{
    mqtt.command_head = mqtt.command_count = 0;
    mqtt.expected = mqtt.received = 0;
}

static bool reachable(const ip_addr_t *address)
{
    return address && ip4_addr1(address) && ip4_addr1(address) < 224 &&
           !ip_addr_isloopback(address) && !ip_addr_eq(address, &mqtt.address) &&
           (!netif_default || !ip_addr_isbroadcast(address, netif_default));
}

static void incoming_publish(void *arg, const char *topic, u32_t size)
{
    (void)arg;
    mqtt.expected = mqtt.received = 0;
    /* lwIP 2.2.1 stores the PUBLISH control byte at rx_buffer[0] while
     * invoking the callback. Its public API provides topic and size only.
     * Reject messages restored from the broker on a new subscription. */
    if (mqtt.phase == ONLINE && !(mqtt.client->rx_buffer[0] & 1u) &&
        size && size <= NX_MQTT_COMMAND_MAX && mqtt.command_count < COMMAND_SLOTS &&
        !strcmp(topic, mqtt.topics[TOPIC_COMMAND]))
        mqtt.expected = size;
}

static void incoming_data(void *arg, const u8_t *data, u16_t size, u8_t flags)
{
    (void)arg;
    if (!mqtt.expected) return;
    if (size > mqtt.expected - mqtt.received) {
        mqtt.expected = 0;
        return;
    }
    unsigned slot = (mqtt.command_head + mqtt.command_count) % COMMAND_SLOTS;
    if (size) memcpy(mqtt.commands[slot] + mqtt.received, data, size);
    mqtt.received += size;
    if (flags & MQTT_DATA_FLAG_LAST) {
        if (mqtt.received == mqtt.expected) {
            mqtt.commands[slot][mqtt.received] = '\0';
            mqtt.sizes[slot] = mqtt.received;
            ++mqtt.command_count;
        }
        mqtt.expected = 0;
    }
}

static void fail(enum nx_mqtt_status status)
{
    discard_commands();
    mqtt.phase = FAILED;
    mqtt.status = status;
}

static void subscribed(void *arg, err_t error)
{
    (void)arg;
    if (mqtt.phase != SUBSCRIBING) return;
    if (error == ERR_OK) mqtt.phase = ANNOUNCING;
    else fail(error == ERR_ABRT ? NX_MQTT_AUTH_FAILED : NX_MQTT_UNREACHABLE);
}

static void connected(mqtt_client_t *client, void *arg, mqtt_connection_status_t status)
{
    (void)client;
    (void)arg;
    if (status == MQTT_CONNECT_ACCEPTED) {
        mqtt.phase = SUBSCRIBE_START;
    } else {
        bool denied = status == MQTT_CONNECT_REFUSED_USERNAME_PASS ||
                      status == MQTT_CONNECT_REFUSED_NOT_AUTHORIZED_;
        fail(denied ? NX_MQTT_AUTH_FAILED : NX_MQTT_UNREACHABLE);
    }
}

static void resolved(const char *name, const ip_addr_t *address, void *arg)
{
    (void)name;
    if (mqtt.phase != RESOLVING || mqtt.generation != (uint32_t)(uintptr_t)arg) return;
    if (reachable(address)) {
        mqtt.broker = *address;
        mqtt.phase = CONNECT_START;
    } else fail(NX_MQTT_UNREACHABLE);
}

static void disconnect(bool announce)
{
    discard_commands();
    if (!mqtt.client) return;
    if (announce && mqtt.phase == ONLINE)
        (void)mqtt_publish(mqtt.client, mqtt.topics[TOPIC_AVAILABILITY], "offline", 7, 1, 1,
                           NULL, NULL);
    /* The upstream client closes the TCP connection. The broker will also
     * publish our retained Last Will if the link failed before delivery. */
    mqtt_disconnect(mqtt.client);
}

static void retry(uint32_t now)
{
    disconnect(false);
    if (mqtt.status == NX_MQTT_AUTH_FAILED && mqtt.retry < RETRY_AUTH_MS)
        mqtt.retry = RETRY_AUTH_MS;
    mqtt.deadline = now + mqtt.retry;
    mqtt.retry = mqtt.retry < RETRY_MAX_MS / 2 ? mqtt.retry * 2 : RETRY_MAX_MS;
    mqtt.phase = RETRY;
}

static bool profile_changed(const struct nx_mqtt_config *config)
{
    return config->enabled != mqtt.config.enabled ||
        (config->enabled && (config->port != mqtt.config.port ||
        strcmp(config->host, mqtt.config.host) ||
        strcmp(config->username, mqtt.config.username) ||
        strcmp(config->password, mqtt.config.password) ||
        strcmp(config->base_topic, mqtt.config.base_topic)));
}

static void set_topics(const char *base)
{
    static const char *const suffixes[] = {"/state", "/result", "/availability", "/set"};
    if (*base) memcpy(mqtt.base, base, strlen(base) + 1);
    else {
        memcpy(mqtt.base, "opennoxon/", 10);
        memcpy(mqtt.base + 10, mqtt.client_id + 5, 13);
    }
    size_t size = strlen(mqtt.base);
    for (unsigned i = 0; i < sizeof suffixes / sizeof suffixes[0]; ++i) {
        memcpy(mqtt.topics[i], mqtt.base, size);
        memcpy(mqtt.topics[i] + size, suffixes[i], strlen(suffixes[i]) + 1);
    }
}

static void schedule_discovery(void)
{
    ++mqtt.discovery_generation;
    mqtt.discovery_pending = false;
    mqtt.discovery_next = mqtt.config.discovery || mqtt.discovery_clear ? 0 : NX_HA_ENTITIES;
}

static void discovery_ack(void *token, err_t error)
{
    if (mqtt.discovery_generation != (unsigned)(uintptr_t)token) return;
    mqtt.discovery_pending = false;
    if (error == ERR_OK && ++mqtt.discovery_next == NX_HA_ENTITIES)
        mqtt.discovery_clear = false;
}

static void publish_discovery(void)
{
    if (mqtt.discovery_pending || mqtt.discovery_next == NX_HA_ENTITIES) return;
    char topic[NX_HA_TOPIC_BYTES], payload[NX_HA_PAYLOAD_BYTES];
    size_t size = nx_mqtt_discovery(mqtt.discovery_next, mqtt.client_id + 5,
                                    mqtt.base, topic, payload);
    if (!size) return;
    if (mqtt.discovery_clear) size = 0; /* Remove earlier retained configuration. */
    void *token = (void *)(uintptr_t)mqtt.discovery_generation;
    if (mqtt_publish(mqtt.client, topic, payload, (u16_t)size, 1, 1, discovery_ack, token) == ERR_OK)
        mqtt.discovery_pending = true;
}

void nx_mqtt_init(const uint8_t mac[6])
{
    static const char digits[] = "0123456789abcdef";
    memcpy(mqtt.client_id, "noxon", 5);
    for (unsigned i = 0; i < 6; ++i) {
        mqtt.client_id[5 + 2 * i] = digits[mac[i] >> 4];
        mqtt.client_id[6 + 2 * i] = digits[mac[i] & 15u];
    }
    set_topics("");
    mqtt.discovery_next = NX_HA_ENTITIES;
    mqtt.retry = RETRY_MIN_MS;
}

void nx_mqtt_poll(const struct nx_mqtt_config *config, const char *local_ip,
                  unsigned mode, uint32_t now)
{
    if (!mqtt.client_id[0]) return;

    /* Use the actual netif address, so DHCP/link transitions need no extra
     * copy or text parsing. local_ip is the application readiness signal. */
    ip_addr_t address = {0};
    bool ready = local_ip && *local_ip && netif_default && netif_is_up(netif_default) &&
                 netif_is_link_up(netif_default) && !ip_addr_isany(netif_ip_addr4(netif_default));
    if (ready) address = *netif_ip_addr4(netif_default);
    bool changed = profile_changed(config);
    if (changed || !ip_addr_eq(&address, &mqtt.address) || mode != mqtt.mode) {
        disconnect(ready && ip_addr_eq(&address, &mqtt.address) && mode == mqtt.mode);
        if (changed) {
            if (config->enabled) {
                mqtt.discovery_clear = !config->discovery && (mqtt.config.discovery || mqtt.discovery_clear) &&
                    config->port == mqtt.config.port && !strcmp(config->host, mqtt.config.host);
                mqtt.config = *config;
            }
            else {
                mqtt.discovery_clear = false;
                memset(&mqtt.config, 0, sizeof mqtt.config);
                if (mqtt.client) {
                    memset(mqtt.client, 0, sizeof *mqtt.client);
                    mqtt_client_free(mqtt.client);
                    mqtt.client = NULL;
                }
            }
            set_topics(mqtt.config.base_topic);
        }
        mqtt.address = address;
        mqtt.mode = mode;
        mqtt.retry = RETRY_MIN_MS;
        mqtt.phase = IDLE;
    } else if (mqtt.config.enabled && mqtt.config.discovery != config->discovery) {
        mqtt.config.discovery = config->discovery;
        mqtt.discovery_clear = !config->discovery;
        schedule_discovery();
    }
    if (!mqtt.config.enabled || !ready) {
        mqtt.status = mqtt.config.enabled ? NX_MQTT_WAIT_NETWORK : NX_MQTT_DISABLED;
        return;
    }
    if (mqtt.phase == FAILED) retry(now);
    if ((mqtt.phase == RESOLVING || mqtt.phase == CONNECTING ||
         mqtt.phase == SUBSCRIBING || mqtt.phase == ANNOUNCING) && elapsed(now, mqtt.deadline)) {
        fail(NX_MQTT_UNREACHABLE);
        retry(now);
    }
    if (mqtt.phase == IDLE || (mqtt.phase == RETRY && elapsed(now, mqtt.deadline))) {
        mqtt.phase = RESOLVING;
        mqtt.status = NX_MQTT_CONNECTING;
        mqtt.deadline = now + CONNECT_TIMEOUT_MS;
        void *token = (void *)(uintptr_t)++mqtt.generation;
        ip_addr_t broker;
        err_t error = dns_gethostbyname(mqtt.config.host, &broker, resolved, token);
        if (error == ERR_OK) resolved(mqtt.config.host, &broker, token);
        else if (error != ERR_INPROGRESS) fail(NX_MQTT_UNREACHABLE);
    }
    if (mqtt.phase == CONNECT_START) {
        if (!mqtt.client) {
            mqtt.client = mqtt_client_new();
            if (!mqtt.client) { fail(NX_MQTT_UNREACHABLE); return; }
            mqtt_set_inpub_callback(mqtt.client, incoming_publish, incoming_data, NULL);
        }
        struct mqtt_connect_client_info_t info = {
            .client_id = mqtt.client_id,
            .client_user = mqtt.config.username[0] ? mqtt.config.username : NULL,
            .client_pass = mqtt.config.password[0] ? mqtt.config.password : NULL,
            .keep_alive = KEEP_ALIVE_SECONDS,
            .will_topic = mqtt.topics[TOPIC_AVAILABILITY],
            .will_msg = "offline",
            .will_qos = 1,
            .will_retain = 1
        };
        mqtt.phase = CONNECTING;
        mqtt.deadline = now + CONNECT_TIMEOUT_MS;
        if (mqtt_client_connect(mqtt.client, &mqtt.broker, (u16_t)mqtt.config.port,
                                connected, NULL, &info) != ERR_OK)
            fail(NX_MQTT_UNREACHABLE);
    }
    if (mqtt.phase == SUBSCRIBE_START) {
        mqtt.phase = SUBSCRIBING;
        mqtt.deadline = now + CONNECT_TIMEOUT_MS;
        if (mqtt_subscribe(mqtt.client, mqtt.topics[TOPIC_COMMAND], 1, subscribed, NULL) != ERR_OK)
            fail(NX_MQTT_UNREACHABLE);
    }
    if (mqtt.phase == ANNOUNCING &&
        mqtt_publish(mqtt.client, mqtt.topics[TOPIC_AVAILABILITY], "online", 6, 1, 1,
                     NULL, NULL) == ERR_OK) {
        mqtt.phase = ONLINE;
        mqtt.status = NX_MQTT_ONLINE;
        mqtt.retry = RETRY_MIN_MS;
        schedule_discovery();
    }
    if (mqtt.phase == ONLINE) publish_discovery();
}

enum nx_mqtt_status nx_mqtt_status(void) { return mqtt.status; }
const char *nx_mqtt_device_id(void) { return mqtt.client_id + 5; }
const char *nx_mqtt_base_topic(void) { return mqtt.base; }

size_t nx_mqtt_take(char command[NX_MQTT_COMMAND_MAX + 1])
{
    if (!mqtt.command_count || mqtt.phase != ONLINE) return 0;
    unsigned slot = mqtt.command_head;
    size_t size = mqtt.sizes[slot];
    memcpy(command, mqtt.commands[slot], size + 1);
    mqtt.command_head = (slot + 1) % COMMAND_SLOTS;
    --mqtt.command_count;
    return size;
}

bool nx_mqtt_publish(enum nx_mqtt_topic topic, const char *payload, size_t length)
{
    if (mqtt.phase != ONLINE || !payload || length > NX_MQTT_PUBLISH_MAX ||
        (topic != NX_MQTT_STATE && topic != NX_MQTT_RESULT)) return false;
    return mqtt_publish(mqtt.client, mqtt.topics[topic], payload, (u16_t)length, 1,
                        topic == NX_MQTT_STATE, NULL, NULL) == ERR_OK;
}
