// SPDX-License-Identifier: GPL-3.0-only
#include "gate.h"
#include "tuner.h"
#include "asrc.h"

#if COMPUTE_M4
#include "effect_route.h"
static EffectRoute guitar_route;
enum { LOAD_EFFECTS = 32 };
#else
enum { LOAD_EFFECTS = 0 };
#endif

#if COMPUTE_M7
#include "llfx.h"
#include "master_eq.h"
#include "aux_audio.h"
#include "usb_flex_routing.h"
// Zero preserves legacy routing. Only foreground publishes while streams are idle.
static uint8_t usb_flex_global;
// ALNK requests isolation. TIMER5 owns stream reset and rearming.
static volatile uint8_t usb_fault_hold;
// Pre and post cannot own the fallback simultaneously.
static UsbFlexFade usb_flex_fade_state;
static uint8_t usb_fade_post;
static LlfxAuxAudio aux_slice;
static int32_t aux_pcm[2][2*EFFECT_FRAMES];
static unsigned fx_aux_routes(void);
// Foreground requests listening and an optional fade. The callback owns attenuation and
// timestamps onsets before any in-place gate or LLFX processing.
static struct {
    volatile unsigned mode, pending;
    uint32_t start_frame;
    volatile uint32_t onset_frame;
    unsigned attenuation;
} auto_tap __attribute__((section(".noinit")));

enum { AUTO_LISTEN=1, AUTO_RAMP=2, AUTO_FADE=512 }; // 10.7 ms at 48 kHz
static __attribute__((noinline)) void auto_tap_fade(const int32_t *src,int32_t *dst,unsigned frames)
{
    unsigned target=(auto_tap.mode & AUTO_LISTEN) ? AUTO_FADE : 0;
    unsigned attenuation=auto_tap.attenuation;
    for (unsigned i=0;i<frames;++i) {
        attenuation+=(attenuation<target)-(attenuation>target);
        int gain=AUTO_FADE-attenuation;
        for (unsigned ch=0;ch<2;++ch) {
            int v=pcm24(src[2*i+ch]);
            // Split PCM24 before multiplying to keep the product in 32 bits.
            dst[2*i+ch]=(v>>9)*gain+((v&511)*gain>>9);
        }
    }
    auto_tap.attenuation=attenuation;
    if (!attenuation && !target) auto_tap.mode=0;
}
// Scoped to the CPU0 route invocation in this IRQ.
// The validated RX half stays disjoint from all Gate and LLFX output buffers.
static const int32_t *raw_input_slice;
static int32_t tuner_output_last[2];
static uint8_t input_onset;
static void fx_input_attack(const int32_t *raw,unsigned frames,unsigned listeners);
// Nonzero only during the muted admission trial. The trial uses varied
// input even when the instrument is silent and leaves no synthetic tail.
static volatile unsigned admission_frame;
enum { PROBE_SIGNAL_FRAMES=256 };
static const int32_t *admission_signal;
enum { CLOCK_BEAT = 60 * 48000 };
static unsigned master_bpm=LLFX_DEFAULT_BPM;
static volatile uint32_t clock_frame, clock_phase;
#endif
static SmartGate gate;
static unsigned tuning, reamp, send_gated;
#if COMPUTE_M7
enum { SEND_RAW, SEND_GATE, SEND_OUTPUT, SEND_DI_WET };
enum { RETURN_OFF, RETURN_INPUT, RETURN_OUTPUT };
static uint8_t usb_return;
#endif
static Tuner tuner;
static UsbAudio usb_audio;
#if COMPUTE_WET
// TIMER5 publishes this with IRQs masked. ALNK can observe an ASRC job
// submitted just before a foreground transition to a NAM graph.
// TIMER5 owns ASRC input and publishes results. CPU1 never touches a stream, an
// endpoint register, or ALNK memory. Each bank carries its own stream epoch.
static struct {
    UsbAsrcBlock capture, playback;
    volatile unsigned done, inflight;
    unsigned cpu0_batches, cpu1_batches;
} usb_batch __attribute__((aligned(32)));
#endif
// Audio callback owns the fade. Its 0..128 level fits signed 24-bit PCM
// multiplication in int32_t and reaches both endpoints exactly.
static int tuner_level = RAMP_FRAMES;
static int32_t tuner_scale(int32_t sample, int level)
{
    return pcm24(sample) * level / RAMP_FRAMES;
}

