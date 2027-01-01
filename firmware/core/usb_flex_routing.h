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
enum UsbFlexReturn { USB_FLEX_RETURN_STEREO, USB_FLEX_RETURN_L,
                     USB_FLEX_RETURN_R, USB_FLEX_RETURN_OFF };
enum UsbFlexCapture { USB_FLEX_CAPTURE_DI, USB_FLEX_CAPTURE_GATE,
    USB_FLEX_CAPTURE_OUTPUT, USB_FLEX_CAPTURE_DI_OUTPUT, USB_FLEX_CAPTURE_SEND,
    USB_FLEX_CAPTURE_DI_SEND, USB_FLEX_CAPTURE_SEND_OUTPUT, USB_FLEX_CAPTURE_COUNT };
typedef struct {
    uint8_t capture[2], fallback, enabled;
} UsbFlexConfig;

// Legacy values 0..3 retain their existing meaning. Gate remains an early
// stereo path outside the three-tap packer; never silently map it to DI.
static inline int usb_flex_capture_mode(UsbFlexConfig *c,unsigned mode)
{
    static const uint8_t sources[][2]={
        {USB_FLEX_DI_L,USB_FLEX_DI_R},
        {USB_FLEX_OFF,USB_FLEX_OFF},
        {USB_FLEX_WET_L,USB_FLEX_WET_R},
        {USB_FLEX_DI_L,USB_FLEX_WET_L},
        {USB_FLEX_SEND_L,USB_FLEX_SEND_R},
        {USB_FLEX_DI_L,USB_FLEX_SEND_L},
        {USB_FLEX_SEND_L,USB_FLEX_WET_L}
    };
    if (mode>=USB_FLEX_CAPTURE_COUNT || mode==USB_FLEX_CAPTURE_GATE) return 0;
    c->capture[0]=sources[mode][0];
    c->capture[1]=sources[mode][1];
    return 1;
}

// A missing return is not digital silence: signal the caller to bypass.
// PCM16 transport remains stereo even when selecting a single channel.
static inline int usb_flex_unpack_return(int32_t *dst,const uint32_t *packet,
                                        unsigned frames,unsigned mode)
{
    if (!packet || mode>=USB_FLEX_RETURN_OFF) return 0;
    for (unsigned i=0;i<frames;++i) {
        int32_t l=(int16_t)packet[i]*256;
        int32_t r=(int16_t)(packet[i]>>16)*256;
        if (mode==USB_FLEX_RETURN_L) r=l;
        if (mode==USB_FLEX_RETURN_R) l=r;
        dst[2*i]=l;
        dst[2*i+1]=r;
    }
    return 1;
}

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

// Global USB settings byte: bit 7 marks the explicit routing format.
// Zero/uninitialized settings remain on the existing preset routing path.
enum UsbFlexChannel { USB_FLEX_CH_DI, USB_FLEX_CH_SEND,
                      USB_FLEX_CH_OUTPUT, USB_FLEX_CH_GATE };
enum { USB_FLEX_GLOBAL_ENABLE=128 };
static inline uint8_t usb_flex_global_encode(unsigned l,unsigned r,
                                             unsigned ret,unsigned post)
{
    return USB_FLEX_GLOBAL_ENABLE | (l&3) | ((r&3)<<2) |
           ((ret&3)<<4) | ((post&1)<<6);
}
static inline unsigned usb_flex_global_channel(uint8_t v,unsigned ch)
{
    return (v>>(ch ? 2 : 0))&3;
}
static inline unsigned usb_flex_global_return(uint8_t v) { return (v>>4)&3; }
static inline unsigned usb_flex_global_post(uint8_t v) { return (v>>6)&1; }
static inline unsigned usb_flex_global_enabled(uint8_t v) { return v>>7; }

// Graph taps are signed PCM with headroom; native ADC taps are not clipped.
// A single selected source is always left, even in USB channel 2.
static inline UsbFlexTap usb_flex_global_tap(unsigned source,unsigned right,
    const int32_t *di,const int32_t *send,const int32_t *wet,const int32_t *gate,
    unsigned native_mask)
{
    const int32_t *p=source==USB_FLEX_CH_DI ? di :
        source==USB_FLEX_CH_SEND ? send :
        source==USB_FLEX_CH_OUTPUT ? wet : gate;
    return (UsbFlexTap){p ? p+right : 0, !(native_mask&(1u<<source))};
}
static inline void usb_flex_global_pack(uint32_t *packet,unsigned frames,
    uint8_t config,const int32_t *di,const int32_t *send,const int32_t *wet,
    const int32_t *gate,unsigned native_mask)
{
    unsigned l=usb_flex_global_channel(config,0),r=usb_flex_global_channel(config,1);
    UsbFlexTap a=usb_flex_global_tap(l,0,di,send,wet,gate,native_mask);
    UsbFlexTap b=usb_flex_global_tap(r,l==r,di,send,wet,gate,native_mask);
    for (unsigned i=0;i<frames;++i)
        packet[i]=usb_flex_sample(a,i)|((uint32_t)usb_flex_sample(b,i)<<16);
}

// Q7 ramp (128 frames, 2.67 ms). Power-of-two denominator avoids division.
// Hold the last valid return only during the short ramp back to dry.
enum { USB_FLEX_RAMP=128 };
typedef struct { unsigned blend; int32_t last[2]; } UsbFlexFade;
static inline int32_t usb_flex_blend(int32_t dry,int32_t wet,unsigned blend)
{
    // Split each product rather than multiplying a graph headroom sample
    // directly by 128. Both endpoints are exact, even for negative PCM.
    unsigned inv=USB_FLEX_RAMP-blend;
    return (dry>>7)*(int32_t)inv+(wet>>7)*(int32_t)blend+
        (int32_t)(((unsigned)(dry&127)*inv+(unsigned)(wet&127)*blend)>>7);
}
static inline void usb_flex_fade(UsbFlexFade *s,const int32_t *dry,int32_t *dst,
    const uint32_t *packet,unsigned frames,unsigned mode,unsigned native)
{
    unsigned valid=packet && mode<USB_FLEX_RETURN_OFF;
    for (unsigned i=0;i<frames;++i) {
        if (valid) {
            int32_t l=(int16_t)packet[i]*256,r=(int16_t)(packet[i]>>16)*256;
            if (mode==USB_FLEX_RETURN_L) r=l;
            if (mode==USB_FLEX_RETURN_R) l=r;
            s->last[0]=l; s->last[1]=r;
            if (s->blend<USB_FLEX_RAMP) ++s->blend;
        } else if (s->blend) --s->blend;
        for (unsigned ch=0;ch<2;++ch) {
            int32_t x=dry[2*i+ch];
            if (native) {
                unsigned v=(uint32_t)x&0xffffffu;
                x=(int32_t)(v^0x800000u)-0x800000;
            }
            dst[2*i+ch]=usb_flex_blend(x,s->last[ch],s->blend);
        }
    }
}
