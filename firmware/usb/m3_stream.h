// SPDX-License-Identifier: MPL-2.0
// EP4 handling adapted from felucca-bsp usb.c, copyright (C) 2026
// Leo Kuroshita (@kurogedelic), Hügelton Instruments, and Kerem Kilic.
// EP4 DMA buffers and CSR handshakes follow the pinned Black Box BSP.
#if COMPUTE_WET
// TIMER5 owns ASRC input and publishes results. CPU1 never touches a stream, an
// endpoint register, or ALNK memory. Each bank carries its own stream epoch.
static struct {
    UsbAsrcBlock capture, playback;
    volatile unsigned done;
} usb_batch __attribute__((aligned(32)));

static void usb_render_batch(uint32_t unused)
{
    (void)unused;
    usb_filter_block(&usb_batch.capture);
    usb_filter_block(&usb_batch.playback);
    worker_sync();
    usb_batch.done = 1;
    worker_sync();
}

static void usb_finish_batch(void)
{
    usb_publish_block(&usb_audio.capture, &usb_batch.capture);
    usb_publish_block(&usb_audio.playback, &usb_batch.playback);
}

static int usb_worker_available(void)
{
#if COMPUTE_M7
    // A long IR has a deadline on the next phase even between mailbox jobs.
    if (nam_lane.reserved || nam_lane.owner || spl.long_on || spl.pending) return 0;
#endif
    return !wet.owner && !wet.inflight && worker_online() && !worker_busy();
}

static void usb_pump_asrc(void)
{
    // Discard queued samples and any old worker result after a real XRUN.
    if (usb_audio.capture.recover)
        usb_stream_set(&usb_audio.capture, usb_audio.capture.rate, usb_audio.capture.enabled);
    if (usb_audio.playback.recover)
        usb_stream_set(&usb_audio.playback, usb_audio.playback.rate, usb_audio.playback.enabled);
    if (usb_asrc_inflight) {
        worker_sync();
        if (!usb_batch.done && worker_busy()) return;
        worker_sync();
        // If the worker was retired mid-job, its immutable window can be retried.
        if (!usb_batch.done) usb_render_batch(0);
        usb_finish_batch();
        usb_asrc_inflight = 0;
    }

    if (adaptive_busy || !m3_available()) return;
    if (!usb_audio.capture.enabled && !usb_audio.playback.enabled) return;
    unsigned quantum = dma.mode->frames;
    int offload = quantum <= 48 && usb_worker_available();
    // Coalesced timer ticks can leave only one chance per DMA half.
    // A worker result would sit unpublished for another whole period.
    // DMA64/128 therefore publish synchronously, at most 2/3 FIR windows.
    for (unsigned left=quantum; ; left-=48) {
        usb_batch.capture.count = usb_batch.playback.count = 0;
        if (usb_audio.capture.enabled)
            usb_prepare(&usb_audio.capture, &usb_batch.capture,
                        usb_audio.clock.core_hz / usb_audio.capture.rate, offload, quantum);
        if (usb_audio.playback.enabled)
            usb_prepare(&usb_audio.playback, &usb_batch.playback,
                        usb_audio.playback.rate / usb_audio.clock.core_hz, offload, quantum);
        if (!(usb_batch.capture.count || usb_batch.playback.count)) return;
        if (offload) break;
        usb_finish_batch();
        if (left <= 48) return;
    }
    usb_batch.done = 0;
    // Serialize mailbox submission with the higher-priority ALNK dispatcher.
    // ALNK may have reserved the worker while TIMER5 prepared the batch.
    fm1_irq_off();
    if (usb_worker_available())
        usb_asrc_inflight = worker_submit(usb_render_batch, 0);
    fm1_irq_on();
    if (!usb_asrc_inflight) {
        usb_render_batch(0);
        usb_finish_batch();
    }
}
#endif

static volatile unsigned ep4_waiting;

#if COMPUTE_DUAL
// CPU0 only. IRQ9 (priority 4) can interrupt ALNK (3) and the ASRC part
// of TIMER5 (2). Never filter, submit jobs, negotiate or reset a stream in
// IRQ9. TIMER5 masks the SIE source while it owns CON1/INDEX. The SIE
// retains pending events across that handoff.
static struct {
    volatile unsigned armed, bus, tx, rx;
    volatile unsigned interrupts, timeouts, max_ticks, last_in, last_out;
    volatile unsigned sof, frames, sampled;
} ep4;

static void ep4_pause(void)
{
    if (ep4.armed) {
        fm1_usb_sie_irq(0);
        ep4.armed = 0;
    }
}

