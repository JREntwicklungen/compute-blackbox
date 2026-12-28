// SPDX-License-Identifier: GPL-3.0-only
#include "volume.h"

enum { HISTORY=2048 };
typedef struct {
    LlfxVolume raw, thru;
    unsigned write, valid;
    int32_t history[HISTORY][2];
} RawInput;
_Static_assert(sizeof(RawInput)==16424, "state_bytes");

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    RawInput *s=state;
    const int32_t *raw=llfx_raw_input(p);
    unsigned delay=llfx_raw_latency_frames(p);
    if (delay>HISTORY) delay=HISTORY;
    if (p[LLFX_RESET]) s->valid=0;
    llfx_volume_target(&s->raw,p[0]*((p[2]&1) ? -.01f : .01f));
    llfx_volume_target(&s->thru,p[1]*.01f);
    for (unsigned i=0;i<frames;++i) {
        float a=llfx_volume_tick(&s->raw), b=llfx_volume_tick(&s->thru);
        unsigned read=(s->write-delay)&(HISTORY-1);
        for (unsigned ch=0;ch<2;++ch) {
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
