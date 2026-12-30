// SPDX-License-Identifier: GPL-3.0-only
// DARK GLASS v4. Excursions in volts about the DC operating point.
// Component numbers refer to Black Mirror VII 1.6. See docs/evidence/dark-glass.
#include "calibration.h"
#include "volume.h"
#include "eq_svf.h"

_Static_assert(LLFX_SAMPLE_RATE == 48000, "48 kHz only");
#define INLINE static inline __attribute__((always_inline))
#ifndef DG_OS
#define DG_OS 2
#endif
#if DG_OS == 2
typedef struct { float x[6], y[6]; } px_hb;
#include "../ettorebox/halfband.h"

// A stage's previous input is the previous output of its predecessor.
typedef struct { float first, y[6]; } Cascade;
// Use the original even/odd kernels. Only the selected three taps are live.
INLINE float branch(float *z, float first, float x, unsigned odd)
{
    px_hb a;
    unsigned i=odd ? 3 : 0;
    a.x[i]=first;
    a.x[i+1]=a.y[i]=z[0];
    a.x[i+2]=a.y[i+1]=z[1];
    a.y[i+2]=z[2];
    float v=odd ? odd_branch(&a,x) : even_branch(&a,x);
    z[0]=a.y[i];
    z[1]=a.y[i+1];
    z[2]=v;
    return v;
}
#endif

typedef struct { float a, b, left, right; } Arm;
typedef struct { float g, a1, a2, band; } Mid;
typedef struct {
    Arm bass, treble;
    float ka, kb, u, v, w, p, hl, hr;
    float bin, bout, tin, tout, input, feedback;
} Bax;
typedef struct {
#if DG_OS == 2
    Cascade up, down, dry;
    float downOddInput;
#endif
    float fraction, align;
    LlfxVolume level, blend, master;
    float buffer, coupling, attack, opamp;
    EqHistory source, drain, bridge;
    float drive, edge;
    float cap, loop, prev, dc;
    float gi, charge, gain, feed;
    EqHistory notch, sk1, sk2;
    Bax bax;
    EqHistory lo, hi;
    Mid mid[2];
    float grunt, bass, treble, lm, hm, fl, fh;
    unsigned ramp;
    unsigned last[3];
} Glass;
#if DG_OS == 2
_Static_assert(sizeof(Glass)==428, "state_bytes");
#else
_Static_assert(sizeof(Glass)==340, "comparison state_bytes");
#endif

INLINE float lp(float *z, float x, float a)
{
    float y=*z+a*(x-*z);
    *z=2.f*y-*z;
    return y;
}

INLINE float section(EqHistory *z, float x, float g, float a, float ag,
                     float dry, float bp, float low)
{
    float v;
    float b=eq_integrate(z,x,g,a,ag,&v);
    return dry*x+bp*b+low*v;
}

// Q1/Q2 plus their load. Factored AC solution with the J201 drain swing
// limited BEFORE the passive C5/C9/C6 bridge (non-minimum-phase zeros).
INLINE float preamp(Glass *s, float x)
{
    // C2 (1 nF) and R4+R5 put a pole at 144.69 Hz. Keep the 14.47 Hz
    // bootstrap zero. Reduce (s+219.22)(s+259.78)/(s+283.61) to s+200.80
    // in Hz to retain the drain gain at both ends without an extra state.
    x=section(&s->source,x,.021629368f,.943984603f,.020417791f,1,2.602033561f,1.865667665f);
    float d=-3.3583f*section(&s->drain,x,.018131979f,.990144279f,.017953275f,1,-.47860167f,-1);
    // Vd=4.73 V, Vs=.38 V. Soft entry into cutoff and triode.
    if (__builtin_expect(d>1.5f,0)) d=3.97f-6.1009f/(d+.97f);
    if (__builtin_expect(d< -1.1f,0)) d=-4.15f+9.3025f/(1.95f-d);
    x=section(&s->bridge,d,.041646397f,.892262465f,.037159517f,.40486f,-1.1664021f,-.3022846f);
    x+=2.146f*lp(&s->coupling,x,.00255972f);
    // C8 open, shunted to ground, or across R8. R8 || R11 || R13.
    x+=s->edge*(x-lp(&s->attack,x,.199383f));
    return x+s->drive*lp(&s->opamp,x,.401811f);
}

