// SPDX-License-Identifier: GPL-3.0-only
// One string per channel. Output follows both transports, even when busy.
#include "midi.h"

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    (void)state; (void)pcm; (void)frames;
    LlfxMidiBlock *m=llfx_midi(p);
    if (!m || !m->compact) return;
    for (unsigned i=0;i<m->voice_count;++i) {
        LlfxMidiVoice *v=&m->voices[i];
        if (m->voice_reset || m->reset) {
            v->velocity=0;
            v->bend=8192;
        }
        v->ports=llfx_parameter_data(p)[0]&3;
        v->channel=i;
    }
    for (unsigned i=0;i<m->count;++i) {
        const uint8_t *b=llfx_midi_bytes(m,i);
        unsigned ch=b[0]&15;
        if (ch>=m->voice_count || m->events[i].length!=3) continue;
        LlfxMidiVoice *v=&m->voices[ch];
        switch (b[0]>>4) {
        case 9:
            if (b[2]) {v->note=b[1]; v->velocity=b[2]; ++v->strike; break;}
            // fall through
        case 8:
            if (v->note==b[1]) v->velocity=0;
            break;
        case 11:
            if (b[1]==120 || b[1]==123) v->velocity=0;
            break;
        case 14: v->bend=b[1]+128*b[2]; break;
        }
    }
}
