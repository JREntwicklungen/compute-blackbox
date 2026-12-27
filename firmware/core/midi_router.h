// SPDX-License-Identifier: GPL-3.0-only
// Foreground owns transport ingress/egress. Only CPU0 consumes input cursors
// and publishes DSP output. Workers borrow a snapshot until their job returns.
enum { MIDI_RX=16, MIDI_TX=16, MIDI_IN=1, MIDI_OUT=2, MIDI_SPLIT_TAIL=4,
       MIDI_RESET_ALL=(1u<<LLFX_MIDI_SOURCES)-1 };
_Static_assert(FX_BANKS<=32,"MIDI routing needs an instance bit per bank");
typedef struct {
    LlfxMidiEvent event;
    uint32_t targets, visited;
} MidiInput;
typedef struct {
    LlfxMidiBlock block;
    uint32_t generation, reset_generation, visited, voice_owner;
} MidiJob;
typedef struct {
    LlfxMidiEvent event;
    uint32_t visited, generation, reset_generation;
    uint8_t destination;
} MidiOutput;

// Cursors live in BSS. A slot or job is initialized before publication.
// Place the backing storage outside the executable LLFX arena.
#define MIDI_STORAGE __attribute__((section(".noinit.midi")))
static MidiInput midi_input[MIDI_RX] MIDI_STORAGE;
static MidiOutput midi_output[MIDI_TX] MIDI_STORAGE;
static MidiJob midi_sync_job;
static MidiJob midi_wet_job MIDI_STORAGE;
static MidiJob midi_split_job MIDI_STORAGE;
static volatile uint32_t midi_rx_write, midi_tx_write, midi_tx_read, midi_generation, midi_reset_generation;
static uint32_t midi_listeners;
static uint32_t midi_source_floor[LLFX_MIDI_SOURCES];
static unsigned midi_last_reset;
static unsigned midi_rx_overruns, midi_tx_overruns;
static volatile unsigned midi_output_lost;

// High nibble of the MIDI flags reserves 0..12 managed voices.
enum { MIDI_VOICE=0xf0 };
static uint16_t midi_members[FX_BANKS] __attribute__((section(".fx_states")));
// Only CPU0 starts or accepts a job. Workers never write the owner mask.
static uint16_t midi_port_bend[2][16] __attribute__((section(".fx_states")));
typedef struct {
    LlfxMidiVoice desired, sent[2];
    uint8_t release, reset, slot;
} MidiVoiceState;
static MidiVoiceState midi_voices[LLFX_MIDI_VOICES] __attribute__((section(".fx_states")));
static uint8_t midi_voices_ready;
static volatile uint32_t midi_voice_pending, midi_voice_instances;
static volatile uint8_t midi_voice_connected, midi_voice_batch;

// Called with the audio IRQ masked. Keep sent notes until each port has
// accepted its own Note Off, even if the instance bank is immediately reused.
static void midi_release(uint32_t voices)
{
    for (uint32_t active=voices;active;active&=active-1) {
        unsigned i=__builtin_ctz(active);
        midi_voices[i].desired.velocity=0;
        midi_voices[i].release=3;
        midi_voices[i].reset=1;
    }
    midi_voice_pending|=voices;
}

static void midi_voice_clear(uint32_t instances)
{
    if (!instances) return;
    midi_sync_job.voice_owner&=~instances;
    midi_wet_job.voice_owner&=~instances;
    midi_split_job.voice_owner&=~instances;
    for (;instances;instances&=instances-1) midi_release(midi_members[__builtin_ctz(instances)]);
}

static int midi_room(const FxSetup *g)
{
    unsigned count=0;
    for (unsigned i=0;i<FX_SLOTS;++i)
        if (g->slot[i] && (g->enabled&(1u<<i))) count+=g->slot[i]->midi_flags>>4;
    return count<=LLFX_MIDI_VOICES;
}

static void midi_barrier(void) { __asm__ volatile("" ::: "memory"); }

static void midi_port_set(uint8_t *parameters,LlfxMidiBlock *block)
{
    __builtin_memcpy(parameters+LLFX_SNAPSHOT32_PORT_BYTES,&block,sizeof block);
}

// Before the first publication there are no live MIDI voice producers.
static void midi_graph_init(void)
{
    if (!midi_voices_ready) {
        memset(midi_voices,0,sizeof midi_voices);
        memset(midi_members,0,sizeof midi_members);
        midi_sync_job.voice_owner=midi_wet_job.voice_owner=midi_split_job.voice_owner=0;
        for (unsigned i=0;i<16;++i) midi_port_bend[0][i]=midi_port_bend[1][i]=8192;
        for (unsigned i=0;i<LLFX_MIDI_VOICES;++i) {
            midi_voices[i].sent[0].bend=8192;
            midi_voices[i].sent[1].bend=8192;
        }
        midi_voices_ready=1;
    }
}