// Closed-loop inverse characteristic, 8.7 V rail and 3.59 V switch point.
// The two knees differ because the two MOS devices leave saturation separately.
#define POS_KNEE 1.15f
#define NEG_KNEE (-1.32f)
INLINE float positive(float u) { return 4.3f-9.9225f/(2.f+u); }
INLINE float negative(float u) { return -3.59f+5.1529f/(.95f-u); }

INLINE float inverter(float u)
{
    if (u>POS_KNEE) return positive(u);
    if (u<NEG_KNEE) return negative(u);
    return u;
}

// The op amp limits are symmetric. Keep the two CMOS knees independent.
INLINE float swing(float x)
{
    float magnitude=__builtin_fabsf(x);
    if (__builtin_expect(magnitude>2.f,0))
        return __builtin_copysignf(2.9f-.81f/(magnitude-1.1f),x);
    return x;
}

INLINE float tick(Glass *s, float x)
{
    // TL072 headroom, then C11 + selected GRUNT cap and R16.
    x=swing(x);

    float e=x-s->cap;
    const float gc=2.f*48000*DG_OS*220e-12f*1000.f;
    float rhs=s->gi*e+gc*s->loop;
    float u=s->gain*rhs;
    // Both RED LLAMA quadrature points lie between prev and u. When the
    // endpoints share a region, use that law for all three evaluations.
    // On a crossing, classify each point independently. Keep the original
    // order of operations even for a fully linear interval.
    float delta=.2113248654f*(u-s->prev);
    float a=u-delta, b=s->prev+delta;
    float end=u;
    if (__builtin_expect(u>POS_KNEE && s->prev>POS_KNEE,1)) {
        a=positive(a);
        b=positive(b);
        end=positive(u);
    } else if (__builtin_expect(u<NEG_KNEE && s->prev<NEG_KNEE,1)) {
        a=negative(a);
        b=negative(b);
        end=negative(u);
    } else if (u>POS_KNEE || u<NEG_KNEE || s->prev>POS_KNEE || s->prev<NEG_KNEE) {
        a=inverter(a);
        b=inverter(b);
        end=inverter(u);
    }
    s->prev=u;
    float y=.5f*(a+b);
    // Use the endpoint to advance the capacitor states.
    float gate=s->feed*(rhs+(gc+1.f/330.f)*end);
    s->cap+=s->charge*(e-gate);
    s->loop=2.f*(gate-end)-s->loop;
    return y;
}

INLINE float post(Glass *s, float x)
{
    // C15, R20/21, bridged T (zeros -146 +/- j701 Hz) loaded by
    // both unity-gain Sallen-Key sections. Keep phase through the dip.
    x-=lp(&s->dc,x,.0000094f);
    x=section(&s->notch,x,.028239449f,.84258241f,.023794063f,.36283044f,-2.14500065f,.63716956f);
    x=section(&s->sk1,x,.218402152f,.733319948f,.160158655f,0,0,1);
    return section(&s->sk2,x,1.16587863f,.17532968f,.20441313f,0,0,1);
}

// Loaded Baxandall stage. Norton equivalents, kOhm and nF. Both
// wipers drive the same virtual ground via R35/R36. C21 loads both.
INLINE Arm arm(float a, float b, float r)
{
    float k=1.f/(1.f+r*(a+b));
    return (Arm){a,b,a*k,b*k};
}

