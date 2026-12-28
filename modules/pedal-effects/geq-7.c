// SPDX-License-Identifier: GPL-3.0-or-later
#include "llfx.h"
#include "eq_svf.h"

enum { SHELF = 6, BANDS = 7, VOLUME = 7, MODE = 8, ZERO = 15 };

typedef struct {
    EqHistory z[2];
    float g, a1, mix, feedback;
} Branch;

typedef struct {
    Branch filter[BANDS];
    float dry, fb_dry, inverse, gain, target, step;
    int8_t level[BANDS]; // eighths of a dB
    uint8_t active, cuts, bass, trim, ramp;
} Graphic;

_Static_assert(LLFX_SAMPLE_RATE == 48000, "GEQ-7 prewarp assumes 48 kHz");
_Static_assert(sizeof(Graphic) == 260, "GEQ-7 manifest state size");

// Each branch contributes to both sides of the common summing amplifier.
// Store the difference for the output and the inverting share for feedback.
static inline void tune(Graphic *s, unsigned i, int level)
{
    Branch *b = &s->filter[i];
    float g, width, drive, impedance;
    // g = tan(pi*f/fs). GEB-7_eng01_W.pdf, FREQUENCY RESPONSE: log
    // widths at 7.5 dB give Q ~0.54, 0.53, 2.56, 2.56, 1.34, 1.34.
    // width is 1/Q corrected for bilinear compression at the nominal f0.
    // GE-7 service notes (Feb 1987, p.1): reduce the 330-ohm gyrators
    // to series RLC. Fit effective drive and sqrt(L/C) in ohms with
    // the other 10k pots at center to retain nominal +/-15 dB and the
    // loaded half-height Q (1.32, 1.48, 1.63, 1.78, 1.31, 1.41).
    switch (i) {
    case 0: g = s->bass ? .003272504f : .006545078f;
            width = 1.85187f; drive = 3249.30f; impedance = 1070.52f; break;
    case 1: g = s->bass ? .007854143f : .013090717f;
            width = 1.88687f; drive = 3734.23f; impedance = 1171.23f; break;
    case 2: g = .026185922f;
            width = .39080f; drive = 4032.75f; impedance = 1278.67f; break;
    case 3: g = s->bass ? .032736610f : .052407779f;
            width = .39090f; drive = 4201.06f; impedance = 1436.67f; break;
    case 4: g = s->bass ? .052407779f : .105104235f;
            width = .74652f; drive = 4098.19f; impedance = 1113.05f; break;
    case 5: g = s->bass ? .303346684f : .212556562f;
            width = .79006f; drive = 3790.09f; impedance = 1273.98f; break;
    default: g = .23054650f; width = drive = impedance = 0.f; break;
    }

    float k, mix, feedback;
    if (s->bass) {
        float root = eq_exp2((level < 0 ? -level : level)*(.0415241012f/8));
        float a = root*root, gain = a*a;
        if (i == SHELF) {
            // Half-height near 3.46 kHz, plateau near 10 kHz.
            g *= root;
            k = 1.41421356f;
            mix = k*a*(1.f-a)-g*(gain-1.f);
            s->fb_dry = level < 0 ? gain-1.f : 0.f;
            s->dry = level < 0 ? 1.f-gain : gain-1.f;
        } else {
            // Approximate loading with constant total damping. At 15 dB
            // the sum is (10^(15/40) + 10^(-15/40))/Q.
            k = width*2.7930702f/(gain+1.f);
            mix = k*(gain-1.f);
        }
        feedback = level < 0 ? mix : 0.f;
        if (level < 0) mix = -mix;
    } else {
        // Inverse pot taper fitted to isolated dB steps. The wiper sees
        // 10k*(1+u)/2 in parallel with 10k*(1-u)/2, including at zero.
        float x = (level < 0 ? -level : level)*(1.f/120);
        float u = i == SHELF
            ? x*(2.42f+x*6.47f)/(1.f+x*(2.62f+x*5.27f))
            : x*(3.788f+x*(33.558f-.684f*x))/(1.f+x*(6.809f+28.853f*x));
        if (level < 0) u = -u;
        float load = 2500.f*(1.f-u*u);
        if (i == SHELF) {
            // C1/R3: first-order high pass with a cancelling pole/zero.
            float r = 820.f+load;
            g = 1.f/(2*48000*47e-9f*r);
            k = 2.f;
            s->dry = (3300.f/r)*u;
            s->fb_dry = (1650.f/r)*(1.f-u);
            mix = -(1.f+g)*s->dry;
            feedback = -(1.f+g)*s->fb_dry;
        } else {
            k = (345.f+load)/impedance;
            mix = (drive/impedance)*u;
            feedback = (.5f*drive/impedance)*(1.f-u);
        }
    }
    b->g = g;
    b->a1 = 1.f/(1.f+g*(g+k));
    b->mix = mix;
    b->feedback = feedback*b->a1;
}

