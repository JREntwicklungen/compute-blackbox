// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp.h"
#include "levels.h"

// PALINDROM DLY v3 halfband, RAW attack and stereo sum/difference path.
// Both heads walk one PCM16 ring. No spare window or playback queue.
enum {
    WET_RATE = 24000, MIN_TIME = 240, MAX_TIME = 28800,
    RING = MAX_TIME + 2, ONE = 65536, SPATIAL = 256,
    QUIET_SAMPLES = 3360, QUIET_LEVEL = 12000, ATTACK_LEVEL = 24000
};

typedef struct {
    float even[2], odd[2];
} Halfband;

typedef struct {
    uint32_t controls[2], sync;
    unsigned ready, phase, quiet, peak, raw_first;
    unsigned period, target, recorded, triggered, pitch, capture_step;
    float loudest;
    unsigned focus;
    int start, write, direction, read;
    unsigned position, step, limit, remaining, continuous;
    unsigned spatial_pos, fade_pos, fade_left;
    float feedback, feedback_target, input_first, odd_left, odd_right, dc_in, dc_out;
    Halfband down, up_left, up_right;
    Filter lp[3];
    Poles poles[3];
    LlfxLevels levels;
} Engine;

typedef struct {
    Engine e;
    float spatial[SPATIAL];
    int16_t pcm[RING];
} Schim;

_Static_assert(sizeof(Schim) == 58908, "SCHIM manifest state size");

INLINE float clamp(float x, float lo, float hi)
{
    return __builtin_fminf(__builtin_fmaxf(x, lo), hi);
}

INLINE float follow(float value, float target, float rate)
{
    if (value == target) return target;
    float difference = target - value;
    return __builtin_fabsf(difference) < .00001f ? target : value + rate * difference;
}

INLINE float sine(float phase)
{
    float y = lfo_sin(phase);
    return y + .225f * (y * __builtin_fabsf(y) - y);
}

INLINE float allpass(float x, float *z, float a)
{
    float y = *z + a * x;
    *z = x - a * y;
    return y;
}

// Same two-branch halfband as the NIETZSCHE DLY input. Use both phases
// separately for reconstruction, where the zero-stuffed input needs 2x gain.
INLINE float even(Halfband *h, float x)
{
    x = allpass(x, &h->even[0], .07986637f);
    return allpass(x, &h->even[1], .54532358f);
}

INLINE float odd(Halfband *h, float x)
{
    x = allpass(x, &h->odd[0], .28382924f);
    return allpass(x, &h->odd[1], .83441187f);
}

INLINE unsigned raw_peak(const int32_t *raw, unsigned i)
{
    int32_t l = llfx_raw_input_sample(raw, i, 0);
    int32_t r = llfx_raw_input_sample(raw, i, 1);
    unsigned a = l < 0 ? -l : l, b = r < 0 ? -r : r;
    return a > b ? a : b;
}

INLINE int attack(Engine *e, unsigned peak)
{
    if (e->quiet == QUIET_SAMPLES) {
        if (peak < ATTACK_LEVEL) return 0;
        e->quiet = 0;
        e->peak = peak;
        return 1;
    }
    // A roughly 10 ms peak release bridges cycles of a sustained low note.
    e->peak -= e->peak >> 8;
    if (peak > e->peak) e->peak = peak;
    if (e->peak >= QUIET_LEVEL) e->quiet = 0;
    else if (e->quiet < QUIET_SAMPLES) ++e->quiet;
    return 0;
}

// Fixed sixth-order Butterworth anti-alias filter before storage. Scale
// its cutoff down for accelerated playback, including recirculated audio.
INLINE Poles lowpass(float sn, float cs, float damping)
{
    float a = sn * damping;
    float norm = 1.f / (1.f + a);
    return (Poles){.5f * (1.f - cs) * norm, -2.f * cs * norm, (1.f - a) * norm};
}

static void set_pitch(Engine *e, unsigned pitch)
{
    e->pitch = pitch;
    float rate = exp2_control(((int)pitch - 24) * (1.f / 12.f));
    e->capture_step = (unsigned)(rate * ONE + .5f);
    float phase = (7600.f / WET_RATE) / __builtin_fmaxf(1.f, rate);
    float sn = sine(phase), cs = sine(phase + .25f);
    e->poles[0] = lowpass(sn, cs, .96592583f);
    e->poles[1] = lowpass(sn, cs, .70710678f);
    e->poles[2] = lowpass(sn, cs, .25881905f);
}