// One bounded SIE transaction. Keep the BSP's inter-command spacing. A
// failed read must never look like an idle TX buffer or a valid RX count.
// The slow poll owns retry and reconnect. Quench a stuck interrupt first.
static __attribute__((noinline)) int ep4_io(unsigned reg, int value)
{
    if (fm1_usb_sie_on()) {
        if (value < 0) fm1_usb_sie_rd_start(reg);
        else fm1_usb_sie_wr_start(reg, value);
        // CPU frequency and cache state change the number of polls per
        // microsecond. Check TIMER4 in small groups, with a second bound
        // even if the counter stops. Abort the IRQ at the first timeout.
        unsigned start = fm1_ticks();
        for (unsigned group=0; group<32; ++group) {
            for (unsigned i=0; i<16; ++i)
                if (fm1_usb_sie_done()) return value < 0 ? (int)fm1_usb_sie_data() : 0;
            if (fm1_ticks() - start >= 6 * FM1_TICKS_PER_US) break;
        }
    }
    ep4_pause();
    ++ep4.timeouts;
    return -1;
}
#else
static int ep4_io(unsigned reg, int value)
{
    if (value < 0) return sie_rd(reg);
    sie_wr(reg, value);
    return 0;
}
#endif

// The caller exclusively owns INDEX=4. Never modify the TX bank before
// TXPKTRDY clears. RX DMA has completed before the status/count reads.
static int ep4_capture(void)
{
    int csr = ep4_io(S_TXCSR1, -1);
    if (csr < 0) return -1;
    if (csr & 1) return 0;
    if (csr & 0x84) ++usb_missed_in;
    unsigned n = usb_capture_packet(&usb_audio, ep4tx);
    fm1_usb_ep4_send(ep4tx, n * 4);
    if (ep4_io(S_TXCSR1, 1) < 0) return -1;
#if COMPUTE_DUAL
    ep4.last_in = fm1_ticks();
#endif
    ++usb_audio.capture.packets;
    ep4_waiting = 0;
    return 1;
}

static int ep4_playback(int accept)
{
    int csr = ep4_io(S_RXCSR1, -1);
    if (csr < 0) return -1;
    if (!(csr & 1)) return 0;
    int high = ep4_io(S_RXCSR2, -1);
    if (high < 0) return -1;
    int low = ep4_io(S_RXCOUNT1, -1);
    if (low < 0) return -1;
    int top = ep4_io(S_RXCOUNT2, -1);
    if (top < 0) return -1;
    unsigned bytes = low | top << 8;
#if COMPUTE_DUAL
    ep4.last_out = fm1_ticks();
#endif
    // DMA can reuse the bank immediately after release. Stage only
    // validated data and commit once both writes are acknowledged.
    uint32_t packet[USB_MAX_FRAMES];
    int valid = !(csr & 8) && !(high & 1) && !(bytes % 4) && bytes <= UO_MAXP;
    fm1_usb_rx_sync();
    if (valid && accept)
        for (unsigned i=0; i<bytes/4; ++i) packet[i] = ep4rx[i];
    if (ep4_io(S_RXCSR1, (csr & ~0x6cu) | 0x10u) < 0 ||
        ep4_io(S_RXCSR2, high & ~1u) < 0) return -1;
    if (!valid || (csr & 4)) ++usb_bad_packets;
    if (valid) {
        if (accept) usb_push(&usb_audio.playback, packet, bytes / 4);
        ++usb_audio.playback.packets;
    }
    return 0;
}

#if COMPUTE_DUAL
static void ep4_event(void)
{
    if (!ep4.armed) return;
    ++ep4.interrupts;
    // Acknowledge read-to-clear bits exactly once, including events that
    // arrived at the same time as EP4. EP0, MIDI and bus events stay at P2.
    int bus = ep4_io(S_INTRUSB, -1);
    if (bus < 0) return;
    ep4.bus |= bus & 7;
    if (bus & 7) { ep4_pause(); return; }
    int tx = ep4_io(S_INTRTX1, -1);
    if (tx < 0) return;
    ep4.tx |= tx & ~16u;
    int rx = ep4_io(S_INTRRX1, -1);
    if (rx < 0) return;
    ep4.rx |= rx & ~16u;
    if (!usb.up || !usb.config || usb.suspended) { ep4_pause(); return; }
    if ((tx & 16) && uac.alt && usb_audio.capture.enabled && ep4_capture() < 0) return;
    if ((rx & 16) && uo.alt && ep4_playback(1) < 0) return;

    // Mail one coherent SOF / ALNK pair to the slow clock estimator.
    // Discard a torn frame at the byte rollover. No floating point here.
    if (!(ep4.interrupts & 15) && !ep4.sampled && !adaptive_busy && m3_available()) {
        int hi = ep4_io(S_FRAME2, -1);
        if (hi < 0) return;
        int lo = ep4_io(S_FRAME1, -1);
        if (lo < 0 || ep4_io(S_FRAME2, -1) != hi) return;
        ep4.sof = ((hi & 7) << 8) | lo;
        ep4.frames = dma.stats->events[RX] * dma.mode->frames;
        ep4.sampled = 1;
    }
}

