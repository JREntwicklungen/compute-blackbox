// SPDX-License-Identifier: GPL-3.0-only
// Keep the checked slice outside the loop frame. Reconstruct both pointers
// from the physical banks on every call, even after returning from LLFX.
static __attribute__((noinline)) unsigned dma_slice(Master *m,unsigned offset,unsigned expected_window)
{
    unsigned window=dma_window;
    unsigned words=(window & 0xffffu)>>2;
    if ((window>>16)!=(~window & 0xffffu) || window!=expected_window || words>SLOTS*MAX_FRAMES ||
        (words|offset)&1u || offset>=words)
        return dma_reject(DMA_CURSOR,0,0,words,offset,0);

    unsigned room=wet_slice_room();
    if (!room) return dma_reject(DMA_WET,0,0,words,offset,room);
    unsigned frames=(words-offset)/SLOTS;
    if (frames>EFFECT_FRAMES) frames=EFFECT_FRAMES;
    if (frames>room) frames=room;
    int32_t *rx=jl_heap+inactive_rx(words,window)+offset;
    int32_t *tx=jl_heap+(1-((window>>1)&1u))*words+offset;
    if (dma_diag_active()) {
        dma_history.data.window=window;
        dma_history.data.in_slice=offset+1;
    }
    if (admission_frame) admission_slice(m,rx,tx,frames);
    else m3_slice(m,rx,tx,frames*SLOTS);
    return frames*SLOTS;
}

#if COMPUTE_FAST_ALNK
// Only the first actual input is consumed. The first block of
// an admission warmup likewise advances once, using its original source.
// The ISR does not run LLFX until ownership returns in wait_silent().
static __attribute__((noinline)) int startup_dsp(StartPair *p)
{
    int32_t tx[EFFECT_FRAMES*SLOTS]={0};
    unsigned frames=dma.mode->frames;
    if (!frames || frames>32) return 0;
    for (unsigned at=0;at<frames;) {
        unsigned room=wet_slice_room(),n=frames-at;
        if (!room || master.gain || master.target || master.remaining) return 0;
        if (n>room) n=room;
        if (n>EFFECT_FRAMES) n=EFFECT_FRAMES;
        if (admission_frame) admission_slice(&master,p->rx+SLOTS*at,tx,n);
        else m3_slice(&master,p->rx+SLOTS*at,tx,n*SLOTS);
        for (unsigned i=0;i<n*SLOTS;++i) if (tx[i]) return 0;
        at+=n;
    }
    return 1;
}

static __attribute__((noinline)) int startup_capture(StartPair *p,Master *m,
        const int32_t *rx,int32_t *tx,unsigned words)
{
    if (m->gain || m->remaining || m->target || words>32*SLOTS || words!=dma.mode->words) return 0;
    for (unsigned i=0;i<words;++i) if (tx[i]) return 0;
    if (p->ready==START_PUBLISH) {
        // The pair may have arrived while the complete route was being
        // published. Both banks are already silent. Leave this one alone
        // and give the following DSP invocation a fresh period.
        p->ready=2;
    } else if (!p->ready) {
        memcpy(p->rx,rx,words*sizeof *rx);
        dma_sync();
        p->ready=1;
    }
    return 1;
}
#endif

int m3_dma_transfer(Master *m,const int32_t *rx,int32_t *tx,unsigned words)
{
    unsigned window=dma_window;
    if ((window>>16)!=(~window & 0xffffu) || words!=((window & 0xffffu)>>2) ||
        !words || words>SLOTS*MAX_FRAMES || (words&1u) ||
        rx!=jl_heap+inactive_rx(words,window) || tx!=jl_heap+(1-((window>>1)&1u))*words)
        return dma_reject(DMA_ENTRY,rx,tx,words,0,0);

#if COMPUTE_FAST_ALNK
    StartPair *first=start_pair;
    if (__builtin_expect(first!=0,0) && first->ready!=2)
        return startup_capture(first,m,rx,tx,words);
#endif
    for (unsigned offset=0;offset!=words;) {
        unsigned n=dma_slice(m,offset,window);
        if (!n) return 0;
        if (offset>=words || n>words-offset || n>EFFECT_FRAMES*SLOTS || (n&1u))
            return dma_reject(DMA_CURSOR,0,0,words,offset,n);
        offset+=n;
    }
    if (dma_diag_active()) {
        dma_history.data.in_slice=0;
        ++dma_history.data.completed;
    }
    return 1;
}
