#include "mqtt_discovery.h"

struct text {
    char *cursor, *end;
    int overflow;
};

static void append(struct text *out, const char *s)
{
    while (*s && out->cursor != out->end) *out->cursor++ = *s++;
    out->overflow |= *s != 0;
    *out->cursor = 0;
}

#define BUTTON_ACTION(action) ",\"payload_press\":\"{\\\"action\\\":\\\"" action "\\\"}\""
#define PRESET(number) ",\"payload_press\":\"{\\\"action\\\":\\\"play\\\",\\\"preset\\\":" number "}\""
#define NUMBER(field, step) ",\"stat_t\":\"~/state\",\"val_tpl\":\"{{ value_json." field " }}\"" \
    ",\"command_template\":\"{\\\"action\\\":\\\"set\\\",\\\"" field "\\\":{{ value | int }}}\"" \
    ",\"min\":0,\"max\":100,\"step\":" step ",\"unit_of_measurement\":\"%\""

static const struct entity {
    const char *component, *key, *name, *options;
    int command;
} entities[] = {
    {"sensor", "station", "Station", ",\"stat_t\":\"~/state\","
        "\"val_tpl\":\"{{ value_json.station or '' }}\"", 0},
    {"number", "volume", "Volume", NUMBER("volume", "1"), 1},
    {"number", "brightness", "Display brightness", NUMBER("brightness", "10"), 1},
    {"switch", "muted", "Mute", ",\"stat_t\":\"~/state\","
        "\"val_tpl\":\"{{ 'ON' if value_json.muted else 'OFF' }}\","
        "\"state_on\":\"ON\",\"state_off\":\"OFF\","
        "\"pl_on\":\"{\\\"action\\\":\\\"set\\\",\\\"muted\\\":true}\","
        "\"pl_off\":\"{\\\"action\\\":\\\"set\\\",\\\"muted\\\":false}\"", 1},
    {"button", "preset1", "Preset 1", PRESET("1"), 1},
    {"button", "preset2", "Preset 2", PRESET("2"), 1},
    {"button", "preset3", "Preset 3", PRESET("3"), 1},
    {"button", "preset4", "Preset 4", PRESET("4"), 1},
    {"button", "preset5", "Preset 5", PRESET("5"), 1},
    {"button", "preset6", "Preset 6", PRESET("6"), 1},
    {"button", "preset7", "Preset 7", PRESET("7"), 1},
    {"button", "preset8", "Preset 8", PRESET("8"), 1},
    {"button", "preset9", "Preset 9", PRESET("9"), 1},
    {"button", "stop", "Stop", BUTTON_ACTION("stop"), 1},
};

_Static_assert(sizeof entities / sizeof entities[0] == NX_HA_ENTITIES,
               "Keep the discovery entity count in sync");

size_t nx_mqtt_discovery(unsigned index, const char *device_id, const char *base,
                        char topic[NX_HA_TOPIC_BYTES], char payload[NX_HA_PAYLOAD_BYTES])
{
    if (index >= NX_HA_ENTITIES || !device_id || !base || !topic || !payload) return 0;
    const struct entity *entity = &entities[index];
    struct text route = {topic, topic + NX_HA_TOPIC_BYTES - 1, 0};
    append(&route, "homeassistant/");
    append(&route, entity->component);
    append(&route, "/opennoxon_");
    append(&route, device_id);
    append(&route, "_");
    append(&route, entity->key);
    append(&route, "/config");

    struct text config = {payload, payload + NX_HA_PAYLOAD_BYTES - 1, 0};
    append(&config, "{\"~\":\"");
    append(&config, base);
    append(&config, "\",\"name\":\"");
    append(&config, entity->name);
    append(&config, "\",\"uniq_id\":\"opennoxon_");
    append(&config, device_id);
    append(&config, "_");
    append(&config, entity->key);
    append(&config, "\",\"avty_t\":\"~/availability\",\"dev\":{\"ids\":[\"opennoxon_");
    append(&config, device_id);
    append(&config, "\"],\"name\":\"openNoxon\",\"mdl\":\"NOXON 90elf\"}");
    if (entity->command) append(&config, ",\"cmd_t\":\"~/set\",\"ret\":false,\"qos\":1");
    append(&config, entity->options);
    append(&config, "}");
    return route.overflow || config.overflow ? 0u : (size_t)(config.cursor - payload);
}