INLINE void configure_bax(Bax *s, float bass, float treble)
{
    float a=50.f*(1.f-bass), b=50.f*(1.f+bass);
    s->ka=a/(a+1.f/2.112f);
    s->kb=b/(b+1.f/2.112f);
    Arm l=arm(1.f/(10.f+s->ka/2.112f),1.f/(10.f+s->kb/2.112f),10.f);
    Arm h=arm(1.f/(50.f*(1.f-treble)+1.f/.522f),1.f/(50.f*(1.f+treble)+1.f/.522f),3.3f);
    s->bass=l;
    s->treble=h;
    // Eliminate output and input node together. R37 || C30.
    float p=l.left+h.left, q=l.right+h.right+.001f+.004512f;
    float u=14.4f+l.a*(1.f-10.f*l.left)+h.a*(1.f-3.3f*h.left);
    float v=10.f*l.a*l.right+3.3f*h.a*h.right;
    float det=1.f/(q*u+v*p);
    s->p=p;
    s->hl=(2.f/.522f)*h.a;
    s->hr=(2.f/.522f)*h.b;
    s->u=q*det;
    s->v=v*det;
    s->w=1.f/q;
}

INLINE float bax_tick(Bax *s, float x)
{
    Arm l=s->bass, h=s->treble;
    float a=s->ka*s->bin, b=s->kb*s->bout;
    float j=l.left*a+l.right*b, k=h.left*s->tin+h.right*s->tout;
    float rhs=14.4f*(x-s->input)+l.a*(a-10.f*j)+h.a*(s->tin-3.3f*k);
    float fb=j+k+.004512f*s->feedback;
    float in=s->u*rhs+s->v*fb;
    float out=s->w*(fb-s->p*in);
    float lo=10.f*(l.left*in+l.right*out-j);
    float hi=3.3f*(h.left*in+h.right*out-k);
    s->input=2.f*(x-in)-s->input;
    s->feedback=2.f*out-s->feedback;
    s->bin=2.f*(a+l.a*(in-lo-a)*s->ka/2.112f)-s->bin;
    s->bout=2.f*(b+l.b*(out-lo-b)*s->kb/2.112f)-s->bout;
    s->tin+=s->hl*(in-hi-s->tin);
    s->tout+=s->hr*(out-hi-s->tout);
    return -out;
}

// VR6/7 bridged mid sections, R=2k2, feedback=220k, bridge:tap C=10:1.
// Pot changes damping on BOTH sides of the transfer function.
INLINE void mid(Mid *c, float g, float x)
{
    float a=50.f*(1.f-x);
    float j=(a*(100.f-a)+224.84f)*2.2f+9680.f;
    float scale=.0000575f*(1.f+x*x*(.091f+.014f*x*x));
    float k=scale*(j+484.f*(a+2.2f));
    c->g=g;
    c->a1=1.f/(1.f+g*(g+k));
    c->a2=g*c->a1;
    c->band=scale*48400.f*x;
}

INLINE float mid_tick(EqHistory *z, Mid *c, float x)
{
    float low;
    return x+c->band*eq_integrate(z,x,c->g,c->a1,c->a2,&low);
}

INLINE float approach(float y, float x, float rate)
{
    return y+rate*(x-y);
}

