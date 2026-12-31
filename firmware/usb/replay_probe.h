// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

// Diagnostic image only. Write after ASRC, immediately before EP4 submission.
// Left PCM is unmodified. Two samples per sign bit allow for a fractional
// host sampling phase. Remaining right samples are zero. Never monitor R.
static inline void usb_probe_stamp(uint32_t *packet, unsigned frames,
                                   unsigned serial, unsigned playing, unsigned status)
{
    unsigned bits=(playing ? 0x34u : 0x0bu) | ((serial&4095u)<<6) | ((status&15u)<<18);
    for (unsigned i=0;i<frames;++i) {
        uint32_t tag=i<44 ? ((bits&1u) ? 256u : 0xff00u) : 0;
        packet[i]=(packet[i]&65535u) | (tag<<16);
        if (i&1) bits>>=1;
    }
}
