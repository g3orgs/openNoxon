#ifndef OPENNOXON_BOARD_SETTINGS_H
#define OPENNOXON_BOARD_SETTINGS_H

#include "../settings/store.h"

/* The radio can continue with volatile settings if the NOR probe refuses.
 * The owner runs these from the main loop, outside TCP callbacks. */
bool nx_board_settings_init(void);
enum nx_store_result nx_board_settings_load(void *bytes, size_t capacity, size_t *size);
enum nx_store_result nx_board_settings_save(const void *bytes, size_t size);

#endif