static inline void update(Graphic *s, const uint8_t *p)
{
    // Slew through flat before retuning. Never carry the resonator
    // history across frequency banks, even on repeated mode changes.
    int first = s->target == 0.f; // Even -15 dB has positive linear gain.
    unsigned previous = s->active;
    if (!previous) s->bass = p[MODE];
    unsigned changed = 0;
    for (unsigned i=0; i<BANDS; ++i) {
        int wanted = s->bass == p[MODE] ? ((int)p[i]-ZERO)*8 : 0;
        int n = s->level[i];
        if (n == wanted) continue;
        n = first ? wanted : n+(wanted>n ? 1 : -1);
        s->level[i] = n;
        changed |= 1u<<i;
        if (n) s->active |= 1u<<i;
        else s->active &= ~(1u<<i);
    }
    if (changed) {
        float d = 1.f;
        s->cuts = 0;
        for (unsigned i=0; i<BANDS; ++i) {
            Branch *b = &s->filter[i];
            unsigned bit = 1u<<i;
            if (!s->active || (s->bass && !(s->active & bit))) {
                b->z[0] = b->z[1] = (EqHistory){0};
                continue;
            }
            if (!previous || (changed & bit)) tune(s,i,s->level[i]);
            if (b->feedback != 0.f) {
                s->cuts |= bit;
                d += b->feedback*b->g + (i==SHELF ? s->fb_dry : 0.f);
            }
        }
        s->inverse = 1.f/d;
    }
    if (first || p[VOLUME] != s->trim) {
        s->trim = p[VOLUME];
        s->target = eq_exp2(((int)s->trim-ZERO)*.166096405f);
        if (first) s->gain = s->target;
        else {
            s->step = (s->target-s->gain)*(1.f/255);
            s->ramp = 255;
        }
    }
}

// Shared summing node H = (1 + sum boost)/(1 + sum cut). Solve the
// feedback current from the histories and direct terms before integrating
// either channel. This preserves reciprocal curves without a sample delay.
static inline void stereo(Graphic *s, int32_t *pcm)
{
    float l = pcm[0], r = pcm[1];
    if (s->cuts) {
        for (unsigned i=0; i<BANDS; ++i) {
            if (!(s->cuts & (1u<<i))) continue;
            const Branch *b = &s->filter[i];
            float w = b->feedback;
            float v = w*b->g + (i==SHELF ? s->fb_dry : 0.f);
            l -= w*b->z[0].z1-v*b->z[0].z2;
            r -= w*b->z[1].z1-v*b->z[1].z2;
        }
        l *= s->inverse;
        r *= s->inverse;
    }
    float left = pcm[0], right = pcm[1];
    for (unsigned i=0; i<BANDS; ++i) {
        if (!((s->active | s->cuts) & (1u<<i))) continue;
        Branch *b = &s->filter[i];
        if (i==SHELF) {
            left += s->dry*(l-b->z[0].z2);
            right += s->dry*(r-b->z[1].z2);
        }
        float low;
        float bl = eq_integrate(b->z, l, b->g, b->a1, b->g*b->a1, &low);
        float br = eq_integrate(b->z+1, r, b->g, b->a1, b->g*b->a1, &low);
        left += b->mix*bl;
        right += b->mix*br;
    }
    if (s->ramp) s->gain = --s->ramp ? s->gain+s->step : s->target;
    pcm[0] = llfx_audio_sample(left*s->gain);
    pcm[1] = llfx_audio_sample(right*s->gain);
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Graphic *s = state;
    while (frames) {
        update(s,p);
        unsigned count = frames>8 ? 8 : frames;
        if (s->active || s->ramp || s->gain != 1.f)
            for (unsigned j=0; j<count; ++j) stereo(s,pcm+2*j);
        pcm += 2*count;
        frames -= count;
    }
}
