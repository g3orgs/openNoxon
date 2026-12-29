#include "device.h"

static void clear_secret(uint8_t *bytes, unsigned size) {
    volatile uint8_t *out = bytes;
    for (unsigned i = 0; i < size; ++i) out[i] = 0;
}

int nx_device_init(struct nx_device *device, const struct nx_ports *ports) {
    if (!device || !ports || !ports->display || !ports->network ||
        !ports->play || !ports->stop || !ports->volume || !ports->backlight ||
        !ports->load_settings || !ports->save_settings || !ports->maintenance)
        return 0;
    device->ports = ports;
    device->redraw = 1;
    device->save_pending = 0;
    device->save_revision = 0;
    nx_init();
    uint8_t data[NX_SNAPSHOT_BYTES];
    int size = ports->load_settings(ports->context, data);
    if (size > 0 && (unsigned)size <= sizeof data)
        nx_config_restore(data, (unsigned)size);
    clear_secret(data, sizeof data);
    return 1;
}

void nx_device_key(int code, enum nx_press type) {
    switch (type) {
    case NX_PRESS: nx_key(code); break;
    case NX_HOLD: nx_key_long(code); break;
    case NX_RELEASE: nx_key_up(code); break;
    }
}

void nx_device_net(unsigned request, int state, const char *address) {
    nx_network_result_for(request, state, address);
}

void nx_device_player(unsigned request, int state) {
    nx_player_result_for(request, state);
}

static void redraw(struct nx_device *device) {
    const char *lines[NX_ROWS];
    unsigned changed = device->redraw;
    nx_local_lines(lines);
    for (unsigned row = 0; row < NX_ROWS; ++row) {
        const char *next = lines[row];
        char *previous = device->display[row];
        for (unsigned col = 0; col <= NX_COLUMNS; ++col) {
            if (device->redraw || next[col] != previous[col]) {
                previous[col] = next[col];
                changed = 1;
            }
        }
        lines[row] = previous;
    }
    device->redraw = 0;
    if (changed) device->ports->display(device->ports->context, lines);
}

int nx_device_step(struct nx_device *device) {
    const struct nx_ports *ports = device->ports;
    void *context = ports->context;
    for (unsigned i = 0; i < 16; ++i) {
        int action = nx_poll();
        unsigned request = nx_action_id();
        switch (action) {
        case NX_NONE:
            redraw(device);
            return 1;
        case NX_OPEN_STREAM: ports->play(context, request, nx_action_url()); break;
        case NX_OPEN_TONE:
            if (ports->play_tone) ports->play_tone(context, request);
            else nx_device_player(request, NX_OUTPUT_ERROR);
            break;
        case NX_STOP_STREAM: ports->stop(context, request); break;
        case NX_SET_VOLUME: ports->volume(context, nx_volume(), nx_muted()); break;
        case NX_SET_TONE: if (ports->tone) ports->tone(context, nx_bass(), nx_treble()); break;
        case NX_SET_BRIGHTNESS: ports->backlight(context, (unsigned)nx_action_value()); break;
        case NX_APPLY_NETWORK: ports->network(context, request); break;
        case NX_SAVE:
            device->save_pending = 1;
            ++device->save_revision;
            break;
        case NX_OPEN_UPDATE: ports->maintenance(context, nx_current_ip()); break;
        case NX_SCAN_WLAN:
            if (ports->scan_wlan) ports->scan_wlan(context, request);
            else nx_wlan_scan_result(request, 0, 0, 0);
            break;
        case NX_SCAN_WLAN_APS:
        case NX_SELECT_WLAN_AP:
            if (ports->wlan_ap) ports->wlan_ap(context, request, action == NX_SELECT_WLAN_AP);
            else nx_wlan_ap_result(request, NX_WLAN_AP_FAILED, 0, 0);
            break;
        }
    }
    redraw(device);
    return 0;
}

int nx_device_save(struct nx_device *device) {
    if (!device->save_pending) return 1;
    uint8_t data[NX_SNAPSHOT_BYTES];
    int size = nx_config_snapshot(data, sizeof data);
    int ok = size > 0 && device->ports->save_settings(device->ports->context, data, (unsigned)size);
    clear_secret(data, sizeof data);
    if (ok) device->save_pending = 0;
    return ok;
}
