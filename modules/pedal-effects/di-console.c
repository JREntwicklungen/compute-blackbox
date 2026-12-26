// SPDX-License-Identifier: GPL-3.0-or-later
// DI CONSOLE. SSL E Series EQ and Dynamics module guides (V2, June 2020):
// shelf/bell voicing, RMS sidechain, over-easy knee and linked makeup.
// Three bands, gain-dependent mid Q and time constants are guitar choices.
#include "llfx.h"
#include "eq_svf.h"

enum { HP, LP, BASS, MID, TOP, COUNT, SHELF = 1 << 14, HIGH_OFF = 43, FADE = 192 };
typedef struct {
    EqSection c;
    EqHistory z[2];
    unsigned key;
} Stage;

typedef struct {
    Stage stage[COUNT], next;
    unsigned edit, left;
    float power, sum, over_db, gain, step;
    unsigned phase;
    float amount, threshold, slope, makeup;
    float volume, vol_step;
    unsigned vol_left, vol_key;
} Console;

_Static_assert(LLFX_SAMPLE_RATE == 48000, "48 kHz only");
_Static_assert(sizeof(Console) == 328, "manifest state size");

// Piecewise grids exactly matching the compact labels, without relocated data.
static unsigned frequency(unsigned i, unsigned n)
{
    if (i == HP) return n <= 15 ? 25+5*n : n <= 25 ? 100+10*(n-15) : 200+20*(n-25);
    if (i == LP) return n <= 10 ? 1000+100*n : n <= 20 ? 2000+200*(n-10) :
                        n <= 32 ? 4000+500*(n-20) : 10000+1000*(n-32);
    if (i == MID) return n <= 12 ? 200+25*n : n <= 22 ? 500+50*(n-12) :
                         n <= 32 ? 1000+100*(n-22) : n <= 42 ? 2000+200*(n-32) : 4000+400*(n-42);
    return n <= 10 ? 1500+150*n : n <= 22 ? 3000+250*(n-10) :
           n <= 30 ? 6000+500*(n-22) : 10000+1000*(n-30);
}

// Padé prewarp from ENV SHAPER.
EQ_INLINE float warp(float hz)
{
    float x = hz*(3.14159265f/48000.f), z = x*x;
    return x*(945.f+z*(-105.f+z))/(945.f+z*(-420.f+15.f*z));
}

static float root(float x)
{
    union { float f; unsigned u; } v = {x};
    v.u = (v.u >> 1) + 0x1fc00000u;
    float r = .5f*(v.f+x/v.f);
    return .5f*(r+x/r);
}

static void prepare(Stage *s, unsigned i, unsigned key)
{
    s->key = key;
    if (!key) return;
    s->z[0] = s->z[1] = (EqHistory){0};
    float g, k, dry = 1.f, band, low = 0.f;
    if (i <= LP) {
        g = warp(frequency(i,key-(i==LP)));
        k = 1.41421356f;
        dry = i == HP;
        band = -k*dry;
        low = i == HP ? -1.f : 1.f;
    } else {
        float db = ((int)(key & 255)-50)*.3f;
        float a = eq_exp2(db*.0830482024f), gain = a*a;
        if (i == BASS || (i == TOP && key >= SHELF)) {
            // 6 dB/oct shelves. Cancel one pole of the critically damped SVF.
            g = i == BASS ? warp(110)/a : warp(5000)*a;
            k = 2.f;
            if (i == TOP) dry = gain;
            band = low = i == BASS ? gain-1.f : 1.f-gain;
        } else {
            float hz = frequency(i,(key >> 8)-1);
            g = warp(hz);
            if (i == MID) {
                float q = .68f+.036f*__builtin_fabsf(db);
                k = 1.f/(q*a);
                band = k*(gain-1.f);
            } else {
                // A plain BLT forces unity at Nyquist, pinching high bells.
                // Match analog Q=.75 at Nyquist, the peak and lower half-gain point (in dB).
                // y=(tan(w/2)/g)^2. Enforce |N|²-G²|D|²=(H²-G²)(1-y)²
                // for D=d-y+j*k*sqrt(d*y), N=d-H*y+j*b*sqrt(d*y).
                float x = 24000.f/hz;
                float t = x*x-1.f;
                float u = x*x*(16.f/9.f);
                float d = t/root(t*t+u/gain);
                float h = root((t*t+u*gain)/(t*t+u/gain));
                float y = warp(hz*.53518376f)/g;
                y *= y;
                float v = d*(1.f-y);
                float k2 = ((1.f+1.f/gain)*v*v-(d-y)*(d-y))/(d*y);
                float b2 = 2.f*h+gain*gain*(k2-2.f)+2.f*d*(gain*gain-1.f);
                g *= root(d);
                k = root(k2);
                dry = h;
                band = root(b2)-h*k;
                low = 1.f-h;
            }
        }
    }
    float a1 = 1.f/(1.f+g*(g+k));
    s->c = (EqSection){g,a1,g*a1,dry,band,low};
}

// One spare stereo stage bounds retune work even on a full snapshot edit.
// Rotate the starting index so continuous automation cannot starve another band.
static void tune(Console *s, const uint8_t *p, unsigned first)
{
    unsigned keys[COUNT] = {p[8], p[9]==HIGH_OFF ? 0 : p[9]+1, p[0]==50 ? 0 : 256+p[0],
        p[1]==50 ? 0 : p[1]+((p[2]+1)<<8),
        p[3]==50 ? 0 : p[3]+(p[4] ? (p[5]+1)<<8 : SHELF)};
    unsigned i = s->edit;
    for (unsigned j=0; j<COUNT; ++j) {
        if (first) prepare(s->stage+i,i,keys[i]);
        else if (keys[i]!=s->stage[i].key) {
            prepare(&s->next,i,keys[i]);
            s->edit = i;
            s->left = FADE;
            return;
        }
        if (++i==COUNT) i=0;
    }
}

