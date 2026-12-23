#ifndef OPENNOXON_MP3_BUFFER_H
#define OPENNOXON_MP3_BUFFER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Keep the existing startup threshold while allowing a faster server burst
 * to build a reserve for longer WiFi receive pauses at 192 kbit/s. */
enum { NX_MP3_BUFFER_CAPACITY = 384 * 1024 };

struct nx_mp3_buffer {
    uint8_t bytes[NX_MP3_BUFFER_CAPACITY];
    unsigned head, size, target;
    bool eof, primed;
};

static inline void nx_mp3_buffer_reset(struct nx_mp3_buffer *buffer, unsigned target_bytes)
{
    buffer->head = 0;
    buffer->size = 0;
    buffer->target = target_bytes > NX_MP3_BUFFER_CAPACITY ? NX_MP3_BUFFER_CAPACITY : target_bytes;
    buffer->eof = false;
    buffer->primed = false;
}

/* Copy as many bytes as fit. The caller retains any unaccepted bytes. */
static inline size_t nx_mp3_buffer_push(struct nx_mp3_buffer *buffer, const uint8_t *data, size_t size)
{
    size_t room = NX_MP3_BUFFER_CAPACITY - buffer->size;
    if (size > room) size = room;
    if (!size || buffer->eof) return 0;

    unsigned tail = (buffer->head + buffer->size) % NX_MP3_BUFFER_CAPACITY;
    size_t first = NX_MP3_BUFFER_CAPACITY - tail;
    if (first > size) first = size;
    memcpy(buffer->bytes + tail, data, first);
    if (size > first) memcpy(buffer->bytes, data + first, size - first);
    buffer->size += (unsigned)size;
    return size;
}

/* Return a contiguous readable span. EOF permits a short file to start.
 * Priming applies once per stream, including when the ring later runs dry. */
static inline size_t nx_mp3_buffer_peek(struct nx_mp3_buffer *buffer, const uint8_t **data)
{
    *data = NULL;
    if (!buffer->primed) {
        if (buffer->size < buffer->target && !buffer->eof) return 0;
        buffer->primed = true;
    }
    if (!buffer->size) return 0;

    *data = buffer->bytes + buffer->head;
    unsigned contiguous = NX_MP3_BUFFER_CAPACITY - buffer->head;
    return buffer->size < contiguous ? buffer->size : contiguous;
}

static inline void nx_mp3_buffer_consume(struct nx_mp3_buffer *buffer, size_t size)
{
    if (size > buffer->size) size = buffer->size;
    buffer->head = (buffer->head + (unsigned)size) % NX_MP3_BUFFER_CAPACITY;
    buffer->size -= (unsigned)size;
}

#endif
