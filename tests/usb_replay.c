// SPDX-License-Identifier: GPL-3.0-only
// Exercise production capture queues with deterministic, non-periodic PCM.
#include "../firmware/usb/asrc.h"
#include "../firmware/usb/replay_probe.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void timing_test(void)
{
    UsbProbeTiming p={0};
    uint32_t now=UINT32_MAX-3000;
    usb_probe_poll(&p,now,0);
    assert(!usb_probe_peak(&p,1,24));
    usb_probe_poll(&p,now+=12000,1);
    usb_probe_poll(&p,now+=12000,0);
    assert(usb_probe_peak(&p,1,24)==4 && usb_probe_peak(&p,2,24)==1);
    usb_probe_poll(&p,now+=24000,0);
    assert(usb_probe_peak(&p,1,24)==8 && !usb_probe_peak(&p,2,24));
    for (unsigned i=0;i<40;i++) usb_probe_poll(&p,now+=12000,1);
    assert(usb_probe_peak(&p,2,24)==15 && usb_probe_peak(&p,1,24)==4);
    usb_probe_poll(&p,now+=192000,0);
    assert(usb_probe_peak(&p,1,24)==15 && !usb_probe_peak(&p,2,24));
    assert(!usb_probe_peak(&p,1,24));
}

static void stale_test(void)
{
    UsbStream s={0};
    UsbAsrcBlock b={0};
    uint32_t src[192],out[48];
    memset(src,0x55,sizeof src);
    usb_stream_set(&s,48000,1);
    usb_push(&s,src,192);
    usb_prepare(&s,&b,1.f,1,48);
    assert(b.count);
    usb_stream_set(&s,48000,1);
    usb_filter_block(&b);
    usb_publish_block(&s,&b);
    assert(!s.produced && !s.consumed);
    memset(s.ready,0x55,sizeof s.ready);
    assert(!usb_take_ready(&s,out,48));
    for (unsigned i=0;i<48;i++) assert(!out[i]);
    s.playing=1;
    assert(!usb_take_ready(&s,out,48) && s.recover && s.underruns==1);
    usb_stream_set(&s,48000,1);
    usb_push(&s,src,192);
    usb_push(&s,src,192);
    usb_push(&s,src,192);
    assert(s.overruns==1 && s.recover && s.write==384);
}

int main(int argc,char **argv)
{
    assert(argc==3);
    unsigned rate=atoi(argv[1]),worker=atoi(argv[2]);
    assert((rate==44100 || rate==48000) && worker<2);
    timing_test();
    stale_test();
    UsbAudio a={0};
    UsbStream *c=&a.capture;
    UsbAsrcBlock b={0};
    uint32_t seed=9731,packet[USB_MAX_FRAMES],left[USB_MAX_FRAMES];
    usb_stream_set(c,rate,1);
    // Cross both the ring boundaries and the 32-bit counter rollover.
    c->read=c->write=UINT32_MAX-23;
    c->consumed=c->produced=UINT32_MAX-39;
    c->packets=UINT32_MAX-512;
    unsigned pending=0;
    for (unsigned tick=0;tick<40000;tick++) {
        for (unsigned slice=0;slice<(tick%2 ? 2u : 1u);slice++) {
            uint32_t input[16];
            for (unsigned j=0;j<16;j++) {
                seed=1664525u*seed+1013904223u;
                input[j]=seed;
            }
            usb_push(c,input,16);
        }
        if (pending) {
            usb_filter_block(&b);
            usb_publish_block(c,&b);
            pending=0;
        }
        usb_prepare(c,&b,48000.f/rate,worker,48);
        if (b.count) {
            if (worker) pending=1;
            else usb_publish_block(c,&b);
        }
        assert(c->write-c->read<=USB_RING && c->produced-c->consumed<=USB_READY_FRAMES);
        if (!(tick&1)) continue;
        unsigned n=usb_capture_packet(&a,packet);
        assert(n==rate/1000 || (rate==44100 && n==45));
        memcpy(left,packet,n*sizeof *left);
        usb_probe_stamp(packet,n,c->packets,c->playing,c->packets>>3);
        for (unsigned i=0;i<n;i++) assert((uint16_t)packet[i]==(uint16_t)left[i]);
        assert(fwrite(packet,sizeof *packet,n,stdout)==n);
        c->packets++;
    }
    assert(!c->underruns && !c->overruns && !c->recover && c->playing);
    assert(c->read<1000000 && c->consumed<1000000 && c->packets==19487);
}
