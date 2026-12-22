#ifndef OPENNOXON_WEB_API_H
#define OPENNOXON_WEB_API_H

#include <stddef.h>

enum nx_web_result {
    NX_WEB_BAD_SETTINGS = -1,
    NX_WEB_BAD_REQUEST = 0,
    NX_WEB_OK = 1
};

/* Only an atomic station import may exceed the ordinary command limit. */
enum { NX_WEB_REQUEST_LIMIT = 2048, NX_WEB_IMPORT_LIMIT = 8192, NX_WEB_STATE_LIMIT = 12288 };

/* Return a UTF-8 JSON object without passwords, or zero on insufficient
 * space. The caller supplies the HTTP transport and access controls. */
size_t nx_web_state(char *output, size_t capacity);
size_t nx_web_device_state(char *output, size_t capacity);

/* Call from the device event loop after checking HTTP origin and authorization.
 * A successful request queues a network change through the normal UI actions. */
enum nx_web_result nx_web_configure(const char *body, size_t size);
/* Validate before replying, then apply after the response has arrived. */
enum nx_web_result nx_web_device_network(const char *body, size_t size, int apply);
enum nx_web_result nx_web_control(const char *body, size_t size);
void nx_web_set_device_storage(int available, int seeds_wlan);
enum nx_web_wlan_state {
    NX_WEB_WLAN_IDLE, NX_WEB_WLAN_CONNECTING, NX_WEB_WLAN_DHCP,
    NX_WEB_WLAN_CONNECTED, NX_WEB_WLAN_FAILED, NX_WEB_WLAN_STORAGE_FAILED
};
void nx_web_set_wlan_state(enum nx_web_wlan_state state);
enum nx_web_mqtt_state {
    NX_WEB_MQTT_OFF, NX_WEB_MQTT_WAITING, NX_WEB_MQTT_CONNECTING,
    NX_WEB_MQTT_CONNECTED, NX_WEB_MQTT_UNREACHABLE, NX_WEB_MQTT_AUTH_FAILED
};
/* Register a stable device ID of up to 32 ASCII letters, digits, '-' or '_'.
 * Pass NULL to hide MQTT on builds without the client. */
void nx_web_set_mqtt_available(const char *device_id);
void nx_web_set_mqtt_state(enum nx_web_mqtt_state state);
/* Consume the one-time browser seed after the acknowledged request. */
int nx_web_take_wlan_seed(unsigned char *output, size_t size);

#endif
