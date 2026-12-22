#include "mqtt_control.h"
#include "../ui/noxon_ui.h"

#include <string.h>

enum { MAX_ID = 32, RECENT_COUNT = 8, RESULT_COUNT = 8 };
enum outcome {
    INVALID, EMPTY_PRESET, ACCEPTED, APPLIED, PLAYING, STREAM_ERROR,
    AUDIO_ERROR, CANCELLED
};
static const char *const outcomes[] = {
    "invalid_command", "empty_preset", "accepted", "applied", "playing",
    "stream_error", "audio_error", "cancelled"
};
static struct receipt {
    char id[MAX_ID + 1];
    enum outcome outcome;
} recent[RECENT_COUNT], results[RESULT_COUNT];
static unsigned recent_next, result_read, result_count;
static char pending_id[MAX_ID + 1];
static unsigned pending_request;

struct reader {
    const char *current, *end;
};

struct command {
    char id[MAX_ID + 1];
    enum nx_mqtt_action action;
    int preset, volume, brightness, muted;
};

static void space(struct reader *reader)
{
    while (reader->current != reader->end) {
        char next = *reader->current;
        if (next != ' ' && next != '\r' && next != '\n' && next != '\t') break;
        ++reader->current;
    }
}

static int take(struct reader *reader, char expected)
{
    space(reader);
    if (reader->current == reader->end || *reader->current != expected) return 0;
    ++reader->current;
    return 1;
}

/* All JSON strings in a command are ASCII names or an opaque ID made of
 * letters, figures and ._:- . The protocol never needs escaped text. */
static int identifier(struct reader *reader, char *out, size_t capacity)
{
    if (!take(reader, '"')) return 0;
    size_t size = 0;
    while (reader->current != reader->end) {
        char c = *reader->current++;
        if (c == '"') {
            out[size] = 0;
            return size != 0;
        }
        int alnum = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        if ((!alnum && c != '.' && c != '_' && c != ':' && c != '-') || size == capacity - 1)
            break;
        out[size++] = c;
    }
    out[0] = 0;
    return 0;
}

static int number(struct reader *reader)
{
    space(reader);
    const char *first = reader->current;
    int value = 0;
    while (reader->current != reader->end) {
        char c = *reader->current;
        if (c < '0' || c > '9') break;
        value = value * 10 + c - '0';
        ++reader->current;
        if (value > 100) return -1;
        if (*first == '0') break;
    }
    return reader->current == first ? -1 : value;
}

static int boolean(struct reader *reader)
{
    space(reader);
    size_t available = (size_t)(reader->end - reader->current);
    if (available >= 4 && memcmp(reader->current, "true", 4) == 0) {
        reader->current += 4;
        return 1;
    }
    if (available >= 5 && memcmp(reader->current, "false", 5) == 0) {
        reader->current += 5;
        return 0;
    }
    return -1;
}

static int parse(struct command *command, const char *payload, size_t size)
{
    enum { ID, ACTION, PRESET, VOLUME, BRIGHTNESS, MUTED, FIELDS };
    static const char *const fields[] = {"id", "action", "preset", "volume", "brightness", "muted"};
    struct reader reader = {payload, payload + size};
    unsigned seen = 0;
    if (!take(&reader, '{')) return 0;
    do {
        char key[11];
        if (!identifier(&reader, key, sizeof key) || !take(&reader, ':')) return 0;
        unsigned field = 0;
        while (field < FIELDS && strcmp(key, fields[field])) ++field;
        if (field == FIELDS || (seen & (1u << field))) return 0;
        seen |= 1u << field;
        switch (field) {
        case ID:
            if (!identifier(&reader, command->id, sizeof command->id)) return 0;
            break;
        case ACTION: {
            char action[5];
            if (!identifier(&reader, action, sizeof action)) return 0;
            if (strcmp(action, "play") == 0) command->action = NX_MQTT_PLAY;
            else if (strcmp(action, "stop") == 0) command->action = NX_MQTT_STOP;
            else if (strcmp(action, "set") == 0) command->action = NX_MQTT_SET;
            else return 0;
            break;
        }
        case PRESET:
            command->preset = number(&reader);
            if (command->preset < 1 || command->preset > NX_PRESET_COUNT) return 0;
            break;
        case VOLUME:
            command->volume = number(&reader);
            if (command->volume < 0) return 0;
            break;
        case BRIGHTNESS:
            command->brightness = number(&reader);
            if (command->brightness < 0) return 0;
            break;
        case MUTED:
            command->muted = boolean(&reader);
            if (command->muted < 0) return 0;
            break;
        }
    } while (take(&reader, ','));
    if (!take(&reader, '}')) return 0;
    space(&reader);
    if (reader.current != reader.end || !(seen & (1u << ACTION))) return 0;
    if (command->action == NX_MQTT_PLAY) return command->preset > 0;
    return command->preset == -1 && (command->action != NX_MQTT_SET ||
        (seen & ((1u << VOLUME) | (1u << BRIGHTNESS) | (1u << MUTED))));
}

static struct receipt *find_recent(const char *id)
{
    for (unsigned i = 0; i < RECENT_COUNT; ++i)
        if (recent[i].id[0] && strcmp(id, recent[i].id) == 0) return &recent[i];
    return NULL;
}

static void notify(const char *id, enum outcome outcome)
{
    /* Leave room for the current play request to reach a terminal result.
     * If publishing stalls, the newest results replace the oldest. */
    if (result_count == RESULT_COUNT) {
        result_read = (result_read + 1) % RESULT_COUNT;
        --result_count;
    }
    struct receipt *entry = &results[(result_read + result_count++) % RESULT_COUNT];
    memcpy(entry->id, id, strlen(id) + 1);
    entry->outcome = outcome;
}