enum { LOAD_GATE = 1, LOAD_TUNER = 2, LOAD_IN = 4, LOAD_OUT = 8, LOAD_REAMP = 16 };
enum { LOAD_INPUT_MIX=64, LOAD_OUTPUT_MIX=128, LOAD_SEND_OUTPUT=256,
       LOAD_FLEX_CAPTURE=512, LOAD_FLEX_RETURN=1024,
       LOAD_USB_ROUTES=LOAD_INPUT_MIX|LOAD_OUTPUT_MIX|LOAD_SEND_OUTPUT|LOAD_FLEX_CAPTURE|LOAD_FLEX_RETURN };
#if COMPUTE_ADAPTIVE
#if COMPUTE_M7
static unsigned usb_services_for(unsigned load,unsigned send,unsigned ret)
{
    if (load&LOAD_IN) {
        if (usb_flex_global_enabled(usb_flex_global)) load|=LOAD_FLEX_CAPTURE;
        else if (send>=SEND_OUTPUT) load|=LOAD_SEND_OUTPUT;
    }
    if (load&LOAD_OUT) {
        if (usb_flex_global_enabled(usb_flex_global)) load|=LOAD_FLEX_RETURN;
        else load|=ret==RETURN_INPUT ? LOAD_INPUT_MIX : ret==RETURN_OUTPUT ? LOAD_OUTPUT_MIX : 0;
    }
    return load;
}
static unsigned usb_services(unsigned load) { return usb_services_for(load,send_gated,usb_return); }
#else
static unsigned usb_services(unsigned load) { return load; }
#endif
// Only the foreground commits services. USB can request a new alternate
// setting from TIMER5 while a graph transaction is draining the old route.
static unsigned adaptive_services;
static volatile unsigned adaptive_usb_request;
static int adaptive_admit(unsigned services);
static volatile int adaptive_busy;
static void adaptive_reset_usb_epoch(void)
{
    usb_audio.clock.anchored = 0;
    if (!usb_audio.capture.enabled) usb_audio.cadence = 0;
    UsbStream *streams[] = {&usb_audio.capture, &usb_audio.playback};
    for (unsigned i = 0; i < 2; ++i)
        usb_stream_set(streams[i], streams[i]->rate, streams[i]->enabled);
}
#else
static volatile unsigned m3_response[32 + LOAD_EFFECTS];
#endif
static unsigned processed_load;

static unsigned m3_load(void)
{
    unsigned load = 0;
#if COMPUTE_M4
    if (guitar_route.count || guitar_route.scratch) load = LOAD_EFFECTS;
#endif
    return load | (gate.enabled ? LOAD_GATE : 0) | (tuning ? LOAD_TUNER : 0) |
           (usb_audio.capture.enabled ? LOAD_IN : 0) |
           (usb_audio.playback.enabled ? LOAD_OUT : 0) | (reamp ? LOAD_REAMP : 0);
}
static int m3_available(void)
{
    return
#if !COMPUTE_ADAPTIVE
           active_mode == BOOT_MODE &&
#endif
           active_mode >= 0 && dma.mode && dma.mode->rate == 48000 &&
#if COMPUTE_ADAPTIVE
           active_mode < MODE_COUNT;
#elif COMPUTE_M5
           (dma.mode->frames == 16 || dma.mode->frames == 32 || dma.mode->frames == 64);
#else
           dma.mode->frames == 16;
#endif
}

// Experimental admission. A known over-budget response rejects reactivation;
// physical boundary timing and qualification are tracked independently by M2.
static int m3_admit(unsigned load)
{
#if COMPUTE_ADAPTIVE
    return (m3_available() || adaptive_busy) && adaptive_admit(load);
#else
    return m3_available() && m3_response[load] <= dma.mode->period_ticks * 7 / 10;
#endif
}

static void m3_record_response(unsigned ticks)
{
#if COMPUTE_ADAPTIVE
    (void)ticks; // The adaptive profile observes the complete paired IRQ below the SDK.
#else
    if (ticks > m3_response[processed_load]) m3_response[processed_load] = ticks;
#endif
}

