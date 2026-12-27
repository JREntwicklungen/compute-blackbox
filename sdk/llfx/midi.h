// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "llfx.h"

enum { LLFX_MIDI_USB=0, LLFX_MIDI_BLE, LLFX_MIDI_SYSTEM, LLFX_MIDI_MODULE, LLFX_MIDI_SOURCES };
enum { LLFX_MIDI_MAX_BYTES=32, LLFX_MIDI_BLOCK_EVENTS=4, LLFX_MIDI_BUS_MAX=15,
       LLFX_MIDI_BUS=16, LLFX_MIDI_PORT_BYTES=LLFX_SNAPSHOT32_PORT_BYTES+LLFX_SERVICE_SHIFT+sizeof(void *) };

typedef struct {
    uint32_t frame;
    uint8_t source, port, length, reserved;
    uint8_t bytes[LLFX_MIDI_MAX_BYTES];
} LlfxMidiEvent;

typedef struct {
    uint8_t destination, offset, length, reserved;
    uint8_t bytes[LLFX_MIDI_MAX_BYTES];
} LlfxMidiOutput;

// A velocity of zero releases the voice. Change strike to articulate the same key.
typedef struct {
    uint16_t bend;
    uint8_t note, velocity, channel, ports, strike, reserved;
} LlfxMidiVoice;

enum { LLFX_MIDI_SHORT_EVENTS=16, LLFX_MIDI_VOICES=12 };
typedef struct {
    uint32_t frame;
    uint8_t source, port, length, bytes[3];
} LlfxMidiShort;
typedef struct { uint8_t destination, offset, length, bytes[3]; } LlfxMidiShortOutput;

typedef struct {
    uint32_t frame;
    uint8_t frames, count, reset, capacity;
    uint8_t written, compact, voice_count, connected;
    union {
        // Preserve the ABI 1.4 offsets for existing raw MIDI producers.
        struct {
            LlfxMidiEvent input[LLFX_MIDI_BLOCK_EVENTS];
            LlfxMidiOutput output[LLFX_MIDI_BLOCK_EVENTS];
        };
        struct {
            LlfxMidiShort events[LLFX_MIDI_SHORT_EVENTS];
            LlfxMidiShortOutput messages[LLFX_MIDI_SHORT_EVENTS];
            uint8_t long_in[LLFX_MIDI_MAX_BYTES], long_out[LLFX_MIDI_MAX_BYTES];
            LlfxMidiVoice voices[LLFX_MIDI_VOICES];
            uint8_t long_written, voice_reset, slot;
        };
    };
} LlfxMidiBlock;

static inline const uint8_t *llfx_midi_bytes(const LlfxMidiBlock *block,unsigned i)
{
    if (!block || i>=block->count) return 0;
    if (!block->compact) return block->input[i].bytes;
    return block->events[i].length>3 ? block->long_in : block->events[i].bytes;
}

static inline LlfxMidiBlock *llfx_midi(const uint8_t *parameters)
{
    LlfxMidiBlock *block;
    __builtin_memcpy(&block,parameters+LLFX_SNAPSHOT32_PORT_BYTES+LLFX_SERVICE_SHIFT,sizeof block);
    return block;
}

static inline unsigned llfx_midi_event_offset(const LlfxMidiBlock *m,unsigned i)
{
    if (!m || i>=m->count || !m->frames) return 0;
    int32_t delta=(int32_t)((m->compact ? m->events[i].frame : m->input[i].frame)-m->frame);
    return delta<=0 ? 0 : (unsigned)delta<m->frames ? (unsigned)delta : (unsigned)m->frames-1;
}

static inline unsigned llfx_midi_offset(const LlfxMidiBlock *block,const LlfxMidiEvent *event)
{
    int32_t delta=(int32_t)(event->frame-block->frame);
    return delta<=0 || !block->frames ? 0 :
           (unsigned)delta<block->frames ? (unsigned)delta : (unsigned)block->frames-1;
}

// Returns zero when the per-block budget is exhausted. The router validates
// the complete message and destination again before committing it.
static inline int llfx_midi_send(LlfxMidiBlock *block,unsigned destination,unsigned offset,
                                 const uint8_t *bytes,unsigned length)
{
    if (!block || block->written>=block->capacity || block->written>=(block->compact ? LLFX_MIDI_SHORT_EVENTS : LLFX_MIDI_BLOCK_EVENTS) ||
        !length || length>LLFX_MIDI_MAX_BYTES ||
        (destination>LLFX_MIDI_BLE && (destination<=LLFX_MIDI_BUS || destination>LLFX_MIDI_BUS+LLFX_MIDI_BUS_MAX)) ||
        offset>=block->frames) return 0;
    if (block->compact) {
        if (block->voice_count && ((bytes[0]&0xe0)==0x80 || (bytes[0]&0xf0)==0xe0)) return 0;
        if (length>3 && block->long_written) return 0;
        LlfxMidiShortOutput *out=&block->messages[block->written++];
        out->destination=destination;
        out->offset=offset;
        out->length=length;
        if (length>3) block->long_written=1;
        uint8_t *data=length>3 ? block->long_out : out->bytes;
        for (unsigned i=0;i<length;++i) data[i]=bytes[i];
        return 1;
    }
    LlfxMidiOutput *out=&block->output[block->written++];
    out->destination=destination;
    out->offset=offset;
    out->length=length;
    for (unsigned i=0;i<length;++i) out->bytes[i]=bytes[i];
    return 1;
}
