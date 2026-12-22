#ifndef OPENNOXON_MQTT_CLIENT_H
#define OPENNOXON_MQTT_CLIENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct nx_mqtt_config;

enum nx_mqtt_status {
    NX_MQTT_DISABLED,
    NX_MQTT_WAIT_NETWORK,
    NX_MQTT_CONNECTING,
    NX_MQTT_ONLINE,
    NX_MQTT_UNREACHABLE,
    NX_MQTT_AUTH_FAILED
};

enum nx_mqtt_topic { NX_MQTT_STATE, NX_MQTT_RESULT };
enum { NX_MQTT_COMMAND_MAX = 256, NX_MQTT_PUBLISH_MAX = 384 };

/* Run from the same NO_SYS event loop as nx_net_run. The ID is derived
 * from the device's permanent MAC, independently of the active link. */
void nx_mqtt_init(const uint8_t mac[6]);
void nx_mqtt_poll(const struct nx_mqtt_config *config, const char *local_ip,
                  unsigned mode, uint32_t now);
enum nx_mqtt_status nx_mqtt_status(void);
const char *nx_mqtt_device_id(void);
const char *nx_mqtt_base_topic(void);

/* Pull one complete command. Receivers must use the returned byte count. */
size_t nx_mqtt_take(char command[NX_MQTT_COMMAND_MAX + 1]);
/* A true result means queued by lwIP. A full ring or disconnect returns
 * false, leaving retry/coalescing policy with the application. */
bool nx_mqtt_publish(enum nx_mqtt_topic topic, const char *payload, size_t length);

#endif