static void remember(const char *id, enum outcome outcome)
{
    struct receipt *entry = find_recent(id);
    if (!entry) {
        if (pending_id[0] && !strcmp(recent[recent_next].id, pending_id))
            recent_next = (recent_next + 1) % RECENT_COUNT;
        entry = &recent[recent_next];
        recent_next = (recent_next + 1) % RECENT_COUNT;
        memcpy(entry->id, id, strlen(id) + 1);
    }
    entry->outcome = outcome;
    notify(id, outcome);
}

void nx_mqtt_app_reset(void)
{
    memset(recent, 0, sizeof recent);
    recent_next = result_read = result_count = pending_request = 0;
    pending_id[0] = 0;
}

int nx_mqtt_app_receive(const char *payload, size_t size)
{
    struct command command = {.preset = -1, .volume = -1, .brightness = -1, .muted = -1};
    if (!payload || !size || size > NX_MQTT_PAYLOAD_MAX || !parse(&command, payload, size)) {
        notify(command.id, INVALID);
        return 0;
    }
    struct receipt *duplicate = command.id[0] ? find_recent(command.id) : NULL;
    if (duplicate) {
        notify(command.id, duplicate->outcome);
        return 0;
    }
    enum nx_mqtt_control_result status = nx_mqtt_control(command.action, command.preset,
        command.volume, command.brightness, command.muted);
    if (status != NX_MQTT_OK) {
        remember(command.id, status == NX_MQTT_EMPTY_PRESET ? EMPTY_PRESET : INVALID);
        return 0;
    }
    /* Home Assistant's configured controls send absolute values without an
     * ID. They use the same validated actions without correlated results. */
    if (!command.id[0]) return 1;
    if (command.action == NX_MQTT_PLAY) {
        if (pending_id[0]) {
            remember(pending_id, CANCELLED);
            pending_id[0] = 0;
        }
        if (nx_player_status() == NX_PLAYING) remember(command.id, PLAYING);
        else {
            memcpy(pending_id, command.id, strlen(command.id) + 1);
            pending_request = nx_player_request();
            remember(command.id, ACCEPTED);
        }
    } else remember(command.id, APPLIED);
    return 1;
}

void nx_mqtt_app_tick(void)
{
    if (!pending_id[0]) return;
    enum outcome outcome = CANCELLED;
    if (nx_player_request() == pending_request) {
        switch (nx_player_status()) {
        case NX_OPENING: return;
        case NX_PLAYING: outcome = PLAYING; break;
        case NX_PLAY_ERROR: outcome = STREAM_ERROR; break;
        case NX_OUTPUT_ERROR: outcome = AUDIO_ERROR; break;
        }
    }
    remember(pending_id, outcome);
    pending_id[0] = 0;
}

struct writer {
    char *start, *current, *end;
    int failed;
};

static void byte(struct writer *writer, char value)
{
    if (writer->current == writer->end) writer->failed = 1;
    else *writer->current++ = value;
}

static void text(struct writer *writer, const char *value)
{
    while (*value) byte(writer, *value++);
}

static void quote(struct writer *writer, const char *value)
{
    byte(writer, '"');
    while (*value) {
        if (*value == '"' || *value == '\\') byte(writer, '\\');
        byte(writer, *value++);
    }
    byte(writer, '"');
}

static void percent(struct writer *writer, unsigned value)
{
    if (value >= 100) byte(writer, '1');
    if (value >= 10) byte(writer, (char)('0' + value / 10 % 10));
    byte(writer, (char)('0' + value % 10));
}

static size_t finish(struct writer *writer)
{
    *writer->current = 0;
    return writer->failed ? 0 : (size_t)(writer->current - writer->start);
}

size_t nx_mqtt_app_result(char *output, size_t capacity)
{
    if (!result_count || !output || !capacity) return 0;
    const struct receipt *receipt = &results[result_read];
    struct writer writer = {output, output, output + capacity - 1, 0};
    text(&writer, "{\"id\":");
    if (receipt->id[0]) quote(&writer, receipt->id);
    else text(&writer, "null");
    text(&writer, ",\"status\":");
    quote(&writer, outcomes[receipt->outcome]);
    byte(&writer, '}');
    return finish(&writer);
}

void nx_mqtt_app_result_sent(void)
{
    if (result_count) {
        result_read = (result_read + 1) % RESULT_COUNT;
        --result_count;
    }
}

size_t nx_mqtt_app_state(char *output, size_t capacity)
{
    if (!output || !capacity) return 0;
    static const char *const states[] = {"stopped", "opening", "playing", "stream_error", "audio_error"};
    int player = nx_player_status();
    int station = nx_active_station();
    struct writer writer = {output, output, output + capacity - 1, 0};
    text(&writer, "{\"player\":");
    quote(&writer, states[player >= NX_STOPPED && player <= NX_OUTPUT_ERROR ? player : NX_STOPPED]);
    text(&writer, ",\"station\":");
    if (station >= 0) quote(&writer, nx_station_name(station));
    else text(&writer, "null");
    text(&writer, ",\"volume\":");
    percent(&writer, nx_volume_percent());
    text(&writer, ",\"brightness\":");
    percent(&writer, (unsigned)nx_brightness());
    text(&writer, nx_muted() ? ",\"muted\":true}" : ",\"muted\":false}");
    return finish(&writer);
}
