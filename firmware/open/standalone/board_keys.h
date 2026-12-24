#ifndef OPENNOXON_STANDALONE_BOARD_KEYS_H
#define OPENNOXON_STANDALONE_BOARD_KEYS_H

#include <stdbool.h>
#include "../app/device.h"

void nx_keys_init(void);
/* Sample the IR pin from long-running operations in the main thread. */
void nx_keys_sample(void);
/* Advance the front-panel scan and return one input event, if available. */
bool nx_keys_poll(int *code, enum nx_press *type);

#ifdef NX_BOARD_IR_DIAG
enum nx_keys_ir_phase {
    NX_KEYS_IR_OTHER, NX_KEYS_IR_OPUS, NX_KEYS_IR_WLAN, NX_KEYS_IR_TLS,
    NX_KEYS_IR_WLAN_RX, NX_KEYS_IR_WLAN_FRAME, NX_KEYS_IR_WLAN_TX, NX_KEYS_IR_PHASES
};

/* Change the running phase and return the previous one for nested callers. */
enum nx_keys_ir_phase nx_keys_ir_phase_set(enum nx_keys_ir_phase phase);
void nx_keys_ir_diag_reset(void);
void nx_keys_ir_diag_report(void);
#endif

#endif