INLINE int wrap(int i)
{
    if (i < 0) return i + RING;
    return i >= RING ? i - RING : i;
}

INLINE void fade(Engine *e)
{
    e->fade_pos = e->spatial_pos - 1;
    e->fade_left = 48;
}

static void launch(Engine *e, unsigned reverse)
{
    unsigned length = e->recorded;
    e->recorded = e->triggered = 0;
    e->remaining = e->period = e->target;
    e->position = 0;
    e->step = e->capture_step;
    // Keep at most T output samples plus the interpolation tap.
    // On slow reads centre the crop on the strongest recorded sample.
    // A reverse attack can move from the start to the end of the next
    // window. Always taking the prefix would lose that second repeat.
    unsigned span = length, offset = 0;
    if (e->step < ONE) {
        unsigned needed = (((e->period - 1) * e->step) >> 16) + 2;
        if (needed < span) {
            span = needed;
            if (e->focus > span / 2) offset = e->focus - span / 2;
            if (offset > length - span) offset = length - span;
        }
    }
    e->limit = span << 16;
    e->read = wrap(e->start + e->direction * (int)offset);
    if (reverse) {
        e->read = wrap(e->read + e->direction * ((int)span - 1));
        e->direction = -e->direction;
    }
    // Write immediately beyond the live arc in playback order. At t the
    // writer has wrapped into at most span+t-RING old samples. This is
    // <= floor(t*step/ONE) even at 1/4 speed by the bound on span above.
    // Always interpolate before reusing a sample.
    e->write = e->start = wrap(e->read + e->direction * (int)span);
    unsigned straight = !reverse && e->step == ONE && length == e->period;
    if (!straight || !e->continuous) fade(e);
    e->continuous = straight;
}

INLINE float playback(Schim *s)
{
    Engine *e = &s->e;
    if (!e->remaining) return 0.f;
    unsigned i = e->position >> 16, fraction = e->position & (ONE - 1);
    int at = wrap(e->read + e->direction * (int)i);
    float x = s->pcm[at];
    if (fraction && i + 1 < (e->limit >> 16)) {
        float y = s->pcm[wrap(at + e->direction)];
        x += (fraction * (1.f / ONE)) * (y - x);
    }
    e->position += e->step;
    --e->remaining;
    if (e->position >= e->limit) e->remaining = 0;
    return x * (1.f / 8192.f);
}

INLINE void record(Schim *s, float x, int active)
{
    Engine *e = &s->e;
    x = filter(e->lp, e->poles[0], x, 2.f);
    x = filter(e->lp + 1, e->poles[1], x, 2.f);
    x = filter(e->lp + 2, e->poles[2], x, 2.f);
    x = clamp(x * 8192.f, -32767.f, 32767.f);
    if (e->capture_step < ONE && (!e->recorded || __builtin_fabsf(x) > e->loudest)) {
        e->loudest = __builtin_fabsf(x);
        e->focus = e->recorded;
    }
    if (active) x += x < 0.f ? -.5f : .5f;
    s->pcm[e->write] = (int16_t)x;
    e->write = wrap(e->write + e->direction);
    ++e->recorded;
}

INLINE void stereo(Schim *s, float x, float *l, float *r)
{
    Engine *e = &s->e;
    unsigned pos = e->spatial_pos;
    // Fold back the outgoing edge across a turn or into a silent gap.
    // Use the existing width taps' history, outside the feedback path.
    if (e->fade_left) {
        float t = (48 - e->fade_left--) * (1.f / 48.f);
        float last = s->spatial[e->fade_pos-- & (SPATIAL - 1)];
        x = last + t * t * (3.f - 2.f * t) * (x - last);
    }
    s->spatial[pos] = x;
    e->spatial_pos = (pos + 1) & (SPATIAL - 1);
    float side = .20f * (s->spatial[(pos - 30) & (SPATIAL - 1)] -
                         s->spatial[(pos - 138) & (SPATIAL - 1)]);
    *l = x + side;
    *r = x - side;
}

