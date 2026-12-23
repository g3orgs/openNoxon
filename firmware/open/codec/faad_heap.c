#include "faad_heap.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Includes the SBR QMF banks and state for two decoded channels. */
enum { NX_FAAD_HEAP_BYTES = 144 * 1024 };

union block {
    struct {
        size_t units;
        bool used;
    } info;
    max_align_t alignment;
};

static union block arena[NX_FAAD_HEAP_BYTES / sizeof(union block)];

/* Sizes include the header and are measured in aligned arena blocks. */
static union block *const end = arena + sizeof arena / sizeof arena[0];

void nx_faad_heap_reset(void)
{
    arena[0].info.units = (size_t)(end - arena);
    arena[0].info.used = false;
}

void *nx_faad_alloc(size_t bytes)
{
    if (!bytes || bytes > sizeof arena - sizeof arena[0]) return NULL;
    if (!arena[0].info.units) nx_faad_heap_reset();

    size_t count = 1 + (bytes + sizeof arena[0] - 1) / sizeof arena[0];
    for (union block *block = arena; block < end; block += block->info.units) {
        if (block->info.used || block->info.units < count) continue;
        size_t leftover = block->info.units - count;
        if (leftover > 1) {
            block[count].info.units = leftover;
            block[count].info.used = false;
            block->info.units = count;
        }
        block->info.used = true;
        return block + 1;
    }
    return NULL;
}

void nx_faad_free(void *memory)
{
    if (!memory) return;
    union block *block = (union block *)memory - 1;
    block->info.used = false;

    /* Join adjacent free blocks so switching channel layouts can reuse space. */
    for (block = arena; block < end;) {
        union block *next = block + block->info.units;
        if (!block->info.used && next < end && !next->info.used)
            block->info.units += next->info.units;
        else
            block = next;
    }
}

#ifdef NX_FAAD_BOARD_SERVICE
extern void nx_board_service(void);

typedef uint32_t word __attribute__((__may_alias__));
enum { NX_FAAD_MEM_CHUNK = 1024 };

/* FAAD2 initializes large frame structures and copies the stereo channel
 * metadata. Keep aligned transfers short between hardware polls. */
void *nx_faad_memset(void *memory, int value, size_t count)
{
    unsigned char *out = memory;
    unsigned char byte = (unsigned char)value;
    uint32_t pattern = (uint32_t)byte * UINT32_C(0x01010101);

    while (count && ((uintptr_t)out & (sizeof(word) - 1))) {
        *out++ = byte;
        --count;
    }
    while (count >= sizeof(word)) {
        size_t bytes = count < NX_FAAD_MEM_CHUNK ? count : NX_FAAD_MEM_CHUNK;
        size_t words = bytes / sizeof(word);
        word *aligned = (word *)out;
        for (size_t i = 0; i < words; ++i) aligned[i] = pattern;
        out += words * sizeof(word);
        count -= words * sizeof(word);
        if (count >= sizeof(word)) nx_board_service();
    }
    for (size_t i = 0; i < count; ++i) out[i] = byte;
    return memory;
}

void *nx_faad_memcpy(void *restrict destination, const void *restrict source, size_t count)
{
    unsigned char *out = destination;
    const unsigned char *in = source;
    const uintptr_t mask = sizeof(word) - 1;

    if (!(((uintptr_t)out ^ (uintptr_t)in) & mask)) {
        while (count && ((uintptr_t)out & mask)) {
            *out++ = *in++;
            --count;
        }
        while (count >= sizeof(word)) {
            size_t bytes = count < NX_FAAD_MEM_CHUNK ? count : NX_FAAD_MEM_CHUNK;
            size_t words = bytes / sizeof(word);
            word *aligned_out = (word *)out;
            const word *aligned_in = (const word *)in;
            for (size_t i = 0; i < words; ++i) aligned_out[i] = aligned_in[i];
            out += words * sizeof(word);
            in += words * sizeof(word);
            count -= words * sizeof(word);
            if (count >= sizeof(word)) nx_board_service();
        }
    }
    while (count) {
        size_t bytes = count < NX_FAAD_MEM_CHUNK ? count : NX_FAAD_MEM_CHUNK;
        for (size_t i = 0; i < bytes; ++i) out[i] = in[i];
        out += bytes;
        in += bytes;
        count -= bytes;
        if (count) nx_board_service();
    }
    return destination;
}
#endif