#if COMPUTE_WET
static unsigned wet_slice_room(void);
static int wet_returns_active(void);
static const int32_t *wet_finish(const int32_t *dry, int32_t *tx, unsigned frames, int guitar);
#endif

#if COMPUTE_M7
// Dezipper bypass and scene changes in the processed-minus-input
// signal. The dry input continues sample-for-sample and DSP runs only once.
enum { SCENE_RAMP_SHIFT=7, SCENE_RAMP_FRAMES=1<<SCENE_RAMP_SHIFT };
static int scene_arm, scene_left;
static int32_t scene_last[2], scene_delta[2];

static __attribute__((noinline,minsize)) void scene_correct(const int32_t *input, const int32_t *mix,
                                                               int32_t *out, unsigned frames)
{
    if (scene_arm) {
        for (unsigned ch=0; ch<2; ++ch)
            scene_delta[ch]=scene_last[ch]-(mix==input ? 0 : mix[ch]-pcm24(input[ch]));
        scene_arm=0;
        scene_left=SCENE_RAMP_FRAMES;
    }
    for (unsigned i=0; i<frames; ++i) {
        for (unsigned ch=0; ch<2; ++ch) {
            unsigned j=i*2+ch;
            int delta=scene_delta[ch];
            // Split the signed product into whole and fractional parts so
            // headroom samples can ramp without 64-bit multiplication.
            int correction=(delta>>SCENE_RAMP_SHIFT)*scene_left +
                           ((delta&(SCENE_RAMP_FRAMES-1))*scene_left>>SCENE_RAMP_SHIFT);
            int x=(mix==input ? pcm24(mix[j]) : mix[j])+correction;
            out[j]=x>=LLFX_BUS_FS ? LLFX_BUS_FS-1 : x < -LLFX_BUS_FS ? -LLFX_BUS_FS : x;
        }
        if (scene_left) --scene_left;
    }
}

static const int32_t *scene_transition(const int32_t *input, const int32_t *mix, int32_t *out, unsigned frames)
{
    if (scene_arm || scene_left) {
        scene_correct(input,mix,out,frames);
        mix=out;
    }
    // Decide the bypass case once for the stereo pair. No sample reads
    // are necessary when the processed-minus-input signal is zero.
    if (mix==input) {
        scene_last[0]=scene_last[1]=0;
    } else {
        unsigned last=2*frames-2;
        scene_last[0]=mix[last]-pcm24(input[last]);
        scene_last[1]=mix[last+1]-pcm24(input[last+1]);
    }
    return mix;
}

// CPU0 only. A negative count disables the detector until a scene needs saving.
enum { LLP_QUIET_FRAMES = 3 * 48000, LLP_MAX_QUIET = 48 * 65535 + 2 * 128 };
static volatile int llp_quiet_frames = -1;
// Zero outside Keep Last State's pending window. Legacy scene persistence
// retains its original threshold.
static unsigned llp_work_quiet_limit;
static volatile unsigned llp_work_parking;

static void llp_observe_audio(const int32_t *input, const int32_t *mix, unsigned words)
{
    if (llp_quiet_frames < 0) return;
    int limit=llp_work_quiet_limit ? llp_work_quiet_limit : 512;
    for (unsigned i=0; i<words; ++i) {
        int a=pcm24(input[i]), b=mix==input ? a : mix[i];
        if (a < -limit || a > limit || b < -limit || b > limit) {
            llp_quiet_frames=0;
            return;
        }
    }
    if (llp_quiet_frames < LLP_MAX_QUIET) llp_quiet_frames += words/2;
}
#endif

static inline __attribute__((always_inline)) void usb_send_pcm(
    const int32_t *src,uint32_t *packet,unsigned frames,int headroom)
{
    for (unsigned i=0;i<frames;++i) {
        int32_t left=src[2*i], right=src[2*i+1];
        if (headroom) { left=audio_clip24(left); right=audio_clip24(right); }
        packet[i]=(uint16_t)(left>>8) | (uint32_t)(uint16_t)(right>>8)<<16;
    }
    usb_push(&usb_audio.capture,packet,frames);
}

