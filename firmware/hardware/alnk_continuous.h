// SPDX-License-Identifier: GPL-3.0-only
// Legacy, 48 kHz. CPU0 foreground, with the ALNK interrupt masked.
// The SDK remains the sole IRQ dispatcher. Never read LEN or ADR0..3.
#if !ALNK_PAIRED || !COMPUTE_M7 || !COMPUTE_DUAL
#error Unsupported ALNK configuration
#endif
static int ac_eligible(void);
static unsigned ac_failed;
enum { AC_OK, AC_DRAIN, AC_STATE, AC_STOP, AC_ENABLE, AC_TIMEOUT, AC_PERIOD,
       AC_PHASE, AC_FOOTPRINT, AC_TX, AC_IRQ, AC_START };
// Only timing acquisition on a running, parked pair is recoverable.
// Disable resizing for this entire driver instance. A validated narrow
// full open can authorize a later, independently qualified wide open.
// Failed opens, geometry, nonzero output and IRQ errors latch until reset.
enum { AC_LOCKED=1, AC_RECHECK=2 };
// After reset_audio_epoch, wait_silent proves two distinct silent halves
// followed by another completed pair. No IRQ-side trace is needed here.
#define ac_arm (!ac_failed)
#define AC_CHECKED() (dma.silent_banks==3)
static void ac_fail(unsigned reason)
{
    int timing=reason==AC_TIMEOUT || reason==AC_PERIOD || reason==AC_PHASE || reason==AC_STOP;
    ac_failed=timing && parked_mode>=0 && !ac_failed ? AC_RECHECK : AC_LOCKED;
}

enum { AC_RING=2*SLOTS*MAX_FRAMES, AC_TAG=0x5a5a5a5a };
static int ac_zero(unsigned words)
{
    const volatile int32_t *tx=jl_heap;
    unsigned dirty=0;
    for (unsigned i=0;i<words;++i) dirty+=tx[i]!=0;
    return !dirty;
}

static int ac_period_ok(unsigned dt,unsigned period)
{
    return dt>=period-period/12 && dt<=period+period/12;
}

// Compare the two latest edges at a TX boundary. Reject irregular periods
// or a phase that cannot be explained by whole 48 kHz frames.
static int ac_phase_sample(int *out,unsigned period)
{
    unsigned prev=alnk_banks(),start=fm1_ticks(),rx=0,tx=0,n=0;
    while (fm1_ticks()-start<6*period) {
        unsigned now=fm1_ticks(),banks=alnk_banks(),diff=banks^prev;
        prev=banks;
        if (diff&1) {
            if (rx && !ac_period_ok(now-rx,period)) return 0;
            rx=now;
        }
        if (diff&2) {
            if (tx && !ac_period_ok(now-tx,period)) return 0;
            if (tx && rx) {
                int gap=now-rx;
                if (gap>(int)period/2) gap-=(int)period;
                out[n++]=gap;
                if (n==3) return 1;
            }
            tx=now;
        }
    }
    return 0;
}

static int ac_gate_edge(unsigned bit,unsigned disable,unsigned enable,unsigned period)
{
    volatile uint16_t *channels=(volatile uint16_t *)0x12e04;
    unsigned start=fm1_ticks(),last=start,prev=alnk_banks();
    while (last-start<3*period) {
        unsigned now=fm1_ticks(),banks=alnk_banks();
        if ((banks^prev)&bit) {
            fm1_irq_off();
            if (fm1_ticks()-last<90) {
                while (fm1_ticks()-now<140) {}
                *channels=(*channels&~disable)|enable;
                dma_sync();
                fm1_irq_on();
                return 1;
            }
            fm1_irq_on();
        }
        last=now;
        prev=banks;
    }
    return 0;
}

// A full open can inherit a whole-sample RX/TX offset. Only with PA9
// low, both rings silent and IRQ still masked: require three consistent
// measurements. Hold the leading channel until the partner boundary.
// A fresh observation of both channels is mandatory before attachment.
static int ac_measure_offset(unsigned period,int *offset)
{
    int sample[3];
    // BLE and system interrupts stay live. Discard a delayed observation
    // as a whole. Never mix samples taken on different attempts.
    for (unsigned pass=0;pass<2;pass++) {
        if (!ac_phase_sample(sample,period)) continue;
        int gap=sample[1]-62;
        int frames=(gap+(gap<0 ? -250 : 250))/499;
        unsigned i=0;
        for (;i<3;i++) {
            int error=sample[i]-62-frames*499;
            if (error< -100 || error>100) break;
        }
        if (i==3) { *offset=frames; return 1; }
    }
    return 0;
}

static int ac_realize_phase(const AudioMode *mode)
{
    unsigned period=mode->frames*499+mode->frames/5;
    int frames;
    if (amp_state!=AMP_OFF || !ac_zero(2*mode->words) ||
        !ac_measure_offset(period,&frames) ||
        frames>(int)mode->frames/2 || frames< -(int)mode->frames/2) return 0;
    if (!frames) return 1;
    unsigned bit=frames>0 ? 1 : 2, enable=frames>0 ? 0x10 : 1;
    if (!ac_gate_edge(bit,enable,0,period) ||
        !ac_gate_edge(3^bit,0,enable,period) ||
        !ac_measure_offset(period,&frames) || frames) return 0;
    return ac_zero(2*mode->words);
}

