// SPDX-License-Identifier: GPL-3.0-or-later
#include "vcf-lfo.h"
#include "eq_svf.h"

enum { CRY, VOX, WH10, BASS };
enum { PEDAL, ENV, DEPTH, RATE, MODEL, DECAY_LO, DECAY_HI, SHAPE, DRY, WET, LATCH };

typedef struct {
    EqSection filter;
    float dry, wet, bypass;
} Controls;
typedef struct {
    VcfLfo lfo;
    EqHistory z;
    float pole, peak, envelope, position;
    Controls now, step, end;
    unsigned tick;
    uint8_t ready, model, presses, cancel, latch, bypassed, blocked;
} Wah;
_Static_assert(sizeof(Wah)==164, "WAH state_bytes");

INLINE float percent(unsigned v,unsigned max)
{
    return .01f*(v>max ? max : v);
}

INLINE float slew(float from,float to)
{
    float d=to-from;
    return d>.125f ? from+.125f : d<-.125f ? from-.125f : to;
}

// TPT outputs share one pair of integrators. k = 1/Q. The numerator
// controls the skirts and feedthrough independently of the pole pair.
INLINE EqSection pedal_curve(unsigned model,float p)
{
    float f,k,band,low=0.f,direct=0.f;
    if(model==CRY) {
        // Smith (LAC 2008) measured GCB-95 fit. Use his frequency and
        // damping laws, voice the peak for the headroom of the LLFX bus.
        f=450.f*exp2_control(2.3f*p);
        k=.125f*exp2_control(2.f*p);
        band=k*(6.f-1.6f*p);
    } else if(model==VOX) {
        // V847 small-signal fit, with the input coupling pole below.
        // Match ElectroSmash's 450 / 750 / 1600 Hz travel.
        f=450.f*exp2_control(p*(1.1169f+.7132f*p));
        k=f/(5500.f+300.f*p);
        float hp=1.35e-7f*f*f;
        direct=hp;
        band=.001322f*f-hp*k;
        low=.612f-hp;
    } else if(model==WH10) {
        // WH10v2 GTR, equal 12 nF caps, Rf=10 Ri (P2+R6, P1+R4).
        // Assume log travel. A=1+Ri/R5, w0=sqrt(A/10)/(C Ri).
        float ri=52200.f*exp2_control(-4.5685f*p);
        float a=1.f+ri*(1.f/3900.f);
        // Fitted sqrt(A/10) via two Newton steps over [0.156,1.44].
        float root=.303f+.67f*(a*.1f);
        root=.5f*(root+.1f*a/root);
        root=.5f*(root+.1f*a/root);
        f=13262912.f*root/ri;
        k=.2f/root;
        // VR2 at midpoint. Inverting summer, -6 dB level trim.
        direct=-.28f;
        band=5.86f*k;
    } else {
        // 105Q endpoints and centre gain change, minus 20 dB boost.
        // Broad low-frequency pass-through, narrower toward the toe.
        f=180.f*exp2_control(3.3219281f*p);
        k=.5f-.25f*p;
        direct=1.f;
        band=k*(1.7782794f*exp2_control(1.1626748f*p)-1.f);
    }
    float x=f*(3.141592654f/48000.f), x2=x*x;
    float g=x*(1.f+x2*(1.f/3.f+x2*(2.f/15.f)));
    float a1=1.f/(1.f+g*(g+k));
    return (EqSection){g,a1,g*a1,direct,band,low};
}

// As in REPEAT, the hidden native HOLD reserves the right switch in
// both modes. Keep scene bypass and the assignment under host control.
INLINE void foot(Wah *s,const uint8_t *p)
{
    unsigned latch=p[LATCH]!=0, held=llfx_foot_held(p,LLFX_FOOT_UP);
    uint8_t count=llfx_foot_presses(p,LLFX_FOOT_UP);
    if(!s->ready || s->cancel!=p[LLFX_HOLD_CANCEL] || s->latch!=latch) {
        s->bypassed=0;
        s->blocked=held;
    } else if(latch && !s->blocked) {
        s->bypassed^=(count^s->presses)&1;
    }
    if(!held) s->blocked=0;
    if(!latch) s->bypassed=!held || s->blocked;
    s->presses=count;
    s->cancel=p[LLFX_HOLD_CANCEL];
    s->latch=latch;
}

// Explicit member copies keep PI32 freestanding (no memcpy import).
INLINE void land_filter(Wah *s)
{
    EqSection *a=&s->now.filter, *b=&s->end.filter;
    a->g=b->g; a->a1=b->a1; a->a2=b->a2;
    a->dry=b->dry; a->band=b->band; a->low=b->low;
}

