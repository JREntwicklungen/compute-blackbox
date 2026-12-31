// SPDX-License-Identifier: GPL-3.0-only
#include "dsp.h"
#include "aux_audio.h"

typedef struct {
    float dry, wet, send, last_return[2];
    uint32_t next_frame;
    float start_dry;
    uint16_t route, fade;
    float previous[2], from[2];
} UsbInsert;
_Static_assert(sizeof(UsbInsert)==48,"LLFX state");

INLINE float slew(float value,float target)
{
    float delta=target-value;
    const float step=1.f/96.f;
    return delta>step ? value+step : delta< -step ? value-step : target;
}

INLINE float level(unsigned value)
{
    return value ? exp2_control(((int)value-61)*.166096405f) : 0.f;
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    UsbInsert *s=state;
    const LlfxAuxAudio *ports=llfx_aux(p);
    int32_t *send=ports ? ports->send : 0;
    const int32_t *input=ports ? ports->input : 0;
    unsigned mode=p[0];
    if (ports && ports->frame!=s->next_frame) {
        s->wet=s->dry=s->send=0.f;
        s->last_return[0]=s->last_return[1]=0.f;
        s->route=s->fade=0;
    }
    if (ports) s->next_frame=ports->frame+frames;
    int valid=input && (mode==2 || (mode==0 && ports->send_valid));
    unsigned route=1+mode+4*valid;
    if (s->route && route!=s->route) {
        // Mode changes crossfade the output. A packet edge must only
        // crossfade the return, never freeze the moving guitar signal.
        s->start_dry=(route&3)==(s->route&3) ? s->dry : -1.f;
        for (unsigned ch=0;ch<2;++ch)
            s->from[ch]=s->start_dry<0 ? s->previous[ch] : s->last_return[ch];
        s->fade=96;
    }
    s->route=route;
    float mix=p[3]*.01f;
    float blend=valid && mode==0 ? mix : 0.f;
    // Trim is independent of packet availability. Otherwise a reconnect
    // multiplies a gain slew by a second fade and dips the loop level.
    float target=mode==1 ? 0.f : level(p[2])*(mode==0 ? mix : 1.f);
    float trim=level(p[1]);
    // Store dry attenuation (zero at startup). Slew to exact endpoints
    // by one unity gain per 96 frames, also for valid digital silence.
    for (unsigned i=0;i<frames;++i) {
        float remaining=s->fade*(1.f/96.f);
        int packet_fade=s->fade && s->start_dry>=0;
        s->dry=packet_fade ? blend+(s->start_dry-blend)*remaining : slew(s->dry,blend);
        s->wet=slew(s->wet,target);
        s->send=slew(s->send,trim);
        for (unsigned ch=0;ch<2;++ch) {
            unsigned k=2*i+ch;
            float x=pcm[k];
            if (send) {
                float v=x*s->send;
                send[k]=v>=8388607.f ? 8388607 : v<=-8388608.f ? -8388608 : (int32_t)v;
            }
            float dry=mode==1 ? x : x*(1.f-s->dry);
            float wet=valid ? input[k]*s->wet : 0.f;
            if (packet_fade) wet+=(s->from[ch]-wet)*remaining;
            float y=dry+wet;
            if (s->fade && !packet_fade) {
                y+=(s->from[ch]-y)*remaining;
                wet=y-dry;
            }
            s->last_return[ch]=wet;
            pcm[k]=pcm24(y);
            s->previous[ch]=pcm[k];
        }
        if (s->fade) --s->fade;
    }
}
