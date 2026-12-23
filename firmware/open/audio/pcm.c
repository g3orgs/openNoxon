#include "pcm.h"
#ifdef NX_BOARD_AUDIO
#include "../standalone/board.h"
#endif

enum { MIN_DB = -60, MAX_DB = -15, START_DB = -35, UNITY_Q15 = 32768 };
enum { INDEX_MASK = NX_PCM_CAPACITY - 1, COPY_FRAMES = 64 };
enum { LOW, HIGH, SHELVES };
enum { DRY, BASS, TREBLE, MIXES };
enum { MIX_FRAC = 12, MIX_SCALE = 1 << MIX_FRAC, STATE_FRAC = 8, STATE_SCALE = 1 << STATE_FRAC };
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

/* The shelf deltas are round(32768 * (10^(dB/20) - 1)), from -6 to +6 dB. */
static const int16_t shelf_delta[] = {
    -16345, -14341, -12093, -9570, -6739, -3563, 0, 3998, 8484, 13518, 19166, 25503, 32613
};
_Static_assert(sizeof shelf_delta / sizeof shelf_delta[0] == NX_PCM_TONE_MAX_DB - NX_PCM_TONE_MIN_DB + 1,
               "shelf table must cover the entire range");

static unsigned abs_q15(int32_t value)
{
    return (unsigned)(value < 0 ? -value : value);
}

static void tone_target(struct nx_pcm_tone *tone)
{
    int32_t bass = shelf_delta[tone->bass_db - NX_PCM_TONE_MIN_DB];
    int32_t treble = shelf_delta[tone->treble_db - NX_PCM_TONE_MIN_DB];
    int32_t trim = UNITY_Q15;
    if (bass || treble) {
        /* Bound the output for any signed 16-bit input. The first tap is
         * shared by the dry signal and both shelves. The rest of each pole
         * is a geometric series. Leave 16 Q15 units for fixed-point rounding. */
        int32_t dry_high = UNITY_Q15 - tone->pole[HIGH];
        int32_t first = UNITY_Q15 + (bass * tone->pole[LOW]) / UNITY_Q15
                                  + (treble * dry_high) / UNITY_Q15;
        uint32_t tail = abs_q15(bass) * (unsigned)(UNITY_Q15 - tone->pole[LOW])
                      + abs_q15(treble) * (unsigned)dry_high;
        unsigned peak = abs_q15(first) + ((tail + UNITY_Q15 - 1) >> 15);
        if (peak < UNITY_Q15) peak = UNITY_Q15;
        trim = (int32_t)(((unsigned)(UNITY_Q15 - 16) * UNITY_Q15) / peak);
    }
    tone->target[DRY] = trim * MIX_SCALE;
    tone->target[BASS] = ((bass * trim) / UNITY_Q15) * MIX_SCALE;
    tone->target[TREBLE] = ((treble * trim) / UNITY_Q15) * MIX_SCALE;
}

static void tone_begin(struct nx_pcm *pcm)
{
    /* Bilinear one-pole crossovers at 180 Hz and 4 kHz. Each coefficient is
     * round(32768 * tan(pi * f / fs) / (1 + tan(pi * f / fs))). */
    static const int16_t poles[3][SHELVES] = {{569, 9598}, {415, 7424}, {382, 6925}};
    unsigned rate = pcm->sample_rate == 32000 ? 0u : (pcm->sample_rate == 44100 ? 1u : 2u);
    struct nx_pcm_tone *tone = &pcm->tone;
    for (unsigned i = 0; i < SHELVES; ++i) tone->pole[i] = poles[rate][i];
    tone_target(tone);
    for (unsigned i = 0; i < MIXES; ++i) tone->mix[i] = tone->target[i];
    tone->primed = false;
    tone->ramp_left = 0;
}