#if COMPUTE_M7
// OUTPUT keeps stereo; DI + WET selects the physical left/mono chain
// signal for USB channel 2, before USB output monitoring and Master gain.
// Select sources once per slice. Native ADC words need only PCM16 packing.
static __attribute__((noinline,minsize)) void usb_send_output(
    const int32_t *raw,const int32_t *wet,uint32_t *packet,unsigned frames,int headroom,unsigned di)
{
    // di is a boolean, not a nullable source pointer. Avoid the redundant
    // null selection seen in the native usb_output disassembly.
    const int32_t *left=wet, *right=wet+1;
    if (di) {
        left=raw;
        right=wet+AUDIO_OUT_MONO;
    }
    for (unsigned i=0;i<frames;++i) {
        int32_t l=left[2*i], r=right[2*i];
        if (headroom) {
            if (!di) l=audio_clip24(l);
            r=audio_clip24(r);
        }
        packet[i]=(uint16_t)(l>>8) | (uint32_t)(uint16_t)(r>>8)<<16;
    }
    usb_push(&usb_audio.capture,packet,frames);
}

static __attribute__((noinline,section(".xip_cold"))) const int32_t *usb_mix_pcm(
    const int32_t *src,int32_t *tx,uint32_t *packet,unsigned frames,int input)
{
    if (!usb_take_ready(&usb_audio.playback,packet,frames)) return src;
    for (unsigned i=0;i<frames;++i) {
        // Only DMA words require sign extension. Keep the processed
        // signal's headroom until the physical Master applies gain.
        int32_t left=src[2*i], right=src[2*i+1];
        if (src!=tx) { left=pcm24(left); right=pcm24(right); }
        left+=(int16_t)packet[i]*256;
        right+=(int16_t)(packet[i]>>16)*256;
        // Preserve the EQ bound through the largest Master gain.
        const int hi=input ? 8388607 : 536870912;
        const int lo=input ? -8388608 : -536870912;
        tx[2*i]=left>hi ? hi : left<lo ? lo : left;
        tx[2*i+1]=right>hi ? hi : right<lo ? lo : right;
    }
    return tx;
}

#endif

#if COMPUTE_M7
// A removed owner needs one final update to invalidate queues and clear
// the slice. With no prior or current owner the slice stays empty.
static __attribute__((noinline)) unsigned update_aux(void **previous)
{
    // An active AUX owner takes priority per direction.
    static unsigned xruns[2];
    unsigned routes=0;
    if ((guitar_route.aux[0] || guitar_route.aux[1]) &&
        (processed_load & (LOAD_EFFECTS|LOAD_REAMP|LOAD_TUNER))==LOAD_EFFECTS)
        routes=fx_aux_routes();
    if (routes || previous[0] || previous[1]) {
        for (unsigned j=0;j<2;++j) {
            UsbStream *stream=j ? &usb_audio.playback : &usb_audio.capture;
            void *owner=routes & (1u<<j) ? guitar_route.aux[j] : NULL;
            if ((owner!=previous[j] || (owner && xruns[j]!=stream->overruns)) && stream->enabled)
                stream->recover=1; // TIMER5 invalidates both queues and outstanding CPU1 jobs
            xruns[j]=stream->overruns;
            previous[j]=owner;
        }
    }
    aux_slice.send=(routes&1) && (processed_load&LOAD_IN) && !usb_audio.capture.recover ?
        aux_pcm[0] : NULL;
    aux_slice.send_valid=aux_slice.send && usb_audio.capture.playing;
    aux_slice.input=NULL;
    return routes;
}

// Only enter these routines for live streams or the tail of a fallback
// fade. The inactive analog graph never needs a USB packet or tap plan.
typedef struct {
    uint32_t packet[EFFECT_FRAMES];
    const int32_t *gate;
    uint8_t native, capture, fallback;
} UsbSlice;

