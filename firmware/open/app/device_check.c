#include "device.h"
#include <stdbool.h>

struct backend {
    uint8_t settings[NX_SNAPSHOT_BYTES];
    unsigned display_count, brightness, network_id, play_id, stop_id, maintenance_count;
    int db, mute, saved, fail_save;
};

static int same(const char *a, const char *b) {
    for (; *a && *a == *b; ++a, ++b) {}
    return *a == *b;
}

static void display(void *context, const char *const *rows) {
    struct backend *b = context;
    if (rows[0][NX_COLUMNS] == 0) ++b->display_count;
}

static void backlight(void *context, unsigned value) {
    ((struct backend *)context)->brightness = value;
}

static void network(void *context, unsigned request) {
    ((struct backend *)context)->network_id = request;
}

static void play(void *context, unsigned request, const char *url) {
    if (same(url, "http://ice1.somafm.com/groovesalad-128-mp3"))
        ((struct backend *)context)->play_id = request;
}

static void stop(void *context, unsigned request) {
    ((struct backend *)context)->stop_id = request;
}

static void volume(void *context, int db, int mute) {
    struct backend *b = context;
    b->db = db;
    b->mute = mute;
}

static int load(void *context, uint8_t data[NX_SNAPSHOT_BYTES]) {
    struct backend *b = context;
    if (!b->saved) return 0;
    for (unsigned i = 0; i < NX_SNAPSHOT_BYTES; ++i) data[i] = b->settings[i];
    return b->saved;
}

static int save(void *context, const uint8_t data[NX_SNAPSHOT_BYTES], unsigned size) {
    struct backend *b = context;
    if (b->fail_save) return 0;
    for (unsigned i = 0; i < size; ++i) b->settings[i] = data[i];
    b->saved = (int)size;
    return 1;
}

static void maintenance(void *context, const char *address) {
    if (same(address, "192.0.2.1")) ++((struct backend *)context)->maintenance_count;
}

bool nx_device_selftest(void) {
    /* The simulated NOR image is a device fixture, independent of the call stack. */
    static struct backend b;
    for (unsigned i = 0; i < sizeof b; ++i) ((uint8_t *)&b)[i] = 0;
    const struct nx_ports ports = {
        .context = &b, .display = display, .backlight = backlight, .network = network,
        .play = play, .stop = stop, .volume = volume, .load_settings = load,
        .save_settings = save, .maintenance = maintenance,
    };
    struct nx_device device;
    if (!nx_device_init(&device, &ports) || !nx_device_step(&device) ||
        !b.network_id || b.display_count != 1 || b.db != -35 || b.brightness != 60)
        return false;
    if (!nx_device_step(&device) || b.display_count != 1) return false;

    nx_device_net(b.network_id + 1, NX_NET_ERROR, "");
    if (nx_network_status() != NX_NET_CONNECTING) return false;
    nx_device_net(b.network_id, NX_NET_UP, "192.0.2.1");
    nx_device_key(NX_STATIONS_KEY, NX_PRESS);
    nx_device_key(NX_PLAY, NX_PRESS);
    if (!nx_device_step(&device) || !b.play_id || nx_player_status() != NX_OPENING)
        return false;
    nx_device_player(b.play_id, NX_PLAYING);
    if (nx_player_status() != NX_PLAYING) return false;
    nx_device_key(NX_STOP, NX_PRESS);
    if (!nx_device_step(&device) || !b.stop_id || b.stop_id == b.play_id)
        return false;
    nx_device_player(b.play_id, NX_PLAYING);
    if (nx_player_status() != NX_STOPPED) return false;

    nx_device_key(NX_VOL_DOWN, NX_PRESS);
    nx_device_key(NX_MUTE, NX_PRESS);
    if (!nx_set_brightness(40) || !nx_device_step(&device) || !device.save_pending ||
        b.saved || b.brightness != 40 || b.db != -36 || !b.mute)
        return false;
    b.fail_save = 1;
    if (nx_device_save(&device) || !device.save_pending) return false;
    b.fail_save = 0;
    if (!nx_device_save(&device) || device.save_pending || !b.saved) return false;
    if (!nx_device_init(&device, &ports) || !nx_device_step(&device) ||
        b.brightness != 40 || b.db != -36 || nx_player_status() != NX_STOPPED)
        return false;

    nx_device_net(b.network_id, NX_NET_UP, "192.0.2.1");
    nx_device_key(NX_SETTINGS_KEY, NX_PRESS);
    nx_device_key(NX_DOWN, NX_PRESS);  /* Brightness */
    nx_device_key(NX_DOWN, NX_PRESS);  /* Key test */
    nx_device_key(NX_DOWN, NX_PRESS);  /* Firmware */
    nx_device_key(NX_PLAY, NX_PRESS);
    nx_device_key(NX_PLAY, NX_PRESS);
    return nx_device_step(&device) && b.maintenance_count == 1;
}
