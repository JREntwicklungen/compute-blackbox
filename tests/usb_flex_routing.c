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
    puts("PASS 49 stereo capture assignments, slice lengths 1-16, clipping, missing taps, fallback and insert precedence");
    return 0;
}