static __attribute__((noinline,minsize)) const int32_t *usb_before_graph(
    UsbSlice *u,const int32_t *raw,const int32_t *rx,int32_t *tx,unsigned frames,unsigned routes)
{
    uint32_t *packet=u->packet;
    unsigned words=frames*2;
    unsigned flex=(processed_load&(LOAD_IN|LOAD_FLEX_CAPTURE))==(LOAD_IN|LOAD_FLEX_CAPTURE) &&
                  usb_flex_global_enabled(usb_flex_global);
    unsigned flex_ret=(processed_load&(LOAD_OUT|LOAD_FLEX_RETURN))==(LOAD_OUT|LOAD_FLEX_RETURN) &&
        usb_flex_global_enabled(usb_flex_global) && !(processed_load&LOAD_REAMP);
    unsigned ret_mode=usb_flex_global_return(usb_flex_global);
    unsigned post=usb_flex_global_post(usb_flex_global);
    unsigned selected_send=0;
    const int32_t *gate_tap=raw;
    unsigned flex_native=1u<<USB_FLEX_CH_DI;
    // Equivalent routes share one pre-Master packer. Keep Flex semantics
    // when an insert owns Send, or tuner/reamp needs an early snapshot.
    unsigned late=0;
    if ((processed_load&LOAD_IN) && !(routes&1)) {
        if (flex && !(processed_load&(LOAD_REAMP|LOAD_TUNER)) &&
            (usb_flex_global&15)==(USB_FLEX_CH_DI|(USB_FLEX_CH_OUTPUT<<2))) {
            late=SEND_DI_WET;
            flex=0;
        } else if (!flex && (processed_load&LOAD_SEND_OUTPUT))
            late=send_gated==SEND_DI_WET ? SEND_DI_WET : SEND_OUTPUT;
    }
    unsigned early=flex && (processed_load&(LOAD_REAMP|LOAD_TUNER));
    if (early) {
        // Reamp bypasses the graph. Never echo its playback as Output
        // or Post Send. Tuner silences both USB capture slots.
        if (processed_load&LOAD_TUNER)
            for (unsigned i=0;i<frames;++i) packet[i]=0;
        else usb_flex_global_pack(packet,frames,usb_flex_global,raw,rx,rx,rx,15);
        usb_push(&usb_audio.capture,packet,frames);
    } else if (flex) {
        unsigned l=usb_flex_global_channel(usb_flex_global,0);
        unsigned r=usb_flex_global_channel(usb_flex_global,1);
        unsigned send=l==USB_FLEX_CH_SEND || r==USB_FLEX_CH_SEND;
        selected_send=send;
        unsigned gate_needed=l==USB_FLEX_CH_GATE || r==USB_FLEX_CH_GATE ||
            (send && !(routes&1) && !usb_flex_global_post(usb_flex_global));
        if (!send) { aux_slice.send=NULL; aux_slice.send_valid=0; }
        if (gate_needed && rx!=raw) {
            // With a live AUX Send the only possible pair is Gate + Send
            // (both mono). Defer that snapshot until playback is unpacked.
            gate_tap=aux_slice.send ? NULL : aux_pcm[0];
            if (gate_tap)
                for (unsigned i=0;i<words;++i) aux_pcm[0][i]=rx[i];
        } else flex_native|=1u<<USB_FLEX_CH_GATE;
    }
    // The automatic loop is recording-safe: a selected, running Send
    // and an actual return packet are required to replace local audio.
    unsigned fallback=flex_ret && !routes && selected_send &&
        usb_audio.capture.playing && !usb_audio.capture.recover &&
        ret_mode!=USB_FLEX_RETURN_OFF && !(processed_load&LOAD_TUNER);
    // Never leave an old boundary fading into an active explicit insert,
    // a different boundary, legacy mode, reamp or tuner.
    if (post!=usb_fade_post || !usb_flex_global_enabled(usb_flex_global) ||
        routes || (processed_load&(LOAD_REAMP|LOAD_TUNER)))
        usb_flex_fade_state.blend=0;
    usb_fade_post=post;
    unsigned fallback_ready=0;
    if (late && (processed_load&LOAD_REAMP)) {
        // Snapshot the guitar before playback replaces it.
        usb_send_output(raw,rx,packet,frames,rx==tx,late==SEND_DI_WET);
        late=0;
    } else if (!flex && !(routes&1) && !late && (processed_load&LOAD_IN))
        usb_send_pcm(send_gated ? rx : raw,packet,frames,0);
    if (processed_load & LOAD_OUT) {
        if (flex_ret && !(routes&2)) {
            if (!fallback || !post) {
                fallback_ready=usb_take_ready(&usb_audio.playback, fallback ? packet : NULL,frames) && fallback;
            }
        } else if (routes&2) {
            if (usb_take_ready(&usb_audio.playback,packet,frames)) {
                if (usb_flex_unpack_return(aux_pcm[1],packet,frames,
                                            flex_ret ? ret_mode : USB_FLEX_RETURN_STEREO))
                    aux_slice.input=aux_pcm[1];
            }
        } else if ((processed_load&(LOAD_INPUT_MIX|LOAD_REAMP))==LOAD_INPUT_MIX)
            rx=usb_mix_pcm(rx,tx,packet,frames,1);
        else if ((processed_load&LOAD_REAMP) || !(processed_load&LOAD_OUTPUT_MIX))
            usb_take_ready(&usb_audio.playback, processed_load & LOAD_REAMP ? packet : NULL,frames);
    }
    // A live Send excludes fallback and reamp. The return is already
    // in aux_pcm[1], so packet can hold mono Post Gate across the graph.
    if (!gate_tap)
        for (unsigned i=0;i<frames;++i) packet[i]=(uint16_t)(rx[2*i]>>8);
    if (!post && (fallback_ready || usb_flex_fade_state.blend)) {
        usb_flex_fade(&usb_flex_fade_state,rx,tx,fallback_ready ? packet : NULL,
                      frames,ret_mode,rx==raw);
        rx=tx;
    }
    u->gate=gate_tap;
    u->native=flex_native;
    u->capture=late ? late : (flex && !early);
    u->fallback=fallback;
    return rx;
}

