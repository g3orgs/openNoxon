#ifndef OPENNOXON_STANDALONE_AV_PORT_H
#define OPENNOXON_STANDALONE_AV_PORT_H

#include <stdbool.h>
#include <stdint.h>

/* Collect before emitting UART text or disabling the interface. */
struct nx_av_snapshot {
    uint32_t control, sync, ts_error, fill, gpio, counter;
};
struct nx_av_snapshot nx_av_snapshot(void);

/* Prepare the NOXON iRadio Main V1.4 I2S output with the DAC muted.
 * The board profile supports 44100 Hz. Feed the PTU before unmuting. */
bool nx_av_init(unsigned rate);
enum { NX_AV_PORT_OEM_OPEN_LOOP = 18, NX_AV_PORT_OEM_CSP };
bool nx_av_port_profile(unsigned id);
enum { NX_AV_I2S_FORMATS = 10 };
bool nx_av_port_format(unsigned id);
enum { NX_AV_WS_DELAYS = 10 };
bool nx_av_word_strobe_delay(unsigned id);
bool nx_av_digital_sync(void);
/* Only for the muted producer check, followed by a full AV stop. */
bool nx_av_hold_output(void);
/* Resume a deferred port with the first DMA packet already queued. */
void nx_av_packet_ready(void);
bool nx_av_release_dac(void);
bool nx_av_synced(void);
void nx_av_report(void);
void nx_av_mute(bool muted);
void nx_av_stop(void);

#endif
