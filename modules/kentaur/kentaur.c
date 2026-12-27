// SPDX-License-Identifier: BSD-3-Clause
// Circuit adapted from ChowCentaur Traditional / TeensyCentaur.
// Copyright (c) 2020, jatinchowdhury18. See LICENSES/ChowCentaur-BSD.txt.
#include "calibration.h"

// kOhm, microfarad, volt and milliampere. Trapezoidal capacitor companion
// voltage e has series resistance RC(c). After a solve, e += 2*RC(c)*current.
#define RC(c) (500.0f / (LLFX_SAMPLE_RATE * (c)))
#define INLINE static inline __attribute__((always_inline))

typedef struct {
    float input, c3, c5, c16, amp_current, feedback;
    float c4, c6, c11, c12, c9, c10, sum, tone, output;
    float d1, d2, d3, d4, phase;
} Channel;

typedef struct {
    float pre_g, pre_r, amp_hi, amp_lo, amp_lp;
    float feed_g, wiper_r, tone_hi, tone_lp, volume, dry_volume;
} Coeff;

typedef struct {
    Channel channel;
    Coeff coeff;
    float gain, treble, level, mix;
    unsigned ready;
    uint32_t controls;
    float target_gain, target_treble, target_level, target_mix;
} Kentaur;
_Static_assert(sizeof(Kentaur) == 164, "update declared LLFX state size");

INLINE float parallel(float a, float b) { return a*b/(a+b); }

// A trapezoidal one-pole. Memory is the integrator voltage.
INLINE float lowpass(float x, float g, float *memory)
{
    float delta = g * (x - *memory);
    float y = *memory + delta;
    *memory = y + delta;
    return y;
}

INLINE void configure(Coeff *k, float gain, float treble)
{
    const float r5 = parallel(5.1f, RC(.068f));
    const float feed_r = 1.f / (1.f/r5 + 1.f/1.5f + 1.f/(1.f+RC(.39f)));
    float top = 100.f * gain;
    float bottom = 100.f * (1.f-gain);
    k->pre_g = 1.f/(parallel(10.f, RC(.068f)) + top);
    k->pre_r = 1.f/(1.f/RC(.1f) + k->pre_g + 1.f/(1.5f+parallel(15.f,RC(1.f))));

    // Non-inverting op amp: 1 + (R12 || C8) / (R10b + (R11 || C7)).
    float rb = bottom + 2.f;
    k->amp_hi = 1.f/rb;
    k->amp_lo = 1.f/(rb+15.f);
    k->amp_lp = RC(.082f)/(RC(.082f)+parallel(rb,15.f));

    // Second gang. In Traditional, R17 and C12/R18 load the wiper,
    // but only the R15/C11/R16 branch current reaches the summer.
    k->feed_g = 1.f/(feed_r+top);
    k->wiper_r = bottom / (1.f+bottom*(k->feed_g + 1.f/27.f + 1.f/(12.f+RC(.027f))
                                      + 1.f/(69.f+RC(.0022f))));

    // Stable reflected pole of the Traditional active shelf (DC magnitude 1).
    float gi = 1.f/(1.8f+10.f*(1.f-treble));
    float gf = 1.f/(4.7f+10.f*treble);
    k->tone_hi = (.01f+gi)/(gf-.01f);
    float pole_r = (gf-.01f)/(.01f*(gi+gf));
    k->tone_lp = RC(.0039f)/(RC(.0039f)+pole_r);
}

// C15 and R25 feed the 10k level pot. Preserve exact mute and dry unity.
INLINE void configure_level(Coeff *k, float level)
{
    k->volume = (10.f/10.56f)*level;
    // Retain the v8 loaded level taper on the stereo dry path.
    float bottom = 10.f*level;
    float loaded = parallel(bottom,100.f);
    const float half_loaded = 500.f/105.f;
    const float half_gain = half_loaded/(10.56f-5.f+half_loaded);
    k->dry_volume = (loaded/(10.56f-bottom+loaded))/half_gain;
}

// Symmetric germanium pair, Is=15 uA, Vt=25.85 mV. Relative-error
// rational fit to Traditional's approximate Wright-Omega port voltage
// (10 uV to 10 V, 96 kHz). Preserve the small-signal slope at zero.
INLINE float diode(float e)
{
    float a = __builtin_fabsf(e);
    float num = .02585f/(.02585f+.01476243f) + a*(21.682129f+a*14.184885f);
    float den = 1.f+a*(38.145684f+a*(226.506349f+a*96.394019f));
    return e*num/den;
}

INLINE float rail(float x, float lo, float hi)
{
    if (x > hi) return hi;
    if (x < lo) return lo;
    return x;
}

