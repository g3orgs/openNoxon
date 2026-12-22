#include "pipeline.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    static uint8_t input[32 * 1024];
    static struct nx_audio audio;
    size_t size = fread(input, 1, sizeof input, stdin);
    assert(size && size < sizeof input && feof(stdin));
    struct nx_audio *self = &audio;
    nx_audio_init(self);
    uint32_t abandoned = nx_audio_open(self);
    assert(nx_audio_push(self, abandoned, input, 10) == 10);
    nx_audio_stop(self);
    uint32_t token = nx_audio_open(self);
    assert(token && token != abandoned && !nx_audio_push(self, abandoned, input, size));
    nx_audio_eof(self, abandoned);
    assert(nx_audio_volume(self, -20, argc > 1 && strcmp(argv[1], "mute") == 0));

    const size_t chunks[] = {1, 7, 377, 1019, 107, 12, 309};
    size_t at = 0, emitted = 0;
    int16_t block[256 * 2];
    for (unsigned attempt = 0; attempt < 1000 && self->status != NX_AUDIO_ENDED; ++attempt) {
        size_t expected = chunks[attempt % (sizeof chunks / sizeof chunks[0])];
        if (expected > size - at) expected = size - at;
        at += nx_audio_push(self, token, input + at, expected);
        if (at == size) nx_audio_eof(self, token);
        nx_audio_pump(self, token);
        assert(self->status != NX_AUDIO_ERROR);
        if (self->output.queued >= 256 || self->decoder_ended) {
            unsigned next = self->output.queued < 256 ? self->output.queued : 256;
            unsigned ready = nx_audio_pull(self, token, block, next);
            assert(next == ready);
            for (unsigned i = 0; i < ready * 2; ++i) {
                unsigned sample = (uint16_t)block[i];
                assert(putchar((int)(sample & 0xff)) != EOF);
                assert(putchar((int)(sample >> 8)) != EOF);
            }
            emitted += ready;
        }
    }
    assert(emitted >= 1152 && self->status == NX_AUDIO_ENDED);
    nx_audio_stop(self);
    for (unsigned i = 0; i < sizeof block / sizeof block[0]; ++i) block[i] = -1;
    assert(!nx_audio_pull(self, token, block, 256));
    for (unsigned i = 0; i < sizeof block / sizeof block[0]; ++i) assert(!block[i]);
}