// Keep live cursors and pending Note Offs atomic with route publication.
static __attribute__((noinline,minsize)) void midi_graph_commit(const FxSetup *next,int restart,uint32_t listeners,int changed)
{
    if (changed || restart) {
        uint32_t legacy=midi_listeners&~midi_voice_instances;
        uint32_t previous=midi_voice_instances;
        midi_voice_instances=0;
        uint32_t available=(1u<<LLFX_MIDI_VOICES)-1;
        for (unsigned i=0;i<FX_SLOTS;++i) {
            FxInstance *inst=next->slot[i];
            if (!inst || !(inst->midi_flags&MIDI_VOICE) || !(next->enabled&(1u<<i))) continue;
            unsigned bank=inst-fx_instances;
            midi_voice_instances|=1u<<bank;
            if (previous&(1u<<bank)) available&=~midi_members[bank];
        }
        midi_voice_clear(restart ? previous : previous&~midi_voice_instances);
        for (uint32_t old=previous&~midi_voice_instances;old;old&=old-1)
            midi_members[__builtin_ctz(old)]=0;
        for (unsigned i=0;i<FX_SLOTS;++i) {
            FxInstance *inst=next->slot[i];
            if (!inst || !(inst->midi_flags&MIDI_VOICE) || !(next->enabled&(1u<<i))) continue;
            unsigned bank=inst-fx_instances;
            if (!(previous&(1u<<bank))) {
                for (unsigned n=inst->midi_flags>>4;n && available;--n) {
                    unsigned k=__builtin_ctz(available);
                    available&=available-1;
                    midi_members[bank]|=1u<<k;
                    midi_voices[k].reset=1;
                }
            }
            for (unsigned mask=midi_members[bank];mask;mask&=mask-1)
                midi_voices[__builtin_ctz(mask)].slot=i;
        }
        // A managed voice entering/leaving the graph has its own cleanup.
        // Leave unrelated legacy producers' queued messages and notes intact.
        int reset_legacy=restart || legacy!=(listeners&~midi_voice_instances);
        if (reset_legacy) {
            ++midi_generation;
            if (legacy) midi_output_lost=1;
        }
        for (unsigned i=0;i<FX_SLOTS;++i) {
            FxInstance *inst=next->slot[i];
            if (!inst || !inst->midi_flags) continue;
            if (inst->midi_flags&MIDI_VOICE ? restart || !(previous&(1u<<(inst-fx_instances))) : reset_legacy) {
                inst->midi_read=midi_rx_write;
                inst->midi_reset=midi_reset_generation-1;
            }
        }
        midi_last_reset=MIDI_RESET_ALL;
    }
    midi_listeners=listeners;
}

static void midi_job_begin(MidiJob *job,FxInstance *inst,uint32_t frame,unsigned frames,uint8_t *parameters)
{
    LlfxMidiBlock *block=&job->block;
    block->frame=frame;
    block->frames=frames;
    block->count=block->written=block->reset=0;
    block->compact=inst->image[6]>=5;
    block->voice_count=block->voice_reset=block->long_written=0;
    block->slot=255;
    block->connected=midi_voice_connected;
    if (admission_frame) {
        block->capacity=block->connected=0;
        midi_port_set(parameters+fx_service_shift(inst->image),block);
        return;
    }
    unsigned limit=block->compact ? LLFX_MIDI_SHORT_EVENTS : LLFX_MIDI_BLOCK_EVENTS;
    block->capacity=inst->midi_flags&MIDI_OUT ? limit : 0;
    job->voice_owner=1u<<(inst-fx_instances);
    job->generation=midi_generation;
    job->reset_generation=midi_reset_generation;
    job->visited=1u<<(inst-fx_instances);
    if (inst->midi_reset!=job->reset_generation) {
        block->reset=job->reset_generation-inst->midi_reset==1 ? midi_last_reset : MIDI_RESET_ALL;
        inst->midi_reset=job->reset_generation;
    }
    if (inst->midi_flags&MIDI_VOICE) {
        unsigned mask=midi_members[inst-fx_instances];
        for (;mask;mask&=mask-1) {
            MidiVoiceState *v=&midi_voices[__builtin_ctz(mask)];
            block->voices[block->voice_count++]=v->desired;
            block->voice_reset|=v->reset;
            block->slot=v->slot;
            v->reset=0;
        }
    }
    // A compact voice reader can fit a whole USB chord. Leave the input
    // cursor untouched if this IRQ interrupted its foreground delivery.
    if ((inst->midi_flags&MIDI_IN) && !(block->voice_count && midi_voice_batch)) {
        uint32_t end=midi_rx_write, at=inst->midi_read;
        int long_read=0;
        uint32_t target=1u<<(inst-fx_instances);
        if (end-at>MIDI_RX) {
            ++midi_rx_overruns;
            midi_output_lost=1;
            block->reset=MIDI_RESET_ALL;
            if (inst->midi_flags&MIDI_VOICE) {
                midi_release(midi_members[inst-fx_instances]);
                block->voice_reset=1;
                for (unsigned i=0;i<block->voice_count;++i) block->voices[i].velocity=0;
            }
            at=end;
        }
        midi_barrier();
        for (;at!=end;++at) {
            const MidiInput *entry=&midi_input[at%MIDI_RX];
            if (!(entry->targets&target)) continue;
            uint32_t floor=midi_source_floor[entry->event.source];
            if (end-floor<=MIDI_RX && (int32_t)(at-floor)<0) continue;
            if ((int32_t)(entry->event.frame-frame)>= (int32_t)frames) break;
            // Leave deferred messages at the cursor. Legacy four-event
            // readers also see a chord across slices without a false reset.
            if (block->count==limit) break;
            const LlfxMidiEvent *e=&entry->event;
            if (block->compact) {
                if (e->length>3 && long_read) break;
                LlfxMidiShort *in=&block->events[block->count++];
                in->frame=e->frame;
                in->source=e->source;
                in->port=e->port;
                in->length=e->length;
                if (e->length>3) {
                    long_read=1;
                    memcpy(block->long_in,e->bytes,e->length);
                } else memcpy(in->bytes,e->bytes,3);
            } else block->input[block->count++]=*e;
            job->visited|=entry->visited;
        }
        inst->midi_read=at;
    }
    midi_port_set(parameters+fx_service_shift(inst->image),block);
}

