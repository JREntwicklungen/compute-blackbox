// SPDX-License-Identifier: GPL-3.0-only
// One DMA bank per direction, latched read-to-clear interrupts. Use the
// firmware IRQ, TIMER5 fast-path decision, EP4 service and ASRC unchanged.
#include "asrc.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define COMPUTE_DUAL 1
#define FM1_TICKS_PER_US 24u
#define UO_MAXP (4 * USB_MAX_FRAMES)
#define worker_sync() ((void)0)
#define worker_online() 0
#define worker_busy() 0
#define worker_submit(fn,arg) 0
#define fm1_irq_off() ((void)0)
#define fm1_irq_on() ((void)0)
#define RING_PUBLISH() ((void)0)
#define fm1_usb_rx_sync() ((void)0)
#define m3_available() 1
#define m3_admit(x) 1
#define uac_stream(alt,on) ((void)0)
#define uo_stream(alt,on) ((void)0)
#define uac_ep4_reset() ((void)0)
#define uo_ep4_reset() ((void)0)

static UsbAudio usb_audio;
static struct { unsigned up,config,suspended,frame,frame_same,rx_pend; } usb;
static struct { unsigned alt; } uac={1},uo={1};
static struct { unsigned owner,inflight; } wet;
static struct Mode { unsigned frames; } mode={64};
static struct Stats { unsigned events[1]; } stats;
static struct { struct Mode *mode; struct Stats *stats; } dma={&mode,&stats};
static unsigned usb_asrc_inflight,adaptive_busy,usb_bad_packets,usb_capture_stalls,usb_missed_in;
static unsigned mo_w,mo_r,so_w,so_r,cpu_in_alnk,cpu_in_timer,cpu_timer_ticks;
static int parked_mode=-1;
static uint32_t ep4rx[USB_MAX_FRAMES],ep4tx[USB_MAX_FRAMES];
enum { RX, S_INTRUSB,S_INTRTX1,S_INTRRX1,S_FRAME1,S_FRAME2,S_INDEX,
       S_TXCSR1,S_RXCSR1,S_RXCSR2,S_RXCOUNT1,S_RXCOUNT2,REG_COUNT };
static unsigned regs[REG_COUNT],ticks,irq_enabled,fail_write,stuck,reads,data,submits;
static unsigned tick_step;
static unsigned fm1_ticks(void) { unsigned now=ticks; ticks+=tick_step; return now; }
static int fm1_usb_sie_on(void) { return 1; }
static void fm1_usb_sie_irq(unsigned on) { irq_enabled=on; }
static int fm1_usb_sie_pending(void) { return regs[S_INTRUSB] || regs[S_INTRTX1] || regs[S_INTRRX1]; }
static int fm1_usb_sie_done(void) { assert(++reads<=512); return !stuck; }
static unsigned fm1_usb_sie_data(void) { return data; }
static void fm1_usb_sie_rd_start(unsigned r)
{
    assert(r<S_TXCSR1 || regs[S_INDEX]==4);
    reads=stuck=0;
    data=regs[r];
    if (r<=S_INTRRX1) regs[r]=0;
}
static void fm1_usb_sie_wr_start(unsigned r,unsigned v)
{
    assert(r==S_INDEX || regs[S_INDEX]==4);
    reads=0;
    stuck=r==fail_write;
    if (stuck) return;
    if (r==S_RXCSR1) {
        assert((v&16) && (regs[r]&1));
        memset(ep4rx,0xdd,sizeof ep4rx); // DMA may reuse the bank immediately.
        v=0;
    }
    regs[r]=v;
}
static void fm1_usb_ep4_send(void *buf,unsigned bytes)
{
    assert(!(regs[S_TXCSR1]&1) && buf==ep4tx && bytes==192);
    ++submits;
}
#include "../firmware/usb/m3_stream.h"

