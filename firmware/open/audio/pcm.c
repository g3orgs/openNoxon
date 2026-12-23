#include "pcm.h"
#ifdef NX_BOARD_AUDIO
#include "../standalone/board.h"
#endif

enum { MIN_DB = -60, MAX_DB = -15, START_DB = -35, UNITY_Q15 = 32768 };
enum { INDEX_MASK = NX_PCM_CAPACITY - 1, COPY_FRAMES = 64 };
_Static_assert(!(NX_PCM_CAPACITY & INDEX_MASK), "ring capacity must be a power of two");

/* round(32768 * 10^(dB/20)), indexed by dB from -60 to -15. */
static const uint16_t gain_q15[] = {
       33,   37,   41,   46,   52,   58,   65,   73,   82,   92,
      104,  116,  130,  146,  164,  184,  207,  232,  260,  292,
      328,  368,  413,  463,  519,  583,  654,  734,  823,  924,
     1036, 1163, 1305, 1464, 1642, 1843, 2068, 2320, 2603, 2920,
     3277, 3677, 4125, 4629, 5193, 5827
};
_Static_assert(sizeof gain_q15 / sizeof gain_q15[0] == MAX_DB - MIN_DB + 1,
               "gain table must cover the entire range");

static void discard(struct nx_pcm *pcm)
{
    pcm->read_position = 0;
    pcm->queued = 0;
    if (++pcm->generation == 0) ++pcm->generation;
}

void nx_pcm_init(struct nx_pcm *pcm)
{
    pcm->generation = 0;
    pcm->underrun_frames = 0;
    pcm->underrun_events = 0;
    pcm->sample_rate = 0;
    pcm->read_position = 0;
    pcm->queued = 0;
    pcm->gain_q15 = gain_q15[START_DB - MIN_DB];
}

uint32_t nx_pcm_begin(struct nx_pcm *pcm, unsigned sample_rate, unsigned bits, unsigned channels)
{
    if (bits != NX_PCM_BITS || channels != NX_PCM_CHANNELS ||
        (sample_rate != 32000 && sample_rate != 44100 && sample_rate != 48000)) return 0;
    discard(pcm);
    pcm->sample_rate = sample_rate;
    return pcm->generation;
}

uint32_t nx_pcm_flush(struct nx_pcm *pcm)
{
    if (!pcm->sample_rate) return 0;
    discard(pcm);
    return pcm->generation;
}

void nx_pcm_stop(struct nx_pcm *pcm)
{
    discard(pcm);
    pcm->sample_rate = 0;
}

int nx_pcm_set_volume(struct nx_pcm *pcm, int db, int mute)
{
    if (db < MIN_DB || db > MAX_DB || (mute != 0 && mute != 1)) return 0;
    pcm->gain_q15 = mute ? 0 : gain_q15[db - MIN_DB];
    return 1;
}

static int active(const struct nx_pcm *pcm, uint32_t token)
{
    return pcm->sample_rate && token == pcm->generation;
}

unsigned nx_pcm_write(struct nx_pcm *pcm, uint32_t token, const int16_t *input, unsigned frames)
{
    if (!input || !active(pcm, token)) return 0;
    unsigned free_frames = NX_PCM_CAPACITY - pcm->queued;
    if (frames > free_frames) frames = free_frames;
    unsigned position = (pcm->read_position + pcm->queued) & INDEX_MASK;
    for (unsigned copied = 0; copied < frames;) {
        unsigned count = frames - copied;
        if (count > NX_PCM_CAPACITY - position) count = NX_PCM_CAPACITY - position;
#ifdef NX_BOARD_AUDIO
        if (count > COPY_FRAMES) count = COPY_FRAMES;
        nx_board_service();
#endif
        for (unsigned i = 0; i < count; ++i) {
            pcm->samples[position + i][0] = *input++;
            pcm->samples[position + i][1] = *input++;
        }
        copied += count;
        position = (position + count) & INDEX_MASK;
    }
    pcm->queued += frames;
    return frames;
}

static int16_t attenuate(int32_t sample, unsigned gain)
{
    /* Scale using magnitude to round both signs alike. Since gain <=
     * 5827, the multiplication fits signed 32 bits for every int16_t. */
    uint32_t magnitude = (uint32_t)(sample < 0 ? -sample : sample);
    int32_t result = (int32_t)((magnitude * gain + UNITY_Q15 / 2) >> 15);
    return (int16_t)(sample < 0 ? -result : result);
}

static void increment(uint32_t *counter, uint32_t amount)
{
    *counter = amount > UINT32_MAX - *counter ? UINT32_MAX : *counter + amount;
}

static unsigned render(struct nx_pcm *pcm, uint32_t token, int16_t *output,
                       unsigned frames, int use_gain)
{
    if (!output || frames > NX_PCM_CAPACITY) return 0;
    unsigned ready = 0;
    if (active(pcm, token)) {
        ready = frames < pcm->queued ? frames : pcm->queued;
        if (ready != frames) {
            increment(&pcm->underrun_frames, frames - ready);
            increment(&pcm->underrun_events, 1);
        }
        unsigned position = pcm->read_position;
        for (unsigned copied = 0; copied < ready;) {
            unsigned count = ready - copied;
            if (count > NX_PCM_CAPACITY - position) count = NX_PCM_CAPACITY - position;
#ifdef NX_BOARD_AUDIO
            if (count > COPY_FRAMES) count = COPY_FRAMES;
            nx_board_service();
#endif
            for (unsigned i = 0; i < count; ++i) {
                int16_t left = pcm->samples[position + i][0];
                int16_t right = pcm->samples[position + i][1];
                *output++ = use_gain ? attenuate(left, pcm->gain_q15) : left;
                *output++ = use_gain ? attenuate(right, pcm->gain_q15) : right;
            }
            copied += count;
            position = (position + count) & INDEX_MASK;
        }
        pcm->read_position = position;
        pcm->queued -= ready;
    }
    for (unsigned i = ready; i < frames; ++i) {
        *output++ = 0;
        *output++ = 0;
    }
    return ready;
}

unsigned nx_pcm_render(struct nx_pcm *pcm, uint32_t token, int16_t *output, unsigned frames)
{
    return render(pcm, token, output, frames, 1);
}

unsigned nx_pcm_render_raw(struct nx_pcm *pcm, uint32_t token, int16_t *output, unsigned frames)
{
    return render(pcm, token, output, frames, 0);
}
