#include <stddef.h>
#include <stdint.h>
#include <string.h>

extern void nx_board_service(void);

#ifdef NX_OPUS_SILK_SERVICE
#include <stdbool.h>

static bool silk_service_enabled = true;

void nx_opus_silk_service_enable(bool enabled)
{
    silk_service_enabled = enabled;
}

void nx_opus_silk_service(void)
{
    if (silk_service_enabled) nx_board_service();
}
#endif

typedef uint32_t word __attribute__((__may_alias__));
enum { CHUNK = 1024, WORD_MASK = sizeof(word) - 1 };

void *nx_opus_memset(void *memory, int value, size_t count)
{
    unsigned char *out = memory;
    unsigned char byte = (unsigned char)value;
    uint32_t fill = (uint32_t)byte * UINT32_C(0x01010101);
    while (count && ((uintptr_t)out & WORD_MASK)) {
        *out++ = byte;
        --count;
    }
    while (count >= sizeof(word)) {
        size_t bytes = count < CHUNK ? count : CHUNK;
        size_t words = bytes / sizeof(word);
        word *aligned = (word *)out;
        for (size_t i = 0; i < words; ++i) aligned[i] = fill;
        out += words * sizeof(word);
        count -= words * sizeof(word);
        if (count >= sizeof(word)) nx_board_service();
    }
    for (size_t i = 0; i < count; ++i) out[i] = byte;
    return memory;
}

/* CELT shifts a large window by one packet. Copy aligned words forward when
 * space permits. For an overlapping backward move, start at the tail. */
void *nx_opus_memmove(void *destination, const void *source, size_t count)
{
    unsigned char *out = destination;
    const unsigned char *in = source;
    uintptr_t to = (uintptr_t)out, from = (uintptr_t)in;
    if (to > from && to - from < count) {
        while (count) {
            size_t bytes = count < CHUNK ? count : CHUNK;
            count -= bytes;
            memmove(out + count, in + count, bytes);
            if (count) nx_board_service();
        }
        return destination;
    }
    if (!((to ^ from) & WORD_MASK)) {
        while (count && ((uintptr_t)out & WORD_MASK)) {
            *out++ = *in++;
            --count;
        }
        while (count >= sizeof(word)) {
            size_t bytes = count < CHUNK ? count : CHUNK;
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
        size_t bytes = count < CHUNK ? count : CHUNK;
        for (size_t i = 0; i < bytes; ++i) out[i] = in[i];
        out += bytes;
        in += bytes;
        count -= bytes;
        if (count) nx_board_service();
    }
    return destination;
}

void *nx_opus_memcpy(void *restrict destination, const void *restrict source, size_t count)
{
    return nx_opus_memmove(destination, source, count);
}
