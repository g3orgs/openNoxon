#ifndef OPENNOXON_STANDALONE_BOARD_KEYS_H
#define OPENNOXON_STANDALONE_BOARD_KEYS_H

#include <stdbool.h>
#include "../app/device.h"

void nx_keys_init(void);
/* Sample the IR pin from long-running operations in the main thread. */
void nx_keys_sample(void);
/* Advance the front-panel scan and return one input event, if available. */
bool nx_keys_poll(int *code, enum nx_press *type);

#endif