int nx_pcm_set_tone(struct nx_pcm *pcm, int bass_db, int treble_db)
{
    if (bass_db < NX_PCM_TONE_MIN_DB || bass_db > NX_PCM_TONE_MAX_DB ||
        treble_db < NX_PCM_TONE_MIN_DB || treble_db > NX_PCM_TONE_MAX_DB) return 0;
    struct nx_pcm_tone *tone = &pcm->tone;
    if (tone->bass_db == bass_db && tone->treble_db == treble_db) return 1;
    tone->bass_db = bass_db;
    tone->treble_db = treble_db;
    if (pcm->sample_rate) {
        tone_target(tone);
        tone->ramp_left = pcm->sample_rate / 50u;
        /* Ramp the headroom and both shelf gains together. Convex mixing
         * keeps the peak bound during retuning as well as at the endpoints. */
        for (unsigned i = 0; i < MIXES; ++i)
            tone->step[i] = (tone->target[i] - tone->mix[i]) / (int32_t)tone->ramp_left;
    }
    return 1;
}

static int32_t lowpass(int32_t sample, int32_t *state, int32_t pole)
{
    int32_t move = (int32_t)(((int64_t)(sample - *state) * pole) >> 15);
    int32_t filtered = *state + move;
    *state = filtered + move;
    return filtered;
}

static void tone_write(struct nx_pcm_tone *tone, const int16_t input[NX_PCM_CHANNELS],
                       int16_t output[NX_PCM_CHANNELS])
{
    if (tone->ramp_left) {
        --tone->ramp_left;
        for (unsigned i = 0; i < MIXES; ++i)
            tone->mix[i] = tone->ramp_left ? tone->mix[i] + tone->step[i] : tone->target[i];
    }
    int32_t dry = tone->mix[DRY] >> MIX_FRAC;
    int32_t bass = tone->mix[BASS] >> MIX_FRAC;
    int32_t treble = tone->mix[TREBLE] >> MIX_FRAC;
    for (unsigned channel = 0; channel < NX_PCM_CHANNELS; ++channel) {
        int32_t sample = (int32_t)input[channel] * STATE_SCALE;
        if (!tone->primed) tone->history[LOW][channel] = tone->history[HIGH][channel] = sample;
        int32_t low = lowpass(sample, &tone->history[LOW][channel], tone->pole[LOW]);
        int32_t high = sample - lowpass(sample, &tone->history[HIGH][channel], tone->pole[HIGH]);
        int64_t mixed = (int64_t)dry * sample + (int64_t)bass * low + (int64_t)treble * high;
        enum { SHIFT = STATE_FRAC + 15 };
        int32_t value = (int32_t)((mixed + (1 << (SHIFT - 1))) >> SHIFT);
        output[channel] = value > INT16_MAX ? INT16_MAX : (value < INT16_MIN ? INT16_MIN : (int16_t)value);
    }
    tone->primed = true;
}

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
    pcm->tone = (struct nx_pcm_tone){0};
}

uint32_t nx_pcm_begin(struct nx_pcm *pcm, unsigned sample_rate, unsigned bits, unsigned channels)
{
    if (bits != NX_PCM_BITS || channels != NX_PCM_CHANNELS ||
        (sample_rate != 32000 && sample_rate != 44100 && sample_rate != 48000)) return 0;
    discard(pcm);
    pcm->sample_rate = sample_rate;
    tone_begin(pcm);
    return pcm->generation;
}

uint32_t nx_pcm_flush(struct nx_pcm *pcm)
{
    if (!pcm->sample_rate) return 0;
    discard(pcm);
    tone_begin(pcm);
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
        struct nx_pcm_tone *tone = &pcm->tone;
        if (tone->ramp_left || tone->bass_db || tone->treble_db) {
            for (unsigned i = 0; i < count; ++i) {
                tone_write(tone, input, pcm->samples[position + i]);
                input += NX_PCM_CHANNELS;
            }
        } else {
            tone->primed = false;
            for (unsigned i = 0; i < count; ++i) {
                pcm->samples[position + i][0] = *input++;
                pcm->samples[position + i][1] = *input++;
            }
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