static __attribute__((noinline,minsize)) const int32_t *usb_after_graph(
    UsbSlice *u,const int32_t *raw,const int32_t *rx,int32_t *tx,unsigned frames,unsigned routes)
{
    uint32_t *packet=u->packet;
    const int32_t *gate_tap=u->gate;
    unsigned flex_native=u->native, fallback=u->fallback;
    unsigned ret_mode=usb_flex_global_return(usb_flex_global);
    unsigned post=usb_flex_global_post(usb_flex_global);
    // Tap before monitoring and analog volume. Reuse packet only after
    // capture has copied it, so duplex never loops the monitor into SEND.
    if (u->capture>=SEND_OUTPUT) {
        usb_send_output(raw,rx,packet,frames,rx==tx,u->capture==SEND_DI_WET);
    } else if (u->capture) {
        const int32_t *send=NULL;
        if (routes&1) send=aux_slice.send;
        else if (usb_flex_global_post(usb_flex_global)) {
            send=rx;
            if (rx!=tx) flex_native|=1u<<USB_FLEX_CH_SEND;
        } else {
            send=gate_tap;
            if (gate_tap==raw) flex_native|=1u<<USB_FLEX_CH_SEND;
        }
        if (rx!=tx) flex_native|=1u<<USB_FLEX_CH_OUTPUT;
        if (!gate_tap) {
            unsigned gate_left=usb_flex_global_channel(usb_flex_global,0)==USB_FLEX_CH_GATE;
            for (unsigned i=0;i<frames;++i) {
                uint32_t mono=(uint16_t)(audio_clip24(send[2*i])>>8);
                packet[i]=gate_left ? packet[i] | (mono<<16) : mono | (packet[i]<<16);
            }
        } else usb_flex_global_pack(packet,frames,usb_flex_global,raw,send,rx,gate_tap,flex_native);
        usb_push(&usb_audio.capture,packet,frames);
    }
    // Post loop must capture before consuming its return, never feed
    // the returned sample straight back into the same USB Send.
    if (post) {
        unsigned ready=fallback && usb_take_ready(&usb_audio.playback,packet,frames);
        if (ready || usb_flex_fade_state.blend) {
            usb_flex_fade(&usb_flex_fade_state,rx,tx,ready ? packet : NULL,
                          frames,ret_mode,rx!=tx);
            rx=tx;
        }
    }
    if ((processed_load&(LOAD_OUT|LOAD_OUTPUT_MIX|LOAD_REAMP))==(LOAD_OUT|LOAD_OUTPUT_MIX) && !(routes&2))
        return usb_mix_pcm(rx,tx,packet,frames,0);
    return rx;
}

