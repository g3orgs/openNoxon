#ifndef OPENNOXON_MQTT_CONTROL_H
#define OPENNOXON_MQTT_CONTROL_H

#include <stddef.h>

enum { NX_MQTT_PAYLOAD_MAX = 256, NX_MQTT_STATE_BYTES = 192, NX_MQTT_RESULT_BYTES = 96 };

/* All calls run in the radio's main loop. Receive returns 1 after changing
 * the UI. Keep the oldest result queued until the transport accepts it. */
void nx_mqtt_app_reset(void);
int nx_mqtt_app_receive(const char *payload, size_t size);
void nx_mqtt_app_tick(void);
size_t nx_mqtt_app_result(char *output, size_t capacity);
void nx_mqtt_app_result_sent(void);
size_t nx_mqtt_app_state(char *output, size_t capacity);

#endif
