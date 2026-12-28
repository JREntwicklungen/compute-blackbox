// SPDX-License-Identifier: GPL-3.0-only
// HYPER FUZZ. Equivalent FZ-2 stages identified in drive-profiler/hyperfuzz.
// Use codec FS throughout. V2 calibrates the pair on the loaded analog circuit.
#include "drive-common.h"

#ifndef HYPER_OS
#define HYPER_OS 3
#endif
_Static_assert(HYPER_OS == 1 || HYPER_OS == 3, "oversampling ratio");
#define RATE (48000.f * HYPER_OS)

typedef struct {
    float drive, bandwidth, rc;
    float bass, boost, treble, shelf;
} Controls;

typedef struct {
    Controls c;
    LlfxVolume volume, mode, mix;
    int32_t dry[2];
    unsigned key, transition;
    float gain, bass, treble;
    float input, roll, previous, rc, coupling, charge, dc;
    float tail, last;
    float flat, high, bottom, top;
    EqHistory gyrator;
    float bright;
} Hyper;

INL float pole(float hz, float rate)
{
    float w = hz * 3.14159265f;
    return w / (rate + w);
}

// PV53 reciprocal root, two refinements for normal positive arguments.
// Relative error below 5 ppm. No PI32 calls into a math library.
INL float inverse_root(float x)
{
    union { float f; uint32_t i; } u = {x};
    u.i = 0x5f375a86u - (u.i >> 1);
    float r = u.f, h = .5f*x;
    r *= 1.5f - h*r*r;
    return r * (1.5f - h*r*r);
}

INL float soft(float x)
{
    return x * inverse_root(1.f + x*x);
}

// Share the control-rate exponential between both pots and the input gain.
static __attribute__((noinline)) float gain_exp2(float x)
{
    return eq_exp2(x);
}

// 50k audio pots, 20% at noon. Keep the end stops exact.
static __attribute__((noinline)) float audio_pot(float x)
{
    return (gain_exp2(.04f*x)-1.f)*(1.f/15.f);
}

static void configure(Hyper *s)
{
    Controls *c = &s->c;
    float w = audio_pot(s->gain);
    // Q2..Q4. Feedback gain proportional to R7 + R8 + pot resistance.
    // The two fitted operating points are at G5 and G10.
    float hi = w > .2f ? (w-.2f)*1.25f : 0.f;
    c->drive = 3.44969f*((3.7f + 50.f*w)/13.7f);
    // Add 0..12 dB ahead of the nonlinear stage over the full 0..100 travel.
    // The filter poles still follow the original pot.
    c->drive *= gain_exp2((.12f*s->gain) / 6.020599913f);
    c->bandwidth = pole(3405.f - 2505.f*hi, 48000.f);
    c->rc = pole(1138.f + 2062.f*hi, RATE);

    // IC2, separate the two loaded wipers. Zbass = 1/sC20 + R36
    // + s R36 R37 C21. Ztreble = 1/sC19 + R35. Resistances in kOhm.
    float b = .01f*s->bass, t = .01f*s->treble;
    float rb = 3.3f + 50.f*b*(1.f-b) + 10.f*(1.f-b);
    float rt = 3.3f + 50.f*t*(1.f-t) + 10.f*(1.f-t);
    const float g = 3.14159265f*104.35f/48000.f;
    c->bass = 1.f/(1.f + g*(g + rb/10.169f));
    c->boost = (20.f*b-10.f)/10.169f;
    c->treble = 1.f/(1.f + 1.44f*rt);
    c->shelf = (20.f*t-10.f)/rt;
}

static void ramp(LlfxVolume *v, float target)
{
    if (!v->phase) {
        v->gain = v->target = target;
        v->phase = 1;
    } else if (target != v->target) {
        v->target = target;
        v->step = (target-v->gain)*(1.f/64.f);
        v->phase = 65;
    }
}

static __attribute__((noinline)) float fuzz(Hyper *s, float x)
{
    const Controls *c = &s->c;
    // Keep an asymmetric input knee, but avoid losing one phase on hard hits.
    float v = soft(x - .59084f) - soft(-.59084f);
    float split = low(v, &s->rc, c->rc);
    split -= low(split, &s->coupling, pole(20.17f, RATE));

    // Q5 drives Q6/Q7 in opposite phase. Their common collector current
    // folds both halves of the signal. Mismatch leaves an odd component.
    const float knee = .00984f;
    float q = split*split + knee*knee;
    float folded = q*inverse_root(q) - (knee*knee)*inverse_root(knee*knee);
    float pair = folded + split*(-.19062f - .09832f*folded);

    // Loaded Q6/Q7 collector and D2/D3. Fit to clamp volts with 1.62 Vpk/FS.
    // The small-signal knee and charge-dependent width are separate so a
    // decaying note still reaches the limiter without overdriving Q2..Q4.
    float u = pair - .65249f*s->charge;
    float width = .001927f + .2f*s->charge;
    float d = folded - s->charge;
    s->charge += (d > 0.f ? 208.38f/RATE : 192.89f/RATE)*d;
    return u*inverse_root(u*u + width*width);
}

