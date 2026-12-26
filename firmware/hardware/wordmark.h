// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "boot_logo.h"

static __attribute__((noinline,minsize)) void wordmark_draw(unsigned top,unsigned left,unsigned width,uint16_t ink)
{
    lcd_win((240-LOGO_W)/2+left,top,width,LOGO_H);
    for (unsigned y=0; y<LOGO_H; ++y)
        for (unsigned x=left; x<left+width; ++x)
            lcd_px(logo_bits[(y/LOGO_SCALE)*LOGO_STRIDE+x/(8*LOGO_SCALE)] & (128u>>((x/LOGO_SCALE)%8)) ? ink : BLK);
    lcd_end();
}