// Both enables MUST be clear. Leave ADR0 and ADR1 exactly as installed by
// iis_open(MAX). Both possible TX strides stay entirely inside the zero ring.
static int ac_program(unsigned words)
{
    if (!ac_eligible() || !alnk_wide || heap_bytes!=sizeof jl_heap ||
        !words || words>AC_RING/2 || words%SLOTS ||
        (*(volatile uint16_t *)0x12e04 & 0x1111u) ||
        !(*(volatile uint16_t *)0x12e00 & 0x800u)) return AC_STATE;
    if (!ac_zero(AC_RING)) return AC_TX;
    volatile int32_t *rx=jl_heap+AC_RING;
    for (unsigned i=0;i<AC_RING;i++) rx[i]=AC_TAG;
    dma_sync();
    *(volatile uint16_t *)0x12e20=words;
    dma_sync();
    return AC_OK;
}

// Poll ownership, never PCM from an IRQ, while ALNK alone is masked.
// Three boundaries per direction give two periods and a full overwrite
// even when the first boundary ends a partial bank.
static unsigned ac_observe(const AudioMode *mode)
{
    unsigned period=mode->period_ticks;
    // The first edge can still be scheduled for the old stride. Bound
    // this acquisition separately. The following two measured intervals
    // must both match the new period in each direction.
    unsigned prior=parked_mode>=0 ? modes[parked_mode].period_ticks : modes[DMA48_128].period_ticks;
    unsigned timeout=5*period+(prior>period ? prior-period : 0);
    unsigned prev=alnk_banks(),last[2]={0},edges[2]={0};
    unsigned start=fm1_ticks();
    do {
        unsigned now=fm1_ticks(),banks=alnk_banks(),mask=prev^banks;
        if (!mask) continue;
        prev=banks;
        for (unsigned i=0;i<2;++i) if (mask&(1u<<i)) {
            unsigned dt=now-last[i];
            last[i]=now;
            if (++edges[i]>1) {
                if (!ac_period_ok(dt,period)) return AC_PERIOD;
            }
        }
        if (edges[RX]==edges[TX]) {
            int delta=last[TX]-last[RX];
            if (delta < -200 || delta > 280) return AC_PHASE;
            if (edges[TX]>=3) {
                const volatile int32_t *rx=jl_heap+AC_RING;
                unsigned wrong=0;
                for (unsigned i=0;i<AC_RING;i++) {
                    unsigned changed=rx[i]!=AC_TAG;
                    wrong|=changed!=(i<2*mode->words);
                }
                if (wrong) return AC_FOOTPRINT;
                if (!ac_zero(AC_RING)) return AC_TX;
                return AC_OK;
            }
        }
    } while (fm1_ticks()-start<timeout);
    return AC_TIMEOUT;
}

// Do not clear just one half of a split event. Attach just after a fresh
// TX boundary, with both hardware banks already corroborated above.
// Success leaves local IRQs excluded for the caller.
static int start_align(unsigned period)
{
    unsigned prev=alnk_banks(),begin=fm1_ticks(),last=begin;
    do {
        unsigned now=fm1_ticks(),banks=alnk_banks();
        if ((banks^prev)&2) {
            fm1_irq_off();
            if (fm1_ticks()-last<150) {
                while (fm1_ticks()-now<225) {}
                if (banks==alnk_banks()) {
                    return 1;
                }
            }
            fm1_irq_on();
        }
        prev=banks;
        last=now;
    } while (last-begin<3*period);
    return 0;
}
static int ac_attach(unsigned id)
{
    if (!start_align(modes[id].period_ticks)) return 0;
    reset_audio_epoch(id);
    parked_mode=-1;
    active_mode=id;
    alnk_clear_pending_pair();
    fm1_irq_attach(FM1_IRQ_ALNK0,isr_alnk0,3);
    fm1_irq_on();
    return 1;
}

static unsigned ac_resize(unsigned id)
{
    volatile uint16_t *channels=(volatile uint16_t *)0x12e04;
    if (!ac_eligible() || !alnk_wide || !worker_online() || worker_busy() ||
        amp_state!=AMP_READY || master.gain || master.target ||
        master.remaining || dma.silent_banks!=3 || !dma.mode ||
        dma.mode->rate!=48000 || modes[id].rate!=48000 ||
        (*channels&0x1111)!=0x11) return AC_STATE;
    if (!ac_zero(AC_RING)) return AC_TX;
    if (!alnk_stop_pair(dma.mode->period_ticks)) return AC_STOP;
    unsigned error=ac_program(modes[id].words);
    if (error) return error;
    // Both channels must see the same next sample. The reference stop
    // is TX+100 ticks. Avoid the next RX/TX strobe pair, ~499 ticks apart.
    // Clear while stopped. Keep the final critical section close to
    // TX+100 even on a cold XIP path (32 -> 8 showed a one-frame slip).
    alnk_clear_pending_pair();
    unsigned t=fm1_ticks();
    do {
        fm1_irq_off();
        unsigned elapsed=fm1_ticks()-ac_stopped_at;
        if (elapsed%499<50) {
            *channels|=0x11;
            dma_sync();
            fm1_irq_on();
            break;
        }
        fm1_irq_on();
    } while (fm1_ticks()-t<4000);
    if ((*channels&0x1111)!=0x11) return AC_ENABLE;
    error=ac_observe(&modes[id]);
    if (error) return error;
    unsigned faults=stats[id].faults;
    if (!ac_attach(id)) return AC_TIMEOUT;
    if (!wait_silent() || !AC_CHECKED() ||
        !ac_zero(AC_RING) || stats[id].faults!=faults) return AC_IRQ;
    return AC_OK;
}
