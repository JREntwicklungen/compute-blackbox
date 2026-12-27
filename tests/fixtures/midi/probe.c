// SPDX-License-Identifier: GPL-3.0-only
#include "midi.h"
#include "split.h"

static void probe(const uint8_t *p,unsigned output)
{
    LlfxMidiBlock *m=llfx_midi(p);
    if (!m) return;
    for (unsigned i=0;i<m->count;++i) {
        // abi16_profiles builds this same probe with the compact event layout.
        unsigned length=m->compact ? m->events[i].length : m->input[i].length;
        llfx_midi_send(m,output,llfx_midi_event_offset(m,i),llfx_midi_bytes(m,i),length);
    }
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    (void)state; (void)pcm; (void)frames;
    probe(p,llfx_parameter_data(p)[0] ? LLFX_MIDI_USB : LLFX_MIDI_BUS+1);
}

void llfx_head(void *state,const LlfxHeadContext *job,int32_t *pcm,unsigned frames)
{
    (void)state; (void)job; (void)pcm; (void)frames;
}

void llfx_tail(void *state,const LlfxTailJob *job)
{
    (void)state;
    if (!job->begin) probe(job->parameters,LLFX_MIDI_USB);
}
