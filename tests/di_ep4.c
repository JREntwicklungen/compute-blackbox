// SPDX-License-Identifier: GPL-3.0-only
// Exercise the real TIMER5 service. Observe submission order without assuming
// a target clock speed. A busy FIFO can become free during the playback FIR.
#include "../firmware/usb/asrc.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static UsbAudio usb_audio;
static struct { unsigned up,config,suspended; } usb={1,1,0};
static struct { unsigned alt; } uac={1},uo={1};
static struct { unsigned owner,inflight; } wet;
static struct Mode {unsigned frames;} mode={16};
static struct {struct Mode *mode;} dma={&mode};
static unsigned adaptive_busy,usb_bad_packets,usb_capture_stalls,usb_missed_in;
static uint32_t ep4rx[50],ep4tx[49];
static unsigned tx,submits,prepared,early,release,worker;
static void (*job)(uint32_t);
static unsigned worker_online(void){return worker;}
static unsigned worker_busy(void){return job!=NULL;}
static int worker_submit(void (*fn)(uint32_t),uint32_t arg)
{assert(!job && arg==0);job=fn;return 1;}
#define worker_sync() ((void)0)
#define fm1_irq_off() ((void)0)
#define fm1_irq_on() ((void)0)
#define fm1_usb_rx_sync() ((void)0)
#define m3_available() 1
#define m3_admit(x) 1
#define uac_stream(alt,on) ((void)0)
#define uo_stream(alt,on) ((void)0)
#define uac_ep4_reset() ((void)0)
#define uo_ep4_reset() ((void)0)
enum {S_INDEX,S_TXCSR1,S_RXCSR1,S_RXCSR2,S_RXCOUNT1,S_RXCOUNT2};
static unsigned sie_rd(unsigned r){return r==S_TXCSR1 ? tx : 0;}
static void sie_wr(unsigned r,unsigned v){if(r==S_TXCSR1) tx=v;}
static void fm1_usb_ep4_send(void *buf,unsigned bytes)
{
    assert(!(tx&1) && buf==ep4tx && bytes<=sizeof ep4tx);
    if (!prepared) ++early;
    ++submits;
    assert(fwrite(buf,1,bytes,stdout)==bytes);
}
static void observe(UsbStream *s,UsbAsrcBlock *b,float r,int offload,unsigned quantum)
{
    if(s==&usb_audio.playback){
        prepared=1;
        if(release) tx=0;
    }
    usb_prepare(s,b,r,offload,quantum);
}
#define FM1_TICKS_PER_US 24u
#define fm1_ticks() (submits*24000u)
#if defined(COMPUTE_DI_PROBE)
typedef struct {uint32_t tick,interrupts;} CpuStamp;
static CpuStamp cpu_audio_stamp(void){return (CpuStamp){fm1_ticks(),submits*12000u};}
#endif
#define usb_prepare observe
#include "../firmware/usb/m3_stream.h"
#undef usb_prepare

static void run(unsigned rate,unsigned offload)
{
    memset(&usb_audio,0,sizeof usb_audio);
    memset(&usb_batch,0,sizeof usb_batch);
    worker=offload;
    UsbStream *c=&usb_audio.capture,*p=&usb_audio.playback;
    usb_stream_set(c,rate,1);
    usb_stream_set(p,rate,1);
    usb_audio.clock.core_hz=48000.f;
    unsigned seed=1,frames=0;
    early=submits=0;
    for(unsigned t=0;t<4000;t++){
        if(job){job(0);job=NULL;}
        unsigned n=rate/1000+(rate==44100 && (t/2)%10==9);
        if(!(t&1)){
            tx=0;
            uint32_t rx[48]={0};
            usb_push(p,rx,n);
            frames+=n;
        }
        uint32_t input[32],out[32];
        unsigned count=t&1 ? 32 : 16;
        for(unsigned j=0;j<count;j++) input[j]=(seed=seed*1664525u+1013904223u);
        usb_push(c,input,count);
        usb_take_ready(p,out,count);
        prepared=0;
        uac_service();
        assert(submits==t/2+1 && tx==1 && prepared);
    }
    assert(frames==rate*2 && c->packets==2000 && !c->overruns && !c->underruns);
    fprintf(stderr,"%u Hz worker=%u early=%u/2000\n",rate,worker,early);
    assert(early>1900);
    if(job){job(0);job=NULL;}
    tx=1; release=1; prepared=0;
    uac_service();
    assert(submits==2001 && tx==1);
    release=0;
    if(job){job(0);job=NULL;}
    c->recover=1;
    tx=0; prepared=0;
    unsigned epoch=c->epoch;
    uac_service();
    assert(c->epoch==epoch+1 && !c->playing && submits==2002);
    if(job){job(0);job=NULL;}
}
int main(void)
{
    for(unsigned i=0;i<2;i++){
        run(48000,i);
        run(44100,i);
    }
}
