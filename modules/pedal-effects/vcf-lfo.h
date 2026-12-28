// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "dsp.h"

enum { TRI, SAW, INV_SAW, HOLD, RANDOM };
enum { VCF_TICK=16 };
typedef struct {
    float previous, current, next;
    unsigned phase, seed;
} VcfLfo;

INLINE float vcf_free_hz(unsigned rate)
{
    return .02f*exp2_control((rate>100 ? 100 : rate)*.099657843f);
}

INLINE float vcf_draw(VcfLfo *s)
{
    s->seed=1664525u*s->seed+1013904223u;
    return (int)(s->seed>>8)*(1.f/8388608.f)-1.f;
}

INLINE void vcf_advance(VcfLfo *s,float rate)
{
    unsigned old=s->phase;
    s->phase+=(unsigned)(int)(rate*(4294967296.f*VCF_TICK/48000.f));
    if(s->phase<old) {
        s->previous=s->current; s->current=s->next; s->next=vcf_draw(s);
    }
}

// Right reads the same timeline up to half a cycle behind left. Keep the
// preceding knot so crossing the seam needs neither a second RNG nor a delay.
INLINE float vcf_wave(const VcfLfo *s,unsigned shape,float p)
{
    unsigned prior=p<0.f;
    if(prior) p+=1.f;
    if(shape==TRI) return 1.f-4.f*__builtin_fabsf(p-.5f);
    if(shape==SAW) return 2.f*p-1.f;
    if(shape==INV_SAW) return 1.f-2.f*p;
    float a=prior?s->previous:s->current;
    if(shape==HOLD) return a;
    float b=prior?s->current:s->next;
    return a+(b-a)*p*p*(3.f-2.f*p);
}

INLINE void vcf_start(VcfLfo *s)
{
    s->phase=0; s->seed=0x53564346u;
    s->previous=vcf_draw(s); s->current=vcf_draw(s); s->next=vcf_draw(s);
}