INLINE void control_tick(Wah *s,const uint8_t *p)
{
    unsigned model=p[MODEL]>BASS ? BASS : p[MODEL];
    unsigned first=!s->ready;
    if(first) {
        vcf_start(&s->lfo);
        s->peak=s->envelope=s->position=0.f;
        s->model=model;
    }
    foot(s,p);
    float pos=percent(p[PEDAL],100);
    if(p[ENV]!=100) {
        float level=s->peak*(1.f/LLFX_FS);
        unsigned ms=p[DECAY_LO]+256u*p[DECAY_HI];
        // 3 kHz linked detector. Attack tau 2 ms, release tau in ms.
        float c=level>s->envelope ? .15351828f : 1.f/(3.f*ms+.5f);
        s->envelope+=c*(level-s->envelope);
        pos+=((int)p[ENV]-100)*.018f*s->envelope/(.100f+s->envelope);
    } else s->envelope=0.f;
    s->peak=0.f;
    if(p[DEPTH]) {
        // Unipolar excursion gives a complete sweep at the default heel.
        float phase=(int)(s->lfo.phase>>8)*(1.f/16777216.f);
        pos+=percent(p[DEPTH],100)*(.5f+.5f*vcf_wave(&s->lfo,p[SHAPE],phase));
    }
    vcf_advance(&s->lfo,llfx_sync_hz(p,vcf_free_hz(p[RATE])));
    pos=pos>1.f ? 1.f : pos<0.f ? 0.f : pos;
    unsigned change=model!=s->model && !s->end.wet;
    if(first || change) {
        s->model=model;
        s->z=(EqHistory){0};
        s->pole=0.f;
    }
    float d=pos-s->position;
    if(first || change || d!=0.f) {
        s->position=first || __builtin_fabsf(d)<.00001f ? pos : s->position+.16f*d;
        s->end.filter=pedal_curve(s->model,s->position);
        if(first || change) land_filter(s);
    }
    float dry=percent(p[DRY],200), wet=percent(p[WET],200);
    if(s->model!=model) wet=0.f;
    if(first) {
        s->now.dry=dry; s->now.wet=wet; s->now.bypass=s->bypassed;
    }
    s->end.dry=slew(s->now.dry,dry);
    s->end.wet=slew(s->now.wet,wet);
    s->end.bypass=slew(s->now.bypass,s->bypassed);
#define RAMP(v) s->step.v=(s->end.v-s->now.v)*(1.f/VCF_TICK)
    RAMP(filter.g); RAMP(filter.a1); RAMP(filter.a2);
    RAMP(filter.dry); RAMP(filter.band); RAMP(filter.low);
    RAMP(dry); RAMP(wet); RAMP(bypass);
#undef RAMP
    s->tick=VCF_TICK;
    s->ready=1;
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Wah *s=state;
    if(p[LLFX_RESET]) s->ready=s->tick=0;
    const int32_t *raw=p[ENV]==100 ? 0 : llfx_raw_input(p);
    while(frames) {
        if(!s->tick) control_tick(s,p);
        unsigned n=frames<s->tick ? frames : s->tick;
        if(raw) {
            float peak=s->peak;
            for(unsigned i=0;i<n;++i) {
                float l=__builtin_fabsf((float)llfx_raw_input_sample(raw,i,0));
                float r=__builtin_fabsf((float)llfx_raw_input_sample(raw,i,1));
                if(l>peak) peak=l;
                if(r>peak) peak=r;
            }
            raw+=2*n;
            s->peak=peak;
        }
        Controls *a=&s->now;
        for(unsigned i=0;i<n;++i,pcm+=2) {
            EqSection *f=&a->filter;
            f->g+=s->step.filter.g; f->a1+=s->step.filter.a1; f->a2+=s->step.filter.a2;
            f->dry+=s->step.filter.dry; f->band+=s->step.filter.band; f->low+=s->step.filter.low;
            a->dry+=s->step.dry; a->wet+=s->step.wet; a->bypass+=s->step.bypass;
            float x=(float)llfx_mono(pcm), input=x;
            if(s->model==VOX) {
                s->pole+=.03092757f*(x-s->pole);
                input=1.01583f*(x-s->pole);
            }
            float y=eq_section_tick(f,&s->z,input);
            if(s->model==WH10) {
                // U1A feedback pole (430k || 47p).
                s->pole+=.6433f*(y-s->pole);
                y=s->pole;
            }
            if(a->bypass==1.f) continue;
            float mix=a->dry*x+a->wet*y;
            if(a->bypass==0.f) pcm[0]=pcm[1]=pcm24(mix);
            else {
                pcm[0]=pcm24(mix+a->bypass*((float)pcm[0]-mix));
                pcm[1]=pcm24(mix+a->bypass*((float)pcm[1]-mix));
            }
        }
        s->tick-=n;
        if(!s->tick) {
            land_filter(s);
            s->now.dry=s->end.dry;
            s->now.wet=s->end.wet;
            s->now.bypass=s->end.bypass;
        }
        frames-=n;
    }
}