static void start(void)
{
    memset(&usb_audio,0,sizeof usb_audio);
    memset(&ep4,0,sizeof ep4);
    memset(regs,0,sizeof regs);
    submits=fail_write=ticks=stats.events[RX]=usb_bad_packets=ep4_waiting=0;
    usb.up=usb.config=1;
    usb_stream_set(&usb_audio.capture,48000,1);
    usb_stream_set(&usb_audio.playback,48000,1);
    usb_audio.clock.core_hz=48000.f;
    uac_service();
    assert(irq_enabled && submits==1 && regs[S_TXCSR1]==1);
}
static void receive(unsigned bytes,unsigned flags)
{
    for (unsigned i=0;i<USB_MAX_FRAMES;i++) ep4rx[i]=0x1234abcd;
    regs[S_RXCSR1]=1|flags;
    regs[S_RXCOUNT1]=bytes&255;
    regs[S_RXCOUNT2]=bytes>>8;
    regs[S_INTRRX1]|=16;
}
static void interrupt(void)
{
    assert(irq_enabled && fm1_usb_sie_pending());
    fm1_usb_ctrl_irq();
}
// TIMER5 slow-path wrapper for audio-only events. No control transfers.
static void timer(void)
{
    if (ep4_streaming()) return;
    ep4_pause();
    ep4.sampled=0;
    assert(!ep4.bus && !ep4.tx && !ep4.rx);
    regs[S_INTRTX1]=regs[S_INTRRX1]=0;
    uac_service();
}
static void faults(void)
{
    UsbStream *p=&usb_audio.playback;
    start();
    receive(192,0);
    fail_write=S_RXCSR1;
    interrupt();
    assert(!irq_enabled && reads==512 && ep4.timeouts==1 && regs[S_RXCSR1]==1);
    assert(!p->packets && !p->write);
    fail_write=0;
    timer();
    assert(irq_enabled && p->packets==1 && p->write==48);
    for (unsigned i=0;i<48;i++) assert(p->samples[i]==0x1234abcd);

    // A running 24 MHz TIMER4 shortens the hard stop even over wrap.
    ticks=UINT32_MAX-40;
    tick_step=FM1_TICKS_PER_US;
    fail_write=S_TXCSR1;
    assert(ep4_io(S_TXCSR1,1)<0 && reads==6*16 && !irq_enabled);
    tick_step=fail_write=0;
    timer();
    assert(irq_enabled);

    // Lost IRQ9 at 1 ms, while *both* watchdog timestamps are still fresh.
    ticks=1000*FM1_TICKS_PER_US;
    regs[S_TXCSR1]=0;
    regs[S_INTRTX1]=16;
    receive(192,0);
    timer();
    assert(submits==2 && p->packets==2 && !fm1_usb_sie_pending());
    timer();
    assert(submits==2 && p->packets==2);

    receive(191,0); interrupt();
    receive(256,0); interrupt();
    receive(192,8); interrupt();
    receive(192,0); regs[S_RXCSR2]=1; interrupt();
    assert(usb_bad_packets==4 && p->packets==2 && p->write==96 && !regs[S_RXCSR1]);

    // Simultaneous EP0, MIDI and EP4. Only EP4 is consumed here.
    regs[S_INTRTX1]=1|2|16;
    regs[S_INTRRX1]=2;
    receive(192,0);
    interrupt();
    assert(p->packets==3 && submits==2 && !fm1_usb_sie_pending());
    assert(ep4.tx==3 && ep4.rx==2 && !ep4_streaming());
    regs[S_INTRUSB]=4;
    interrupt();
    assert(!irq_enabled && ep4.bus==4);
}

static void cadence(unsigned irq)
{
    // One tick per eight samples. One TIMER5 opportunity per DMA64 half,
    // with IN and OUT on distinct phases of every 48-sample host frame.
    start();
    unsigned delivered=0,lost=0;
    uint32_t pcm[64]={0};
    for (unsigned t=0;t<6000;t++) {
        ticks=t*4000;
        regs[S_FRAME1]=(t/6)&255;
        regs[S_FRAME2]=(t/6)>>8;
        if (t%6==4 && (regs[S_TXCSR1]&1)) {
            ++delivered;
            regs[S_TXCSR1]=0;
            regs[S_INTRTX1]|=16;
            if (irq) interrupt();
        }
        if (t%6==5) {
            if (regs[S_RXCSR1]&1) ++lost;
            else receive(192,0);
            if (irq) interrupt();
        }
        if (t%8==5) {
            ++stats.events[RX];
            usb_push(&usb_audio.capture,pcm,64);
            usb_take_ready(&usb_audio.playback,NULL,64);
            timer();
        }
    }
    UsbStream *c=&usb_audio.capture,*p=&usb_audio.playback;
    fprintf(stderr,"DMA64 IRQ9=%u IN=%u/1000 OUT lost=%u/1000\n",irq,delivered,lost);
    if (!irq) {
        assert(delivered==751 && lost && c->overruns);
        return;
    }
    assert(delivered==1000 && !lost && p->packets==1000);
    assert(!c->overruns && !c->underruns && !p->overruns && !p->underruns);
    assert(c->playing && p->playing && usb_audio.clock.observations);
}
int main(void)
{
    faults();
    cadence(0);
    cadence(1);
    puts("PASS EP4 IRQ, timeout retry, polling fallback, invalid OUT, control events");
}
