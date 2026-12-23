#ifndef NX_FAAD_HEAP_H
#define NX_FAAD_HEAP_H

#include <stddef.h>

/* FAAD2 uses one arena for one decoder. Close it before resetting the arena. */
void nx_faad_heap_reset(void);
void *nx_faad_alloc(size_t bytes);
void nx_faad_free(void *memory);

/* Select SBR before initialization. During playback only disable it. */
void nx_faad_set_sbr(void *decoder, int enabled);

#endif
