// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// DMA8 has a full quantum between suffix publication and its next deadline.
// Estimate the lost USB service headroom conservatively; keep at least 25%
// of the quantum uncommitted on CPU1. Do not apply to consecutive quanta.
static inline unsigned nam_balance_split(unsigned split,unsigned floor,
    unsigned a,unsigned b,unsigned window,unsigned usb,unsigned busy)
{
    if (usb && window && floor==1) {
        unsigned reserve=window/8;
        unsigned ceiling=window-window/4;
        // A one-layer move is experimental; retain the measured suffix
        // margin and never extend a suffix already close to its deadline.
        if (b<ceiling && ceiling-b>=reserve &&
            split>floor && a>window/3 && (a>=b || b-a<reserve))
            return split-1;
        if (split<22 && !busy && (b>=ceiling || (b>a && b-a>a/8+reserve)))
            return split+1;
        return split;
    }
    if (a>b && a-b>b/8 && split>floor) return split-1;
    if (b>a && b-a>a/8 && split<22 && !busy) return split+1;
    return split;
}
