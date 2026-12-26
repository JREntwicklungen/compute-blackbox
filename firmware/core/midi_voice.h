// SPDX-License-Identifier: GPL-3.0-only
// Foreground reconciles each physical port independently. Only the newest
// target survives a busy link. Releases take priority over replacement notes.
static int midi_voice_send(unsigned port,unsigned status,unsigned a,unsigned b)
{
    LlfxMidiEvent event={.length=3,.bytes={status,a,b}};
    if (!midi_transport[port].send(event.bytes,3)) return 0;
    unsigned i=midi_echo_next[port]++%8;
    midi_echo[port][i].fingerprint=midi_fingerprint(&event);
    midi_echo[port][i].at=midi_now;
    return 1;
}

// A busy port must finish every stale Note Off before the next chord.
// Desired state is sampled once per foreground pass, so pending bends coalesce.
static void midi_voice_service(void)
{
    LlfxMidiVoice targets[LLFX_MIDI_VOICES];
    uint8_t release[LLFX_MIDI_VOICES];
    fm1_irq_off();
    midi_voice_pending=0;
    for (unsigned i=0;i<LLFX_MIDI_VOICES;++i) {
        targets[i]=midi_voices[i].desired;
        release[i]=midi_voices[i].release;
        midi_voices[i].release&=~midi_voice_connected;
    }
    fm1_irq_on();

    for (unsigned port=0;port<2;++port) {
        unsigned mask=1u<<port;
        if (!(midi_voice_connected&mask)) continue;
        int busy=midi_transport[port].panic!=0;
        // A shared channel/key has just one physical owner. Reconcile all
        // owners when the first one leaves, including on a port reconnect.
        unsigned active=0, channels=0;
        uint16_t *bend=midi_port_bend[port];
        for (unsigned i=0;i<LLFX_MIDI_VOICES;++i) {
            LlfxMidiVoice d=targets[i];
            if (!d.velocity || !(d.ports&mask)) continue;
            unsigned other=active;
            for (;other;other&=other-1) {
                LlfxMidiVoice a=targets[__builtin_ctz(other)];
                if (a.channel==d.channel && a.note==d.note) break;
            }
            if (!other) {
                active|=1u<<i;
                channels|=1u<<d.channel;
            }
        }
        for (unsigned phase=0;phase<3 && !busy;++phase) {
            for (unsigned i=0;i<LLFX_MIDI_VOICES;++i) {
                LlfxMidiVoice *s=&midi_voices[i].sent[port], d=targets[i];
                int off=!(active&(1u<<i)) || (release[i]&mask) || s->channel!=d.channel;
                if (phase==0) {
                    if (s->velocity && (off || s->note!=d.note || s->strike!=d.strike)) {
                        if (!midi_voice_send(port,0x80|s->channel,s->note,0)) {busy=1; break;}
                        s->velocity=0;
                    }
                } else if (phase==1) {
                    if (off && (!(channels&(1u<<s->channel)) || bend[s->channel]==UINT16_MAX) && bend[s->channel]!=8192) {
                        if (!midi_voice_send(port,0xe0|s->channel,0,64)) {busy=1; break;}
                        bend[s->channel]=8192;
                    }
                    release[i]&=~mask;
                } else if (active&(1u<<i)) {
                    if ((channels&(1u<<d.channel)) && bend[d.channel]!=d.bend) {
                        if (!midi_voice_send(port,0xe0|d.channel,d.bend&127,d.bend>>7)) {busy=1; break;}
                        bend[d.channel]=d.bend;
                        s->channel=d.channel;
                    }
                    channels&=~(1u<<d.channel);
                    if (!s->velocity) {
                        if (!midi_voice_send(port,0x90|d.channel,d.note,d.velocity)) {busy=1; break;}
                        *s=d;
                    }
                }
            }
        }
        if (busy) {
            fm1_irq_off();
            for (unsigned i=0;i<LLFX_MIDI_VOICES;++i) midi_voices[i].release|=release[i]&mask;
            midi_voice_pending|=1;
            fm1_irq_on();
        }
    }
}
