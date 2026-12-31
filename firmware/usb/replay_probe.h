// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

// Diagnostic image only. Write after ASRC, immediately before EP4 submission.
// Left PCM is unmodified. Two samples per sign bit allow for a fractional
// host sampling phase. Remaining right samples are zero. Never monitor R.
static inline void usb_probe_stamp(uint32_t *packet, unsigned frames,
                                   unsigned serial, unsigned playing, unsigned status, unsigned irq_format)
{
    // Distinct sync pair for the IRQ-attribution format (slot 6).
    unsigned sync=playing ? 0x34u : 0x0bu;
    unsigned bits=(sync ^ (irq_format ? 6u : 0u)) | ((serial&4095u)<<6) | ((status&15u)<<18);
    for (unsigned i=0;i<frames;++i) {
        uint32_t tag=i<44 ? ((bits&1u) ? 256u : 0xff00u) : 0;
        packet[i]=(packet[i]&65535u) | (tag<<16);
        if (i&1) bits>>=1;
    }
}

// Timing probe only. TIMER5 owns this state. Retain both peaks across
// ASRC recovery until their respective packet slots have reported them.
typedef struct {
    uint32_t previous, peak_ticks;
    unsigned char anchored, busy, peak_busy;
} UsbProbeTiming;

static inline void usb_probe_poll(UsbProbeTiming *p, uint32_t now, unsigned pending)
{
    uint32_t gap=now-p->previous;
    if (p->anchored && gap>p->peak_ticks) p->peak_ticks=gap;
    p->previous=now;
    p->anchored=1;
    if (!pending) p->busy=0;
    else if (p->busy<15) ++p->busy;
    if (p->busy>p->peak_busy) p->peak_busy=p->busy;
}

static inline unsigned usb_probe_peak(UsbProbeTiming *p, unsigned slot, unsigned ticks_per_us)
{
    if (slot==1) {
        unsigned bins=p->peak_ticks/(125u*ticks_per_us);
        p->peak_ticks=0;
        return bins>15 ? 15 : bins;
    }
    unsigned count=p->peak_busy;
    p->peak_busy=0;
    return count;
}

// Capture only, after dequeue. Counters wrap modulo 16. Slots 8..15
// serialize one snapshot, low nibble first. Clock residual is signed
// core frames vs 48 frames/SOF in the last observation (~520 ms).
typedef struct {
    UsbProbeTiming timing;
    uint32_t snapshot, audio_previous, audio_peak;
    unsigned char audio_latched;
} DiProbe;

static inline unsigned di_status(DiProbe *p, const UsbAudio *a, unsigned missed,
                                 unsigned ticks_per_us)
{
    const UsbStream *c=&a->capture;
    unsigned slot=c->packets&15u, value;
    switch (slot) {
    case 0: return c->epoch;
    case 1: value=(c->write-c->read)>>5; return value>15 ? 15 : value;
    case 2: return (c->produced-c->consumed)>>3;
    case 3: return c->underruns;
    case 4: return c->overruns;
    case 5: return usb_probe_peak(&p->timing,1,ticks_per_us);
    case 6: return usb_probe_peak(&p->timing,2,ticks_per_us);
    case 7: return missed;
    case 8:
        p->snapshot=(c->step<<16) |
            ((a->clock.observed_frames-48u*a->clock.observed_ms)&65535u);
        break;
    }
    value=p->snapshot&15;
    p->snapshot>>=4;
    return value;
}

// Pair the audio counter with the exact longest poll gap, even if a new
// peak arrives between sending slots 5 and 6. Both counters wrap naturally.
static inline void di_irq_poll(DiProbe *p,uint32_t now,uint32_t audio,unsigned pending)
{
    if (p->timing.anchored && now-p->timing.previous>p->timing.peak_ticks)
        p->audio_peak=audio-p->audio_previous;
    p->audio_previous=audio;
    usb_probe_poll(&p->timing,now,pending);
}

static inline unsigned di_irq_status(DiProbe *p,const UsbAudio *a,unsigned missed,unsigned ticks)
{
    unsigned slot=a->capture.packets&15u;
    if (slot==5) {
        unsigned bins=p->audio_peak/(125u*ticks);
        p->audio_latched=bins>15 ? 15 : bins;
        p->audio_peak=0;
    }
    unsigned value=di_status(p,a,missed,ticks);
    return slot==6 ? p->audio_latched : value;
}
