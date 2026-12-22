#ifndef OPENNOXON_MQTT_DISCOVERY_H
#define OPENNOXON_MQTT_DISCOVERY_H

#include <stddef.h>

enum { NX_HA_ENTITIES = 14, NX_HA_TOPIC_BYTES = 80, NX_HA_PAYLOAD_BYTES = 512 };

/* The device ID is 12 hex digits and the base is a validated MQTT path.
 * Topic is returned even if the caller only needs to remove a retained
 * discovery message. Returns zero when either buffer is too small. */
size_t nx_mqtt_discovery(unsigned index, const char *device_id, const char *base,
                        char topic[NX_HA_TOPIC_BYTES], char payload[NX_HA_PAYLOAD_BYTES]);

#endif
