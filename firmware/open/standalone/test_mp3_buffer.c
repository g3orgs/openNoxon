#include "mp3_buffer.h"
#include <assert.h>
#include <limits.h>

static struct nx_mp3_buffer buffer;
static uint8_t source[NX_MP3_BUFFER_CAPACITY + 32];

static void check_span(const uint8_t *expected, size_t size)
{
    const uint8_t *data = source;
    assert(nx_mp3_buffer_peek(&buffer, &data) == size);
    if (size) assert(data && !memcmp(data, expected, size));
    else assert(!data);
}

static void check_priming(void)
{
    static const unsigned targets[] = {0, 32 * 1024, 64 * 1024, 96 * 1024};
    for (unsigned i = 0; i < sizeof targets / sizeof *targets; ++i) {
        unsigned target = targets[i];
        nx_mp3_buffer_reset(&buffer, target);
        assert(!buffer.size && !buffer.primed && !buffer.eof);
        if (target) {
            assert(nx_mp3_buffer_push(&buffer, source, target - 1) == target - 1);
            check_span(NULL, 0);
            assert(!buffer.primed);
        }
        unsigned before = buffer.size;
        assert(nx_mp3_buffer_push(&buffer, source + before, 1) == 1);
        check_span(source, before + 1);
        assert(buffer.primed);
        nx_mp3_buffer_consume(&buffer, before + 1);
        check_span(NULL, 0);
        assert(nx_mp3_buffer_push(&buffer, source, 1) == 1);
        check_span(source, 1);
    }
}

static void check_wrap_and_full(void)
{
    nx_mp3_buffer_reset(&buffer, UINT_MAX);
    assert(nx_mp3_buffer_push(&buffer, source, sizeof source) == NX_MP3_BUFFER_CAPACITY);
    assert(!nx_mp3_buffer_push(&buffer, source, 1));
    check_span(source, NX_MP3_BUFFER_CAPACITY);
    nx_mp3_buffer_consume(&buffer, NX_MP3_BUFFER_CAPACITY - 8);
    /* A push reuses space at the front while older bytes remain at the end. */
    assert(nx_mp3_buffer_push(&buffer, source + 24, 28) == 28);
    check_span(source + NX_MP3_BUFFER_CAPACITY - 8, 8);
    nx_mp3_buffer_consume(&buffer, 5);
    check_span(source + NX_MP3_BUFFER_CAPACITY - 3, 3);
    nx_mp3_buffer_consume(&buffer, 3);
    check_span(source + 24, 28);
    nx_mp3_buffer_consume(&buffer, SIZE_MAX);
    check_span(NULL, 0);
    assert(!nx_mp3_buffer_push(&buffer, NULL, 0));

    /* Place the write cursor near the end and split a single write. */
    nx_mp3_buffer_reset(&buffer, 0);
    assert(nx_mp3_buffer_push(&buffer, source, NX_MP3_BUFFER_CAPACITY - 4) == NX_MP3_BUFFER_CAPACITY - 4);
    nx_mp3_buffer_consume(&buffer, NX_MP3_BUFFER_CAPACITY - 4);
    assert(nx_mp3_buffer_push(&buffer, source + 32, 12) == 12);
    check_span(source + 32, 4);
    nx_mp3_buffer_consume(&buffer, 4);
    check_span(source + 36, 8);
}

static void check_short_file(void)
{
    nx_mp3_buffer_reset(&buffer, 64 * 1024);
    assert(nx_mp3_buffer_push(&buffer, source, 19) == 19);
    check_span(NULL, 0);
    buffer.eof = true;
    assert(!nx_mp3_buffer_push(&buffer, source, 1));
    check_span(source, 19);
    nx_mp3_buffer_consume(&buffer, 7);
    check_span(source + 7, 12);
    nx_mp3_buffer_consume(&buffer, 12);
    check_span(NULL, 0);
    assert(buffer.eof && buffer.primed);
    nx_mp3_buffer_reset(&buffer, 0);
    assert(!buffer.size && !buffer.eof && !buffer.primed);
    check_span(NULL, 0);
}

int main(void)
{
    uint32_t pattern = UINT32_C(0xa6c8c0f1);
    for (size_t i = 0; i < sizeof source; ++i) {
        pattern = pattern * UINT32_C(1664525) + UINT32_C(1013904223);
        source[i] = (uint8_t)(pattern >> 24);
    }
    check_priming();
    check_wrap_and_full();
    check_short_file();
    return 0;
}