INL float color(Hyper *s, float x)
{
    // Both analog paths stay live so changing MODE has no cold filter.
    float flat = low(x, &s->flat, pole(3650.f, 48000.f));
    float high = low(x, &s->high, pole(8300.f, 48000.f));
    float bottom = low(high, &s->bottom, pole(315.f, 48000.f));
    // IC1A equivalent numerator 1+s/(Q*w)+(s/w)^2, f=1025 Hz, Q=2.3.
    float scoop = 2.488519f*x - 2.449346f*high + .960827f*bottom;
    scoop = 1.35f*low(scoop, &s->top, pole(8300.f, 48000.f));
    float y = flat + llfx_volume_tick(&s->mode)*(scoop-flat);
    const float g = 3.14159265f*104.35f/48000.f;
    const Controls *c = &s->c;
    y = drive_bell(&s->gyrator, y, g, c->bass, g*c->bass, c->boost);
    return y + c->shelf*(y-low(y, &s->bright, c->treble));
}

void llfx_process(void *state, const uint8_t *parameters, int32_t *pcm, unsigned frames)
{
    Hyper *s = state;
    const uint8_t *p = llfx_parameter_data(parameters);
    unsigned key = 0x80000000u | p[0] | ((unsigned)p[1]<<7) |
                   ((unsigned)p[2]<<14) | ((unsigned)p[3]<<21);
    unsigned changes = key ^ s->key;
    if (changes & 0x801fffffu) {
        if (!s->key) {
            s->gain = p[0]; s->bass = p[1]; s->treble = p[2];
            configure(s);
        } else s->transition = 64;
    }
    // Match HEAVY METAL at factory defaults (-18 dBFS RMS reference).
    // Both modes share the wet trim. The parallel DI stays at unity at 100.
    if (changes & 0x8fe00000u) ramp(&s->volume, audio_pot(p[3])*.51028091f);
    ramp(&s->mode, (float)p[4]);
    ramp(&s->mix, .01f*p[5]);
    s->key = key;
    for (; frames; --frames, pcm+=2) {
        if (s->transition) {
            if (!(s->transition & 7u)) {
                float k = 8.f/s->transition;
                s->gain += k*(p[0]-s->gain);
                s->bass += k*(p[1]-s->bass);
                s->treble += k*(p[2]-s->treble);
                configure(s);
            }
            --s->transition;
        }
        float x = llfx_mono(pcm)*(1.f/LLFX_FS);
        x -= low(x, &s->input, pole(48.54f, 48000.f));
        x = s->c.drive*low(x, &s->roll, s->c.bandwidth);
#if HYPER_OS == 3
        float step = (x - s->previous)*(1.f/3.f);
        float a = fuzz(s, s->previous + step);
        float b = fuzz(s, x - step);
        float full = fuzz(s, x);
        s->previous = x;
        // Decimate [1,4,8,10,8,4,1]/36 at 144 kHz. Accumulate the
        // earlier taps in advance. The center is one 48 kHz frame back.
        float y = (s->tail + 8.f*a + 4.f*b + full)*(1.f/36.f);
        s->tail = s->last + 4.f*a + 8.f*b + 10.f*full;
        s->last = full;
#else
        float y = fuzz(s, x);
#endif
        y -= low(y, &s->dc, pole(7.79f, 48000.f));
        y = color(s,y)*llfx_volume_tick(&s->volume);
        // Like TOMMY OD, add an independent stereo DI after wet volume.
        // Match the FIR delay even when DRY MIX was zero on the last frame.
        int32_t left = s->dry[0], right = s->dry[1];
        s->dry[0] = pcm[0]; s->dry[1] = pcm[1];
        float mix = llfx_volume_tick(&s->mix);
        float wet = y*LLFX_FS;
        if (mix == 0.f) {
            pcm[0] = pcm[1] = llfx_audio_sample(wet);
        } else if (wet == 0.f && mix == 1.f) {
            pcm[0] = left; pcm[1] = right;
        } else {
            pcm[0] = llfx_audio_sample(wet + mix*left);
            pcm[1] = llfx_audio_sample(wet + mix*right);
        }
    }
}
_Static_assert(sizeof(Hyper)==168, "manifest state_bytes");
