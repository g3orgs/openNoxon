#ifndef NOXON_PLATFORM_IR_FRAME_H
#define NOXON_PLATFORM_IR_FRAME_H

#include <stdint.h>

/* Translates a complete NEC word assembled in chronological bit order,
 * least-significant bit first. Returns zero for an unknown frame. */
int nx_ir_key(uint32_t frame);

#endif
