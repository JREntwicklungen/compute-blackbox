// SPDX-License-Identifier: GPL-3.0-only
// Dry capture only. Exercise the reference ASRC, including CPU1 delivery
// one poll later. No host buffers or USB transfer time in queue depths.
#include "../firmware/usb/asrc.h"
#include "../firmware/usb/replay_probe.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void run(int ppm, unsigned interval, int worker, int emit)
{
    UsbAudio a={0};
    UsbStream *c=&a.capture;
    UsbAsrcBlock b={0};
    DiProbe probe={0};
    unsigned pending=0,frames=0,seq=0,miss=0,low=~0u,high=0,seed=5;
    usb_stream_set(c,48000,1);
    usb_clock_sample(&a.clock,0,0);
    for (unsigned tick=1;tick<=60000;tick++) {
        unsigned due=(uint64_t)tick*24*(1000000+ppm)/1000000;
        while (frames+16<=due) {
            uint32_t src[16];
            for (unsigned j=0;j<16;j++) src[j]=(seed=seed*1664525u+1013904223u);
            usb_push(c,src,16);
            frames+=16;
        }
        if (!(tick%20)) usb_clock_sample(&a.clock,(tick/2)&2047,frames);
        if (c->recover) usb_stream_set(c,48000,1);
        if (pending) {
            usb_filter_block(&b);
            usb_publish_block(c,&b);
            pending=0;
        }
        usb_prepare(c,&b,a.clock.core_hz/48000.f,worker,48);
        if (worker) pending=b.count;
        else usb_publish_block(c,&b);
        unsigned skip=interval && tick%2==0 && (tick/2)%interval==0;
        usb_probe_poll(&probe.timing,UINT32_MAX-15000+tick*12000u,(tick&1)||skip);
        if (skip) ++miss;
        if ((tick&1)||skip) continue;
        uint32_t tx[49],original[49];
        unsigned n=usb_capture_packet(&a,tx);
        assert(n==48 && c->packets==seq++);
        memcpy(original,tx,n*4);
        unsigned status=di_status(&probe,&a,miss,24);
        usb_probe_stamp(tx,n,c->packets++,c->playing,status);
        for (unsigned i=0;i<n;i++) assert((uint16_t)tx[i]==(uint16_t)original[i]);
        if (emit) assert(fwrite(tx,4,n,stdout)==n);
        if (tick>4000) {
            unsigned depth=(c->write-c->read)+(c->produced-c->consumed)+pending;
            if (depth>high) high=depth;
            if (depth<low) low=depth;
            assert(depth<=USB_RING+USB_READY_FRAMES+USB_MAX_FRAMES);
        }
    }
    fprintf(stderr,"ppm=%d worker=%d missed=%u queue=%u..%u overruns=%u epoch=%u\n",
            ppm,worker,miss,low,high,c->overruns,c->epoch);
    assert(a.clock.observations && !a.clock.rejected && !c->underruns);
    if (!interval) assert(!c->overruns && high<300 && c->epoch==1);
    else assert(c->overruns && high>460);
}

static void ready_peek_test(void)
{
    for (unsigned rate=44100;rate<=48000;rate+=3900) {
        UsbAudio a={0};
        UsbStream *s=&a.capture;
        usb_stream_set(s,rate,1);
        s->ready_prime=64;
        for (unsigned phase=0;phase<1000;phase+=100) {
            unsigned n=(phase+rate)/1000;
            a.cadence=phase;
            s->consumed=UINT32_MAX-10;
            s->produced=s->consumed+n;
            s->playing=1;
            assert(usb_capture_ready(&a));
            assert(a.cadence==phase && s->consumed==UINT32_MAX-10);
            s->recover=1; assert(!usb_capture_ready(&a)); s->recover=0;
            s->enabled=0; assert(!usb_capture_ready(&a)); s->enabled=1;
            s->playing=0; assert(!usb_capture_ready(&a));
            s->produced=s->consumed+64;
            assert(usb_capture_ready(&a));
            s->playing=1;
            s->produced=s->consumed+n-1; assert(!usb_capture_ready(&a));
            s->produced=s->consumed+n;
            uint32_t out[USB_MAX_FRAMES];
            assert(usb_capture_packet(&a,out)==n);
            assert(s->produced==s->consumed && a.cadence==(phase+rate)%1000);
        }
    }
}
int main(void)
{
    ready_peek_test();
    DiProbe p={0};
    UsbAudio a={0};
    usb_probe_poll(&p.timing,0,0);
    usb_probe_poll(&p.timing,48000,1);
    usb_probe_poll(&p.timing,60000,1);
    usb_probe_poll(&p.timing,72000,0);
    a.capture.packets=5;
    assert(di_status(&p,&a,0,24)==15);
    a.capture.packets=6;
    assert(di_status(&p,&a,0,24)==2);
    a.clock.observed_ms=520;
    a.clock.observed_frames=48*520-16;
    a.capture.step=65536+63;
    unsigned word=0;
    for (unsigned j=0;j<8;j++) {
        a.capture.packets=8+j;
        word|=di_status(&p,&a,0,24)<<(4*j);
        a.capture.step=0;
    }
    assert(word==0x003ffff0u);
    for (int worker=0;worker<=1;worker++) {
        run(0,0,worker,worker);
        run(-500,0,worker,0);
        run(500,0,worker,0);
        run(0,320,worker,0);
    }
}