// Keep coefficient updates out of the audio loop register allocation.
static __attribute__((noinline)) void controls(Glass *s, const uint8_t *p)
{
    unsigned key[3];
    __builtin_memcpy(key,p,sizeof key);
    if (!s->master.phase || key[0]!=s->last[0] || key[1]!=s->last[1] || key[2]!=s->last[2]) {
        __builtin_memcpy(s->last,key,sizeof key);
        s->ramp=s->master.phase ? 128 : 1;
        llfx_volume_set(&s->master,p[3]);
        llfx_volume_target(&s->blend,p[1]*.01f);
        float level=p[2]*.01f;
        llfx_volume_target(&s->level,(.46f*level+.54f*level*level)*.60f);
    } else if (!s->ramp) return;
    // Smoothstep, expressed as the fraction of travel still outstanding.
    float t=s->ramp, next=--s->ramp;
    float r=1.f-next*next*(384.f-2.f*next)/(t*t*(384.f-2.f*t));
    float a=1.f-.01f*p[0];
    s->drive=approach(s->drive,330.f/(4.3f+100.f*a*a*(.35f+.65f*a)),r);
    s->edge=approach(s->edge,p[9]==0 ? -1.f : p[9]==1 ? 0.f : 1.47f,r);
    float cap=p[8]==0 ? 4.7f : p[8]==1 ? 51.7f : 224.7f;
    s->grunt=approach(s->grunt,1.f/(.096f*DG_OS*cap),r);
    s->gi=1.f/(6.8f+s->grunt);
    s->charge=2.f*s->gi*s->grunt;
    const float gf=.096f*DG_OS*.22f+1.f/330.f;
    s->feed=1.f/(s->gi+gf);
    s->gain=-1.f/(gf+.0513f*(s->gi+gf));
    s->bass=approach(s->bass,(p[4]-50)*(p[4]<50 ? .01916f : .01998f),r);
    s->treble=approach(s->treble,(p[7]-50)*.02f,r);
    configure_bax(&s->bax,s->bass,s->treble);
    s->lm=approach(s->lm,(p[5]-50)*.018f,r);
    s->hm=approach(s->hm,(p[6]-50)*.018f,r);
    s->fl=approach(s->fl,p[10]==0 ? .0163639f : p[10]==1 ? .032737f : .0655435f,r);
    s->fh=approach(s->fh,p[11]==0 ? .0984914f : .1989124f,r);
    mid(&s->mid[0],s->fl,s->lm);
    mid(&s->mid[1],s->fh,s->hm);
}

INLINE float delay(float *z, float x, float k)
{
    float y=k*x+*z;
    *z=x-k*y;
    return y;
}

void llfx_process(void *memory, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Glass *s=memory;
    for (;frames; --frames,pcm+=2) {
        if (__builtin_expect(!(frames & 7u),0)) controls(s,p);
        float x=llfx_pcm_to_volts(llfx_mono(pcm));
        x-=lp(&s->buffer,x,.00010405f);
        float v=preamp(s,x);
#if DG_OS == 2
        float a=branch(s->up.y,s->up.first,v,0);
        float b=branch(s->up.y+3,s->up.first,v,1);
        s->up.first=v;
        for (unsigned i=0;i<2;++i) {
            float t=tick(s,a);
            a=b;
            b=t;
        }
        float y=.5f*(branch(s->down.y,s->down.first,b,0)+branch(s->down.y+3,s->downOddInput,a,1));
        s->down.first=b;
        s->downOddInput=a;
        // Matched halfband allpass product + quadrature interval delay.
        // The odd branch feeds the even branch. Save its previous output first.
        float z=s->dry.y[5];
        float dry=branch(s->dry.y+3,s->dry.first,x,1);
        s->dry.first=x;
        x=delay(&s->fraction,branch(s->dry.y,z,dry,0),.6f);
        const float k=.394932f;
#else
        float y=tick(s,v);
        x=delay(&s->fraction,x,1.f/3.f);
        const float k=1.f/3.f;
#endif
        // Phase 1 means settled. Only active ramps need per-sample ticks.
        float level=s->level.gain, blend=s->blend.gain, master=s->master.gain;
        if (__builtin_expect((s->level.phase|s->blend.phase|s->master.phase)>1,0)) {
            level=llfx_volume_tick(&s->level);
            blend=llfx_volume_tick(&s->blend);
            master=llfx_volume_tick(&s->master);
        }
        float wet=post(s,y)*level;
        float mix=x+blend*(wet-x);
        float eq=bax_tick(&s->bax,delay(&s->align,mix,k));
        eq=mid_tick(&s->lo,&s->mid[0],eq);
        eq=mid_tick(&s->hi,&s->mid[1],eq);
        // Effective make-up (R29/R28 plus trim), TL074 swing and master.
        float out=swing(2.644f*eq);
        // Post-limiter trim to the RMS midpoint in dB of HEAVY METAL v5
        // and BLUES DRIVER v4 at factory defaults on the SDK chord.
        pcm[0]=pcm[1]=llfx_volts_to_pcm(out*.322f*master);
    }
}
