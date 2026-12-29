#ifndef OPENNOXON_DEVICE_H
#define OPENNOXON_DEVICE_H

#include <stdint.h>
#include "../ui/noxon_ui.h"

/* Hardware callback contract. Commands run in the event loop, not in an ISR.
 * The network/audio drivers later report the same request ID to the app. */
struct nx_ports {
    void *context;
    void (*display)(void *context, const char *const *rows);
    void (*backlight)(void *context, unsigned percent);
    void (*network)(void *context, unsigned request);
    void (*play)(void *context, unsigned request, const char *url);
    void (*stop)(void *context, unsigned request);
    void (*volume)(void *context, int db, int mute);
    /* Load returns the actual record size or zero when no record was read. */
    int (*load_settings)(void *context, uint8_t data[NX_SNAPSHOT_BYTES]);
    int (*save_settings)(void *context, const uint8_t data[NX_SNAPSHOT_BYTES], unsigned size);
    void (*maintenance)(void *context, const char *address);
    /* Optional. Start the scan and complete it with nx_wlan_scan_result. */
    void (*scan_wlan)(void *context, unsigned request);
    /* Optional. Play the local wake tone and report playback with this request ID. */
    void (*play_tone)(void *context, unsigned request);
    void (*tone)(void *context, int bass, int treble);
    /* Optional. Scan or switch access points within the active WLAN. */
    void (*wlan_ap)(void *context, unsigned request, int select);
};

enum nx_press { NX_PRESS, NX_HOLD, NX_RELEASE };

struct nx_device {
    const struct nx_ports *ports;
    unsigned redraw;
    unsigned save_pending;
    unsigned save_revision;
    char display[NX_ROWS][NX_COLUMNS + 1];
};

/* One radio instance shares the UI's single event loop. Ports outlive device. */
int nx_device_init(struct nx_device *device, const struct nx_ports *ports);
void nx_device_key(int code, enum nx_press type);
void nx_device_net(unsigned request, int state, const char *address);
void nx_device_player(unsigned request, int state);
/* Dispatch commands and changed LCD lines, returning 0 if work remains after
 * the limit. Commit pending settings with a separate debounced call. */
int nx_device_step(struct nx_device *device);
int nx_device_save(struct nx_device *device);

#endif