EQ_INLINE void stereo(Stage *s, float *l, float *r)
{
    if (!s->key) return;
    *l = eq_section_tick(&s->c,s->z,*l);
    *r = eq_section_tick(&s->c,s->z+1,*r);
}

// dBFS from mean square in PCM counts. atanh series on [0,1/3].
EQ_INLINE float level(float power)
{
    union { float f; unsigned u; } v = {power};
    int e = (int)(v.u >> 23)-127-46;
    v.u = (v.u & 0x7fffff) | 0x3f800000;
    float x = (v.f-1.f)/(v.f+1.f), x2=x*x;
    return 3.01029996f*e+8.68589f*x*(1.f+x2*(1.f/3+x2*.2f));
}

EQ_INLINE float knee(float over)
{
    if (over <= -2.f) return 0.f;
    if (over >= 2.f) return over;
    return (over+2.f)*(over+2.f)*.125f;
}

// One control update per eight frames, independent of host slice size.
// Mean energy of both channels, never the energy of their sum.
static void detector(Console *s, unsigned comp)
{
    if (comp != s->amount || !s->vol_key) {
        // Slow the control near 1:1, where the ratio changes fastest.
        float delta = comp-s->amount;
        float speed = .25f+.024f*s->amount;
        float c = delta>speed ? s->amount+speed : delta< -speed ? s->amount-speed : comp;
        s->amount = c;
        if (!c) {
            s->sum = s->power = s->over_db = 0.f;
            s->step = (1.f-s->gain)*.125f;
            return;
        }
        s->threshold = c<45.f ? -12.f-(22.f/45)*c : -34.f-(15.f/55)*(c-45.f);
        float ratio = c<45.f ? 1.f+c/15.f : 4.f+(c-45.f)*(2.f/55);
        s->slope = 1.f-1.f/ratio;
        // As in FET COMP, compensate 75% of the predicted reduction.
        // Reference -22 dBFS RMS post-EQ. Soften boosts above 6 dB.
        float m = .75f*s->slope*knee(-22.f-s->threshold);
        s->makeup = m>6.f ? 6.f+(m-6.f)/(1.f+.25f*(m-6.f)) : m;
    }
    s->power += .064493f*(s->sum*(1.f/16)-s->power); // 2.5 ms RMS
    s->sum = 0.f;
    float target = knee(level(s->power)-s->threshold);
    float diff = target-s->over_db;
    float attack = .034f+.0013f*(diff>12.f ? 12.f : diff);
    s->over_db += (diff>0.f ? attack : .001959f)*diff; // 85 ms recovery
    float gain = eq_exp2((s->makeup-s->slope*s->over_db)*.166096405f);
    s->step = (gain-s->gain)*.125f;
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Console *s = state;
    unsigned first = !s->vol_key, comp = p[6];
    if (!s->left) tune(s,p,first);
    if (first) {
        s->volume = .01f*p[7];
        s->amount = comp;
        s->gain = 1.f;
        if (comp) {
            detector(s,comp);
            s->gain += 8.f*s->step;
            s->step = 0.f;
        }
    } else if (p[7]+1u != s->vol_key) {
        s->vol_step = (.01f*p[7]-s->volume)*(1.f/FADE);
        s->vol_left = FADE;
    }
    s->vol_key = p[7]+1u;
    if (!s->left && !comp && !s->step && !s->amount && !s->vol_left && p[7]==100 &&
        !(s->stage[0].key|s->stage[1].key|s->stage[2].key|s->stage[3].key|s->stage[4].key)) return;
    for (unsigned f=0; f<frames; ++f,pcm+=2) {
        float l=pcm[0], r=pcm[1];
        for (unsigned i=0; i<COUNT; ++i) {
            if (s->left && s->edit==i) {
                float a=l,b=r;
                stereo(s->stage+i,&l,&r);
                stereo(&s->next,&a,&b);
                float t=(FADE+1-s->left)*(1.f/FADE);
                l+=(a-l)*t;
                r+=(b-r)*t;
                if (!--s->left) {
                    // Field copies avoid an external memcpy in the native object.
                    Stage *dst = s->stage+i;
                    dst->key = s->next.key;
                    dst->c.g = s->next.c.g; dst->c.a1 = s->next.c.a1; dst->c.a2 = s->next.c.a2;
                    dst->c.dry = s->next.c.dry; dst->c.band = s->next.c.band; dst->c.low = s->next.c.low;
                    dst->z[0] = s->next.z[0];
                    dst->z[1] = s->next.z[1];
                    s->edit = i+1==COUNT ? 0 : i+1;
                }
            } else stereo(s->stage+i,&l,&r);
        }
        if (comp || s->amount || s->step!=0.f) {
            s->sum += l*l+r*r;
            s->gain += s->step;
            if (++s->phase==8) {
                s->phase=0;
                if (!comp && !s->amount) {
                    s->gain=1.f;
                    s->step=s->sum=0.f;
                } else detector(s,comp);
            }
        }
        if (s->vol_left) s->volume = --s->vol_left ? s->volume+s->vol_step : .01f*p[7];
        float gain = s->volume*s->gain;
        pcm[0]=llfx_audio_sample(l*gain);
        pcm[1]=llfx_audio_sample(r*gain);
    }
}
