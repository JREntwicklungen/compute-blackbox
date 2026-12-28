// SPDX-License-Identifier: GPL-3.0-only
#include "volume.h"

enum { HISTORY=2048 };
typedef struct {
    LlfxVolume raw[2], thru[2];
    unsigned write, valid;
    int32_t history[HISTORY][2];
} RawInput;
_Static_assert(sizeof(RawInput)==16456, "state_bytes");

// Linear stereo balance. Fold pan into the gain ramps once per block.
static inline __attribute__((always_inline)) void balance(LlfxVolume pair[2],float gain,unsigned pan)
{
    llfx_volume_target(&pair[0],pan<=50 ? gain : gain*((100-pan)*.02f));
    llfx_volume_target(&pair[1],pan>=50 ? gain : gain*(pan*.02f));
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    RawInput *s=state;
    const int32_t *raw=llfx_raw_input(p);
    unsigned delay=llfx_raw_latency_frames(p);
    if (delay>HISTORY) delay=HISTORY;
    if (p[LLFX_RESET]) s->valid=0;
    balance(s->raw,p[0]*((p[2]&1) ? -.01f : .01f),llfx_bits(p,17,7));
    balance(s->thru,p[1]*.01f,llfx_bits(p,24,7));
    for (unsigned i=0;i<frames;++i) {
        unsigned read=(s->write-delay)&(HISTORY-1);
        for (unsigned ch=0;ch<2;++ch) {
            float a=llfx_volume_tick(&s->raw[ch]), b=llfx_volume_tick(&s->thru[ch]);
            int32_t input=raw ? llfx_raw_input_sample(raw,i,ch) : 0;
            int32_t dry=!delay ? input : delay<=s->valid ? s->history[read][ch] : 0;
            // Keep history even at zero delay or gain for live upstream changes.
            s->history[s->write][ch]=input;
            if (a!=0.f || b!=1.f)
                pcm[2*i+ch]=llfx_audio_sample(dry*a+pcm[2*i+ch]*b);
        }
        s->write=(s->write+1)&(HISTORY-1);
        if (s->valid<HISTORY) ++s->valid;
    }
}