static void midi_job_end(const MidiJob *job,const FxInstance *inst)
{
    if (admission_frame) return;
    const LlfxMidiBlock *block=&job->block;
    if (!(inst->midi_flags&MIDI_OUT) || job->reset_generation!=midi_reset_generation) return;
    if (inst->midi_flags&MIDI_VOICE) {
        if (!(job->voice_owner&midi_voice_instances&(1u<<(inst-fx_instances)))) return;
        unsigned j=0;
        for (unsigned mask=midi_members[inst-fx_instances];mask;mask&=mask-1) {
            unsigned k=__builtin_ctz(mask);
            MidiVoiceState *v=&midi_voices[k];
            const LlfxMidiVoice *d=&block->voices[j++];
            if (d->note>=128 || d->velocity>=128 || d->channel>=16 || d->ports>=4 || d->bend>=16384) {
                midi_release(1u<<k);
            } else if (memcmp(&v->desired,d,sizeof *d)) {
                if (v->desired.velocity && !d->velocity) v->release|=v->desired.ports;
                v->desired=*d;
                midi_voice_pending|=1u<<k;
            }
        }
    }
    if (job->generation!=midi_generation) return;
    int compact=inst->image[6]>=5;
    unsigned limit=compact ? LLFX_MIDI_SHORT_EVENTS : LLFX_MIDI_BLOCK_EVENTS;
    for (unsigned i=0;i<block->written && i<limit;++i) {
        unsigned length, offset, destination;
        const uint8_t *bytes;
        if (compact) {
            const LlfxMidiShortOutput *o=&block->messages[i];
            length=o->length; offset=o->offset; destination=o->destination;
            bytes=length>3 ? block->long_out : o->bytes;
        } else {
            const LlfxMidiOutput *o=&block->output[i];
            length=o->length; offset=o->offset; destination=o->destination;
            bytes=o->bytes;
        }
        if (!length || length>LLFX_MIDI_MAX_BYTES || offset>=block->frames) continue;
        if ((inst->midi_flags&MIDI_VOICE) &&
            ((bytes[0]&0xe0)==0x80 || (bytes[0]&0xf0)==0xe0)) continue;
        if (midi_tx_write-midi_tx_read>=MIDI_TX) {++midi_tx_overruns; midi_output_lost=1; return;}
        MidiOutput *queued=&midi_output[midi_tx_write%MIDI_TX];
        queued->event.frame=block->frame+offset;
        queued->event.source=LLFX_MIDI_MODULE;
        queued->event.port=inst-fx_instances;
        queued->event.length=length;
        queued->event.reserved=0;
        memcpy(queued->event.bytes,bytes,length);
        queued->visited=job->visited;
        queued->generation=job->generation;
        queued->reset_generation=job->reset_generation;
        queued->destination=destination;
        midi_barrier();
        ++midi_tx_write;
    }
}

static void midi_job_lost(FxInstance *inst)
{
    if (admission_frame) return;
    inst->midi_reset=midi_reset_generation-2;
    if (inst->midi_flags&MIDI_VOICE) midi_voice_clear(1u<<(inst-fx_instances));
    if (inst->midi_flags&MIDI_OUT) midi_output_lost=1;
}