static void configure(Engine *e, const uint8_t *p, uint32_t sync)
{
    float time = llfx_sync_frames(p, 48.f * llfx_bits(p, 0, 16));
    e->target = (unsigned)(clamp(.5f * time, MIN_TIME, MAX_TIME) + .5f);
    llfx_levels_set(&e->levels, p[6], p[5]);
    e->feedback_target = clamp(p[4], 0.f, 100.f) * .01f;
    if (!e->ready) {
        e->period = e->target;
        e->quiet = QUIET_SAMPLES;
        e->direction = 1;
        e->continuous = 1;
        e->feedback = e->feedback_target;
        e->pitch = 49;
        e->ready = 1;
    }
    e->controls[0] = llfx_clock_word(p, 0);
    e->controls[1] = llfx_clock_word(p, 4);
    e->sync = sync;
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Schim *s = state;
    Engine *e = &s->e;
    if (p[LLFX_RESET] && e->ready) {
        // Invalidate the recording and reader without clearing the long ring.
        volatile unsigned char *bytes = (volatile unsigned char *)e;
        for (unsigned i = 0; i < sizeof(*e); ++i) bytes[i] = 0;
        for (unsigned i = 0; i < SPATIAL; ++i) s->spatial[i] = 0.f;
    }
    uint32_t sync = llfx_clock_word(p, LLFX_SYNC_FRAMES);
    if (!e->ready || e->sync != sync ||
        e->controls[0] != llfx_clock_word(p, 0) || e->controls[1] != llfx_clock_word(p, 4))
        configure(e, p, sync);
    const int32_t *raw = llfx_raw_input(p);
    float feedback = raw ? e->feedback_target : __builtin_fminf(e->feedback_target, .55f);
    unsigned pitch = p[2] > 48 ? 48 : p[2];
    for (unsigned i = 0; i < frames; ++i, pcm += 2) {
        float mid = (float)llfx_mono(pcm) * (1.f / LLFX_FS);
        float l = e->odd_left, r = e->odd_right;
        if (!e->phase) {
            e->input_first = mid;
            e->raw_first = raw ? raw_peak(raw, i) : 0;
        } else {
            unsigned peak = raw ? raw_peak(raw, i) : 0;
            if (e->raw_first > peak) peak = e->raw_first;
            // Keep the playing grain on a new phrase. If attacks come
            // faster than TIME, play the previous attack's short recording
            // now so repeated triggers cannot starve the delay.
            if (attack(e, peak) && p[7] && (p[3] || pitch != 24)) {
                if (e->triggered && e->recorded) launch(e, p[3]);
                e->recorded = 0;
                e->start = e->write;
                e->triggered = 1;
                e->continuous = 0;
            }
            // Latch the pitch at capture so every sample gets the matching
            // prefilter. Neither edits nor reader exhaustion move the clock.
            if (!e->recorded && pitch != e->pitch) set_pitch(e, pitch);
            float input = .5f * (even(&e->down, mid) + odd(&e->down, e->input_first));
            unsigned playing = e->remaining;
            float wet = playback(s);
            e->feedback = follow(e->feedback, feedback, .003f);
            float clipped = clamp(wet * e->feedback, -1.75f, 2.f);
            // 45 Hz high-pass in the regeneration path.
            float fb = .99415f * (clipped - e->dc_in) + .9883f * e->dc_out;
            e->dc_in = clipped;
            e->dc_out = fb;
            record(s, input + fb, raw != 0);
            stereo(s, wet, &l, &r);
            if (e->recorded == e->period) launch(e, p[3]);
            else if (playing && !e->remaining) fade(e);
            e->odd_left = odd(&e->up_left, l);
            e->odd_right = odd(&e->up_right, r);
            l = even(&e->up_left, l);
            r = even(&e->up_right, r);
        }
        e->phase ^= 1;
        llfx_levels_tick(&e->levels);
        float dry = e->levels.dry, wet = e->levels.wet * LLFX_FS;
        if (dry == 1.f && wet == 0.f) continue;
        pcm[0] = pcm24(dry * pcm[0] + wet * l);
        pcm[1] = pcm24(dry * pcm[1] + wet * r);
    }
}