// Both the tuner and the admission pass read at most one stereo slice.
static const int32_t slice_silence[2*EFFECT_FRAMES];
#endif
#if COMPUTE_BLE
__attribute__((noinline,aligned(32)))
#endif
static void m3_slice(Master *m, const int32_t *rx, int32_t *tx, unsigned words)
{
    unsigned frames = words / 2;
    const int32_t *raw = rx;
#if COMPUTE_ADAPTIVE
    // Reamp off can make a previously skipped effect route expensive. Keep
    // the committed output route until that request has been budgeted.
    processed_load = adaptive_services;
#if COMPUTE_M7
    if (tuning) processed_load |= LOAD_TUNER;
#endif
    if (!usb_audio.capture.enabled) processed_load &= ~LOAD_IN;
    if (!usb_audio.playback.enabled) processed_load &= ~LOAD_OUT;
    if (guitar_route.count || guitar_route.scratch) processed_load |= LOAD_EFFECTS;
#else
    processed_load = m3_available() ? m3_load() : 0;
#endif
#if COMPUTE_M7
    const int32_t *instrument=processed_load & LOAD_TUNER ? slice_silence : raw;
    unsigned listeners=(processed_load & LOAD_REAMP) ? 0 : guitar_route.attack_listeners;
    unsigned auto_mode=auto_tap.mode;
    if (listeners | input_onset | (auto_mode & AUTO_LISTEN)) fx_input_attack(instrument,frames,listeners);
#endif
    int target = processed_load & LOAD_TUNER ? 0 : RAMP_FRAMES;
    if (processed_load & LOAD_TUNER) tuner_tap(&tuner, raw, frames);
    if (processed_load & LOAD_GATE) {
        gate_process(&gate, raw, raw, tx, frames);
        rx = tx;
    }
#if COMPUTE_M7
    static void *previous[2];
    unsigned routes=0;
    if (guitar_route.aux[0] || guitar_route.aux[1] || previous[0] || previous[1])
        routes=update_aux(previous);
    UsbSlice slice;
    unsigned usb_active=(processed_load&(LOAD_IN|LOAD_OUT)) ||
        usb_flex_fade_state.blend;
    if (usb_active) rx=usb_before_graph(&slice,raw,rx,tx,frames,routes);
    uint32_t *packet=slice.packet;
#else
    uint32_t packet[16];
    if (processed_load & LOAD_IN)
        usb_send_pcm(send_gated ? rx : raw,packet,frames,0);
    if (processed_load & LOAD_OUT)
#if COMPUTE_WET
        usb_take_ready(&usb_audio.playback, processed_load & LOAD_REAMP ? packet : 0, frames);
#else
        usb_convert(&usb_audio.playback, packet, frames,
                    usb_audio.playback.rate / usb_audio.clock.core_hz);
#endif
#endif
#if COMPUTE_M7
    if ((auto_mode & AUTO_RAMP) && !(processed_load & LOAD_REAMP)) {
        auto_tap_fade(rx,tx,frames);
        rx=tx;
    }
    if (processed_load & LOAD_TUNER) rx=slice_silence;
#endif
    if (processed_load & LOAD_REAMP) {
        for (unsigned i = 0; i < frames; ++i) {
            uint32_t v = processed_load & LOAD_OUT ? packet[i] : 0;
            tx[2*i] = (int16_t)v * 256;
            tx[2*i+1] = (int16_t)(v >> 16) * 256;
        }
        rx = tx;
    }
#if COMPUTE_M4
    else if (processed_load & LOAD_EFFECTS) {
#if COMPUTE_M7
        if (guitar_route.raw_input) {
            raw_input_slice=instrument;
            effect_chain_process(&guitar_route,rx,tx,frames);
            raw_input_slice=NULL;
        } else effect_chain_process(&guitar_route,rx,tx,frames);
#else
        effect_route_process(&guitar_route, rx, tx, frames);
#endif
        rx = tx;
    }
#endif
#if COMPUTE_WET
    // Detached tails can be the first processor to consume the raw DMA words.
    if (rx==raw && wet_returns_active()) {
        for (unsigned i=0;i<words;++i) tx[i]=pcm24(raw[i]);
        rx=tx;
    }
    rx = wet_finish(rx, tx, frames, !(processed_load & LOAD_REAMP));
#endif
#if COMPUTE_M7
    if (usb_active && aux_slice.send && !slice.capture) usb_send_pcm(aux_pcm[0],packet,frames,0);
    rx=scene_transition(raw,rx,tx,frames);
    llp_observe_audio(raw, rx, words);
    if ((master_eq_request != master_eq_applied || eq_active(&master_eq)) && !admission_frame)
        rx=master_eq_process(rx,tx,frames,rx==raw);
    if (usb_active) rx=usb_after_graph(&slice,raw,rx,tx,frames,routes);
#endif
    // Fade after route selection so the physical outputs also mute during monitoring.
    // Master still tracks knob movements and detects clipping on the audible signal.
#if COMPUTE_M7
    // The graph receives silence immediately. Fade from its previous output
    // sample so cutting its input or muting a generator cannot add a step.
    if (target) {
        int32_t left=rx[words-2], right=rx[words-1];
        if (rx==raw) { left=pcm24(left); right=pcm24(right); }
        tuner_output_last[0]=left;
        tuner_output_last[1]=right;
    }
#endif
    if (!target || tuner_level != RAMP_FRAMES) {
        // Only a fade needs its direction. The steady audio path does not.
        int step = target ? 1 : -1;
        if (!tuner_level && !target) {
            for (unsigned i = 0; i < words; ++i) tx[i] = 0;
        } else {
#if COMPUTE_M7
            int native=target && rx==raw;
#endif
            for (unsigned i = 0; i < words; i += 2) {
                if (tuner_level != target) tuner_level += step;
#if COMPUTE_M7
                const int32_t *source=target ? rx+i : tuner_output_last;
                for (unsigned ch=0;ch<2;++ch) {
                    int sample=native ? pcm24(source[ch]) : source[ch];
                    tx[i+ch]=(int)((int64_t)sample*tuner_level/RAMP_FRAMES);
                }
#else
                const int32_t *source=rx+i;
                tx[i] = tuner_scale(source[0], tuner_level);
                tx[i+1] = tuner_scale(source[1], tuner_level);
#endif
            }
        }
        rx = tx;
    }
#if COMPUTE_WET || COMPUTE_M7
    if (rx==tx) graph_transfer(m,tx,words);
    else
#endif
    raw_transfer(m, rx, tx, words);
#if COMPUTE_M7
    clock_frame+=frames;
    unsigned phase=clock_phase+frames*master_bpm;
    clock_phase=phase>=CLOCK_BEAT ? phase-CLOCK_BEAT : phase;
#endif
}

