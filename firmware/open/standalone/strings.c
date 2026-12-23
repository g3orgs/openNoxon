#include <stddef.h>
#include <string.h>

size_t strlen(const char *text)
{
    const char *end = text;
    while (*end) ++end;
    return (size_t)(end - text);
}

int strncmp(const char *a, const char *b, size_t count)
{
    for (; count; --count, ++a, ++b) {
        if (*a != *b || !*a) return (unsigned char)*a - (unsigned char)*b;
    }
    return 0;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

void __aeabi_memcpy(void *destination, const void *source, size_t count)
{
    memcpy(destination, source, count);
}

void __aeabi_memcpy4(void *destination, const void *source, size_t count)
{
    memcpy(destination, source, count);
}

void __aeabi_memcpy8(void *destination, const void *source, size_t count)
{
    memcpy(destination, source, count);
}

void __aeabi_memclr(void *destination, size_t count)
{
    memset(destination, 0, count);
}

void __aeabi_memclr4(void *destination, size_t count)
{
    memset(destination, 0, count);
}

void __aeabi_memclr8(void *destination, size_t count)
{
    memset(destination, 0, count);
}
