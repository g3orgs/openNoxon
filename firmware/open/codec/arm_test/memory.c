#include "string.h"
#include <stdint.h>

void *memcpy(void *restrict dst, const void *restrict src, size_t count)
{
    unsigned char *out = dst;
    const unsigned char *in = src;
    for (size_t i = 0; i < count; ++i)
        out[i] = in[i];
    return dst;
}

void *memmove(void *dst, const void *src, size_t count)
{
    unsigned char *out = dst;
    const unsigned char *in = src;
    if ((uintptr_t)dst > (uintptr_t)src && (uintptr_t)dst - (uintptr_t)src < count) {
        while (count) {
            --count;
            out[count] = in[count];
        }
    } else {
        for (size_t i = 0; i < count; ++i)
            out[i] = in[i];
    }
    return dst;
}

void *memset(void *dst, int byte, size_t count)
{
    unsigned char *out = dst;
    for (size_t i = 0; i < count; ++i)
        out[i] = (unsigned char)byte;
    return dst;
}

int memcmp(const void *first, const void *second, size_t count)
{
    const unsigned char *a = first;
    const unsigned char *b = second;
    for (size_t i = 0; i < count; ++i) {
        if (a[i] != b[i])
            return (int)a[i] - (int)b[i];
    }
    return 0;
}