INLINE float wet_sample(Channel *s, const Coeff *k, float dry)
{
    float x = (1000.f/1010.f)*(dry-lowpass(dry, RC(.1f)/(1010.f+RC(.1f)), &s->input));

    x = rail(x,-4.5f,4.5f);

    // C3 feeds both the non-inverting input and FF1. The first gang's
    // grounded wiper splits its track between the input and feedback networks.
    const float r6c = parallel(10.f, RC(.068f)), r19c = parallel(15.f, RC(1.f));
    float e5 = s->c5 * (10.f/(10.f+RC(.068f)));
    float e16 = s->c16 * (15.f/(15.f+RC(1.f)));
    float node = k->pre_r*((x-s->c3)*(1.f/RC(.1f)) + e5*k->pre_g + e16*(1.f/(1.5f+r19c)));
    float ia = (node-e5)*k->pre_g, ib = (node-e16)*(1.f/(1.5f+r19c));
    s->c3 += 2.f*RC(.1f)*(ia+ib);
    s->c5 = 2.f*(e5+r6c*ia)-s->c5;
    float ff1 = e16+r19c*ib;
    s->c16 = 2.f*ff1-s->c16;

    // Traditional senses R6 || C5 plus the upper track, i.e. the whole node.
    float plus = node;
    float current = plus*k->amp_hi + (k->amp_lo-k->amp_hi)*lowpass(plus,k->amp_lp,&s->amp_current);
    float amp = plus + lowpass(422.f*current,RC(.000390f)/(422.f+RC(.000390f)),&s->feedback);
    amp = rail(amp,-4.5f,4.5f);

    // Approximate the preamp readout and 2x IIR round trip in the
    // distorted branch only. Both feed-forward currents stay immediate.
    float delay = s->d4;
    s->d4 = s->d3;
    s->d3 = s->d2;
    s->d2 = s->d1;
    s->d1 = amp;
    const float g9 = 1.f/(1.f+RC(1.f)), g10 = 1.f/(47.f+RC(1.f));
    // All-pass adds ~0.2 sample at low frequencies without a gain tilt.
    float shifted = s->phase + .66f*delay;
    s->phase = delay-.66f*shifted;
    float drive = shifted - s->c9;
    float vd = diode((drive*g9 + s->c10*g10)/(g9+g10));
    float i10 = (vd-s->c10)*g10;
    s->c9 += (2.f*RC(1.f)*g9)*(drive-vd);
    s->c10 += 2.f*RC(1.f)*i10;

    const float r4 = parallel(5.1f,RC(.068f));
    const float rf = 1.f/(1.f/r4 + 1.f/1.5f + 1.f/(1.f+RC(.39f)));
    float vf = rf*((x-s->c4*(5.1f/(5.1f+RC(.068f))))*(1.f/r4) + s->c6*(1.f/(1.f+RC(.39f))));
    const float g11 = 1.f/(69.f+RC(.0022f)), g12 = 1.f/(12.f+RC(.027f));
    float wiper = k->wiper_r*(vf*k->feed_g+s->c12*g12+s->c11*g11);
    float i11 = (wiper-s->c11)*g11;
    float feed = vf-rf*(vf-wiper)*k->feed_g;
    float i12 = (wiper-s->c12)*g12;
    s->c4 = 2.f*(x-feed)-s->c4;
    s->c6 += (2.f*RC(.39f)/(1.f+RC(.39f)))*(feed-s->c6);
    s->c11 += 2.f*RC(.0022f)*i11;
    s->c12 += 2.f*RC(.027f)*i12;

    // Carry the inverted summer with reversed sign until the tone stage.
    float sum = lowpass(392.f*(ff1*(1.f/15.f)+i10+i11),
                        RC(.000820f)/(392.f+RC(.000820f)),&s->sum);
    sum = rail(sum,-11.7f,13.1f);
    float tone = k->tone_hi*sum + (1.f-k->tone_hi)*lowpass(sum,k->tone_lp,&s->tone);
    tone = rail(tone,-13.1f,11.7f);
    return k->volume*(tone-lowpass(tone,RC(4.7f)/(10.56f+RC(4.7f)),&s->output));
}

INLINE float approach(float cur, float goal, float step)
{
    if (goal > cur+step) return cur+step;
    if (goal < cur-step) return cur-step;
    return goal;
}

void llfx_process(void *memory, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Kentaur *s = memory;
    uint32_t controls;
    __builtin_memcpy(&controls, p, sizeof controls);
    if (!s->ready || controls != s->controls) {
        s->controls = controls;
        s->target_gain = p[0]*.01f;
        s->target_treble = p[1]*.01f;
        s->target_level = p[2]*.01f;
        s->target_mix = p[3]*.01f;
        if (!s->ready) {
            s->gain = s->target_gain;
            s->treble = s->target_treble;
            s->level = s->target_level;
            s->mix = s->target_mix;
            configure_level(&s->coeff, s->level);
        }
    }
    const float step = 1.f/(.020f*LLFX_SAMPLE_RATE);
    while (frames) {
        // The coefficient slew has a four-frame cadence shared by both ABI
        // lengths. With stationary pots the entire buffer uses one set.
        unsigned run = frames;
        if (!s->ready || s->gain != s->target_gain || s->treble != s->target_treble) {
            s->gain = approach(s->gain, s->target_gain, 4.f*step);
            s->treble = approach(s->treble, s->target_treble, 4.f*step);
            configure(&s->coeff, s->gain, s->treble);
            s->ready = 1;
            if (run > 4) run = 4;
        }
        frames -= run;
        for (; run; --run, pcm += 2) {
            if (s->level != s->target_level) {
                s->level = approach(s->level, s->target_level, step);
                configure_level(&s->coeff, s->level);
            }
            if (s->mix != s->target_mix) s->mix = approach(s->mix, s->target_mix, step);
            float input = llfx_pcm_to_volts(llfx_mono(pcm));
            float wet = wet_sample(&s->channel,&s->coeff,input);
            if (s->mix == 1.f) {
                pcm[0] = pcm[1] = llfx_volts_to_pcm(wet);
                continue;
            }
            if (s->mix == 0.f && s->coeff.dry_volume == 1.f) continue;
            for (unsigned ch = 0; ch < 2; ++ch) {
                float dry = llfx_pcm_to_volts(pcm[ch])*s->coeff.dry_volume;
                float mixed = dry + s->mix*(wet-dry);
                pcm[ch] = llfx_volts_to_pcm(mixed);
            }
        }
    }
}