#if COMPUTE_M7
static __attribute__((noinline)) void admission_slice(Master *m,int32_t *tx,unsigned frames)
{
    unsigned first=admission_frame-1;
    unsigned offset=(first+(first>>11)*31) & (PROBE_SIGNAL_FRAMES-1);
    admission_frame+=frames;
    m3_slice(m,admission_signal ? admission_signal+2*offset : slice_silence,tx,frames*2);
}
#endif

#if COMPUTE_BLE
#include "dma_slices.h"
#else
void m3_transfer(Master *m, const int32_t *rx, int32_t *tx, unsigned words)
{
#if COMPUTE_WET
    while (words) {
        unsigned frames = words/2, room = wet_slice_room();
        if (!frames || !room) return;
        if (frames > EFFECT_FRAMES) frames = EFFECT_FRAMES;
        if (frames > room) frames = room;
#if COMPUTE_M7
        if (admission_frame) admission_slice(m,tx,frames);
        else
#endif
        m3_slice(m, rx, tx, frames*2);
        rx += frames*2;
        tx += frames*2;
        words -= frames*2;
    }
    return;
#elif COMPUTE_M5
    // Preserve the LLFX ABI and the USB/gate/tuner scratch bounds. Consume
    // each half immediately, passing a short DMA8 half directly to LLFX.
    while (words > EFFECT_FRAMES * SLOTS) {
        m3_slice(m, rx, tx, EFFECT_FRAMES * SLOTS);
        rx += EFFECT_FRAMES * SLOTS;
        tx += EFFECT_FRAMES * SLOTS;
        words -= EFFECT_FRAMES * SLOTS;
    }
#endif
    m3_slice(m, rx, tx, words);
}
#endif
