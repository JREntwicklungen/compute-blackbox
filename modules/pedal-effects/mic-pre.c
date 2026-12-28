// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp.h"
#include "eq_svf.h"

typedef struct {
    EqHistory hp, bass, presence;
    float air;
} Channel;

typedef struct {
    Channel eq_history;
    float g, a1, a2, band, low;
    float mid1, mid2, cut, pole, boost;
    float gain, target, step, wet;
    float detector_low, envelope, slope, offset, makeup;
    float trim, trim_start;
    uint8_t initialized, db, eq, squash;
    unsigned ramp, squash_ramp;
} MicPre;
_Static_assert(sizeof(MicPre) == 124, "manifest state size");

enum { SQUASH_RAMP = 128 };

INLINE void tone(MicPre *s, unsigned eq)
{
    // Prewarped tan(pi*f/48000) constants. Scale shelf and bell depths in dB.
    float unit = (eq - 1) * (.166096405f / 99.f);
    float root = exp2_control(-2.25f * unit);
    float a = root * root;
    s->g = .036012973f / root; // 550 Hz low shelf
    s->a1 = 1.f / (1.f + s->g * (s->g + 1.41421356f));
    s->a2 = s->g * s->a1;
    s->band = 1.41421356f * (a - 1.f);
    s->low = a*a - 1.f;

    // -4.5 dB bell at 3800 Hz, Q 1.05. Its sqrt gain equals root above.
    float k = 1.f / (1.05f * root);
    s->mid1 = 1.f / (1.f + .25396765f * (.25396765f + k));
    s->mid2 = .25396765f * s->mid1;
    s->cut = k * (a - 1.f);

    float air = exp2_control(2.5f * unit);
    s->pole = 1.06768913f * air / (1.f + 1.06768913f * air); // 12500 Hz
    s->boost = air*air - 1.f;
}

INLINE float vocal(MicPre *s, float x)
{
    Channel *z = &s->eq_history;
    float low, b = eq_integrate(&z->hp, x, .00458152134f, .99354174f, .00455193269f, &low);
    x -= low + 1.41421356f*b; // 70 Hz Butterworth
    if (s->eq == 1) return x;
    b = eq_integrate(&z->bass, x, s->g, s->a1, s->a2, &low);
    x += s->band*b + s->low*low;
    b = eq_integrate(&z->presence, x, .25396765f, s->mid1, s->mid2, &low);
    x += s->cut*b;
    float v = (x - z->air) * s->pole;
    low = z->air + v;
    z->air = low + v;
    return x + s->boost * (x - low);
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    MicPre *s = state;
    if (!s->initialized || s->db != p[0]) {
        s->db = p[0];
        s->target = exp2_control(.166096405f * s->db);
        if (!s->initialized) s->gain = s->target;
        else {
            s->step = (s->target - s->gain) / 64.f;
            s->ramp = 64;
        }
    }
    if (s->eq != p[1] && p[1]) {
        if (p[1] > 1) tone(s, p[1]);
        else {
            // HPF-only mode must not retain an old syllable in the tone filters.
            Channel *z = &s->eq_history;
            z->bass.z1 = z->bass.z2 = z->air = 0.f;
            z->presence.z1 = z->presence.z2 = 0.f;
        }
        s->eq = p[1];
        if (!s->initialized) s->wet = 1.f;
    }
    if (!s->initialized) s->trim = 1.f;
    if (s->squash != p[2]) {
        if (!s->squash || !p[2]) {
            s->envelope = p[2] ? -1.f : 0.f;
            s->detector_low = 0.f;
            // Continue from the last applied trim, even if a fade was interrupted.
            s->trim_start = s->trim;
            s->squash_ramp = s->initialized ? SQUASH_RAMP : 0;
        }
        s->squash = p[2];
        if (p[2]) {
            // Normalise the static curve at -10 dBFS. At full squash
            // denominator = max(1, peak / -30 dBFS), makeup = 10.
            float t = .01f * p[2];
            float inv = exp2_control(3.321928095f * t);
            s->slope = t*t * inv * (3.16227766f / LLFX_FS);
            s->offset = 1.f - t*t;
            s->makeup = s->offset + t*t * inv;
        }
    }
    s->initialized = 1;
    if (!s->eq && !s->squash && !s->squash_ramp && !s->ramp && !s->db) {
        for (; frames; --frames, pcm += 2) pcm[0] = pcm[1] = llfx_mono(pcm);
        return;
    }

    float gain = s->gain, env = s->envelope;
    float detector_low = s->detector_low, trim = s->trim;
    for (; frames; --frames, pcm += 2) {
        if (s->ramp) gain = --s->ramp ? gain + s->step : s->target;
        float x = llfx_mono(pcm) * gain;
        if (s->eq) {
            float wet = vocal(s, x);
            if (!p[1] || s->wet < 1.f) {
                s->wet += p[1] ? 1.f/128 : -1.f/128;
                x += s->wet * (wet - x);
                if (!s->wet) {
                    s->eq = 0;
                    Channel *z = &s->eq_history;
                    z->hp.z1 = z->hp.z2 = z->air = 0.f;
                    z->bass.z1 = z->bass.z2 = 0.f;
                    z->presence.z1 = z->presence.z2 = 0.f;
                }
            } else x = wet;
        }
        trim = 1.f;
        if (s->squash) {
            // First-order +9 dB high shelf at 5 kHz (midpoint), detector only.
            if (env < 0.f) detector_low = x;
            float v = (x - detector_low) * .363007491f;
            float low = detector_low + v;
            detector_low = low + v;
            float peak = __builtin_fabsf(x + 1.81838293f * (x - low));
            // Peak detector, 0.5 ms attack and 90 ms release.
            if (env < 0.f) env = peak;
            env += (peak - env) * (peak > env ? .04081054f : .000231455f);
            float d = s->offset + s->slope * env;
            trim = s->makeup / (d > 1.f ? d : 1.f);
        }
        // On deactivation only the output trim fades. The detector is already off.
        if (s->squash_ramp) {
            float remaining = --s->squash_ramp * (1.f / SQUASH_RAMP);
            trim += remaining * (s->trim_start - trim);
        }
        pcm[0] = pcm[1] = llfx_audio_sample(x * trim);
    }
    s->gain = gain;
    s->detector_low = detector_low;
    s->envelope = env;
    s->trim = trim;
}
