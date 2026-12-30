// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/core/usb_flex_routing.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    UsbFlexConfig c={{USB_FLEX_DI_L,USB_FLEX_WET_L},USB_FLEX_PRE,1};
    assert(usb_flex_position(&c,0)==USB_FLEX_PRE);
    assert(usb_flex_position(&c,1)==USB_FLEX_INSERT);
    c.fallback=USB_FLEX_POST;
    assert(usb_flex_position(&c,0)==USB_FLEX_POST);
    assert(usb_flex_position(&c,1)==USB_FLEX_INSERT);
    c.fallback=255;
    assert(usb_flex_position(&c,0)==USB_FLEX_PRE);
    int32_t di[32],send[32],wet[32];
    uint32_t packet[16];
    for (unsigned i=0;i<16;++i) {
        di[2*i]=(100+i)*256; di[2*i+1]=-(int32_t)(200+i)*256;
        send[2*i]=(300+i)*256; send[2*i+1]=-(int32_t)(400+i)*256;
        wet[2*i]=(500+i)*256; wet[2*i+1]=-(int32_t)(600+i)*256;
    }
    for (unsigned l=0;l<USB_FLEX_SOURCE_COUNT;++l)
        for (unsigned r=0;r<USB_FLEX_SOURCE_COUNT;++r) {
            c.capture[0]=l; c.capture[1]=r;
            for (unsigned n=1;n<=16;++n) {
                usb_flex_pack(packet,n,&c,di,send,wet);
                for (unsigned i=0;i<n;++i) {
                    int expected[]={0,100+(int)i,-200-(int)i,300+(int)i,-400-(int)i,500+(int)i,-600-(int)i};
                    assert((int16_t)packet[i]==expected[l]);
                    assert((int16_t)(packet[i]>>16)==expected[r]);
                }
            }
        }
    c.capture[0]=USB_FLEX_SEND_L; c.capture[1]=USB_FLEX_WET_R;
    send[0]=INT32_MAX; wet[1]=INT32_MIN;
    usb_flex_pack(packet,1,&c,di,send,wet);
    assert(packet[0]==0x80007fffu);
    usb_flex_pack(packet,16,&c,di,0,0);
    for(unsigned i=0;i<16;++i) assert(!packet[i]);
    c.capture[0]=255; c.capture[1]=USB_FLEX_DI_R;
    usb_flex_pack(packet,1,&c,0,send,wet);
    assert(!packet[0]);
    static const unsigned expected_modes[][2]={
        {USB_FLEX_DI_L,USB_FLEX_DI_R}, {0,0},
        {USB_FLEX_WET_L,USB_FLEX_WET_R}, {USB_FLEX_DI_L,USB_FLEX_WET_L},
        {USB_FLEX_SEND_L,USB_FLEX_SEND_R}, {USB_FLEX_DI_L,USB_FLEX_SEND_L},
        {USB_FLEX_SEND_L,USB_FLEX_WET_L}
    };
    for (unsigned mode=0;mode<USB_FLEX_CAPTURE_COUNT;++mode) {
        if (mode==USB_FLEX_CAPTURE_GATE) { assert(!usb_flex_capture_mode(&c,mode)); continue; }
        assert(usb_flex_capture_mode(&c,mode));
        assert(c.capture[0]==expected_modes[mode][0] && c.capture[1]==expected_modes[mode][1]);
    }
    assert(!usb_flex_capture_mode(&c,255));
    int32_t ret[32];
    for (unsigned i=0;i<16;++i)
        packet[i]=(uint16_t)(-32768+(int)i) | ((uint32_t)(32767-i)<<16);
    for (unsigned mode=0;mode<4;++mode)
        for (unsigned n=1;n<=16;++n) {
            for (unsigned i=0;i<32;++i) ret[i]=123456;
            assert(usb_flex_unpack_return(ret,packet,n,mode)==(mode!=USB_FLEX_RETURN_OFF));
            for (unsigned i=0;i<n;++i) {
                int32_t l=(-32768+(int)i)*256,r=(32767-(int)i)*256;
                if(mode==USB_FLEX_RETURN_L) r=l;
                if(mode==USB_FLEX_RETURN_R) l=r;
                if(mode==USB_FLEX_RETURN_OFF) l=r=123456;
                assert(ret[2*i]==l && ret[2*i+1]==r);
            }
            for(unsigned i=2*n;i<32;++i) assert(ret[i]==123456);
        }
    assert(!usb_flex_unpack_return(ret,0,16,USB_FLEX_RETURN_STEREO));
    assert(!usb_flex_unpack_return(ret,packet,16,255));
    packet[0]=0;
    assert(usb_flex_unpack_return(ret,packet,1,USB_FLEX_RETURN_L));
    assert(!ret[0] && !ret[1]);
    // Exhaustive global byte encoding and asymmetric PCM for all 16 routes.
    int32_t gate[32];
    for (unsigned i=0;i<16;++i) {
        send[2*i]=(300+i)*256; wet[2*i+1]=-(int32_t)(600+i)*256;
        gate[2*i]=(700+i)*256; gate[2*i+1]=-(int32_t)(800+i)*256;
    }
    assert(!usb_flex_global_enabled(0));
    for (unsigned l=0;l<4;++l) for (unsigned r=0;r<4;++r)
        for (unsigned mode=0;mode<4;++mode) for (unsigned post=0;post<2;++post) {
            uint8_t v=usb_flex_global_encode(l,r,mode,post);
            assert(usb_flex_global_enabled(v));
            assert(usb_flex_global_channel(v,0)==l && usb_flex_global_channel(v,1)==r);
            assert(usb_flex_global_return(v)==mode && usb_flex_global_post(v)==post);
            for (unsigned n=1;n<=16;++n) {
                usb_flex_global_pack(packet,n,v,di,send,wet,gate,1);
                for (unsigned i=0;i<n;++i) {
                    int left[]={100+(int)i,300+(int)i,500+(int)i,700+(int)i};
                    int right[]={-200-(int)i,-400-(int)i,-600-(int)i,-800-(int)i};
                    assert((int16_t)packet[i]==left[l]);
                    assert((int16_t)(packet[i]>>16)==(l==r ? right[r] : left[r]));
                }
            }
        }
    usb_flex_global_pack(packet,1,usb_flex_global_encode(3,3,0,0),di,send,wet,0,1);
    assert(!packet[0]);
    UsbFlexFade fade={0};
    int32_t dry[2]={-8388608,8388607}, dst[2];
    uint32_t wet_packet=0x80007fffu;
    for (unsigned i=1;i<=USB_FLEX_RAMP;++i) {
        usb_flex_fade(&fade,dry,dst,&wet_packet,1,USB_FLEX_RETURN_STEREO,0);
        assert(fade.blend==i);
        assert(dst[0]==usb_flex_blend(dry[0],32767*256,i));
        assert(dst[1]==usb_flex_blend(dry[1],-32768*256,i));
    }
    assert(dst[0]==32767*256 && dst[1]==-32768*256);
    for (unsigned i=USB_FLEX_RAMP;i--;) {
        usb_flex_fade(&fade,dry,dst,0,1,USB_FLEX_RETURN_STEREO,0);
        assert(fade.blend==i);
    }
    assert(dst[0]==dry[0] && dst[1]==dry[1]);
    dry[0]=0xffffff; dry[1]=0x800000;
    usb_flex_fade(&fade,dry,dst,0,1,USB_FLEX_RETURN_OFF,1);
    assert(dst[0]==-1 && dst[1]==-8388608);
    puts("PASS fallback ramp endpoints, signed PCM and disconnect");
    puts("PASS 128 global settings, 16 independent capture combinations and gate tap");
    puts("PASS 49 capture assignments, menu modes, return modes, clipping, silence, missing taps, fallback and insert precedence");
    return 0;
}