void fm1_usb_ctrl_irq(void)
{
    unsigned start = fm1_ticks();
    ep4_event();
    unsigned elapsed = fm1_ticks() - start;
    if (elapsed > ep4.max_ticks) ep4.max_ticks = elapsed;
    // Nested time is already in the interrupted handler's wall interval.
    if (!cpu_in_alnk && !cpu_in_timer) cpu_timer_ticks += elapsed;
}

// Leave the SIE continuously available to EP4 on ordinary audio ticks.
// A preempted control poll must not be a periodic source of 1+ ms gaps.
static int ep4_streaming(void)
{
    // Read the pending bit without touching INDEX. A missed IRQ is
    // serviced on this tick even if the previous packet was recent.
    if (!ep4.armed || fm1_usb_sie_pending() || ep4.bus || ep4.tx || ep4.rx || usb.rx_pend ||
        mo_w != mo_r || so_w != so_r || adaptive_busy || parked_mode >= 0 ||
        !m3_available()) return 0;
    unsigned now = fm1_ticks();
    if ((uac.alt && now - ep4.last_in > 1250 * FM1_TICKS_PER_US) ||
        (uo.alt && now - ep4.last_out > 1250 * FM1_TICKS_PER_US)) return 0;
    if (ep4.sampled) {
        usb.frame = ep4.sof;
        usb.frame_same = 0;
        usb_clock_sample(&usb_audio.clock, usb.frame, ep4.frames);
        ep4.sampled = 0;
    }
    usb_pump_asrc();
    return 1;
}
#endif

static void uac_service(void)
{
    static unsigned online;
    unsigned audio_online = m3_available();
#if COMPUTE_ADAPTIVE
    // Keep servicing the endpoint FIFOs while the core drains/restarts.
    audio_online |= adaptive_busy;
#if COMPUTE_M7
    // A parked serializer is repeating drained banks. Keep established
    // alt settings and EP4 cadence until reset_audio_epoch retires the queues.
    // Do not admit a new stream or borrow CPU1 from a graph transaction.
    int parked=parked_mode>=0;
    audio_online |= parked && online;
#endif
#endif
    unsigned live = usb.up && usb.config && !usb.suspended && audio_online;
#if COMPUTE_ADAPTIVE
    // ALNK may already be parked when the host suspends or resumes.
    // Alternate settings survive the park, but only a live bus pins DMA.
    if (!live)
        adaptive_usb_request = usb.up && usb.config && !usb.suspended ?
            (uac.alt ? LOAD_IN : 0) | (uo.alt ? LOAD_OUT : 0) : 0;
#endif
    if (live != online) {
        if (!live && usb.up && (uac.alt || uo.alt)) {
            uac_ep4_reset();
            uo_ep4_reset();
        }
        online = live;
        uac_stream(uac.alt, live && uac.alt && m3_admit(m3_load() | LOAD_IN));
        uo_stream(uo.alt, live && uo.alt && m3_admit(m3_load() | LOAD_OUT));
        usb_audio.clock.anchored = 0;
        ep4_waiting = 0;
    }
    if (!live || !(uac.alt || uo.alt)) return;
    if (ep4_io(S_INDEX, 4) < 0) return;
    int accept = 1;
#if COMPUTE_ADAPTIVE && COMPUTE_M7
    accept = !parked;
#endif
    // Prime the first IN and retain a polling fallback for a lost IRQ.
    // Always check the CSR, including after a timeout or a stopped host.
    if (uac.alt && !usb_audio.capture.enabled && accept) {
        int csr = ep4_io(S_TXCSR1, -1);
        if (csr < 0) return;
        if (!(csr & 1) && m3_admit(m3_load() | LOAD_IN))
            usb_stream_set(&usb_audio.capture, usb_audio.capture.rate, 1);
    }
    if (uac.alt && usb_audio.capture.enabled) {
        int sent = ep4_capture();
        if (sent < 0) return;
        if (!sent && ep4_waiting < 40 && ++ep4_waiting == 40) {
            usb_stream_set(&usb_audio.capture, usb_audio.capture.rate, 0);
            ++usb_capture_stalls;
        }
    }
    if (uo.alt && ep4_playback(accept) < 0) return;
#if COMPUTE_DUAL
    if (accept && usb.up) {
        // Leave INDEX at 4 until the next control poll. No SIE accesses
        // below this point. ALNK may now span several host transactions.
        ep4.armed = 1;
        RING_PUBLISH();
        fm1_usb_sie_irq(1);
    }
#endif
#if COMPUTE_WET
    usb_pump_asrc();
#endif
}
