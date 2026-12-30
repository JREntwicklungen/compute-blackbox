// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

// Experimental USB routing contract, independent of the USB transport.
// All positions refer to the same send/return boundary, not separate taps.
// Preserve the physical mono output (left) rather than summing stereo.
enum UsbFlexSource {
    USB_FLEX_OFF, USB_FLEX_DI_L, USB_FLEX_DI_R,
    USB_FLEX_SEND_L, USB_FLEX_SEND_R, USB_FLEX_WET_L, USB_FLEX_WET_R,
    USB_FLEX_SOURCE_COUNT
};
enum UsbFlexPosition { USB_FLEX_PRE, USB_FLEX_POST, USB_FLEX_INSERT };
typedef struct {
    uint8_t capture[2], fallback, enabled;
} UsbFlexConfig;

static inline enum UsbFlexPosition usb_flex_position(const UsbFlexConfig *c,
                                                     unsigned active_insert)
{
    return active_insert ? USB_FLEX_INSERT :
           c->fallback == USB_FLEX_POST ? USB_FLEX_POST : USB_FLEX_PRE;
}

// Inputs are interleaved stereo slices. DI is native ADC PCM24; send and
// wet are signed graph samples, which may contain headroom. Resolve both
// channel pointers before the sample loop. A null source emits silence.
typedef struct { const int32_t *p; unsigned clip; } UsbFlexTap;
static inline UsbFlexTap usb_flex_tap(unsigned source, const int32_t *di,
                                     const int32_t *send, const int32_t *wet)
{
    switch (source) {
    case USB_FLEX_DI_L:   return (UsbFlexTap){di,0};
    case USB_FLEX_DI_R:   return (UsbFlexTap){di ? di+1 : 0,0};
    case USB_FLEX_SEND_L: return (UsbFlexTap){send,1};
    case USB_FLEX_SEND_R: return (UsbFlexTap){send ? send+1 : 0,1};
    case USB_FLEX_WET_L:  return (UsbFlexTap){wet,1};
    case USB_FLEX_WET_R:  return (UsbFlexTap){wet ? wet+1 : 0,1};
    default:             return (UsbFlexTap){0,0};
    }
}
static inline uint16_t usb_flex_sample(UsbFlexTap tap, unsigned i)
{
    if (!tap.p) return 0;
    int32_t v=tap.p[2*i];
    if (tap.clip) v=v>8388607 ? 8388607 : v< -8388608 ? -8388608 : v;
    return (uint16_t)(v>>8);
}
static inline void usb_flex_pack(uint32_t *packet,unsigned frames,
                                 const UsbFlexConfig *c,const int32_t *di,
                                 const int32_t *send,const int32_t *wet)
{
    UsbFlexTap l=usb_flex_tap(c->capture[0],di,send,wet);
    UsbFlexTap r=usb_flex_tap(c->capture[1],di,send,wet);
    for (unsigned i=0;i<frames;++i)
        packet[i]=usb_flex_sample(l,i) | ((uint32_t)usb_flex_sample(r,i)<<16);
}
