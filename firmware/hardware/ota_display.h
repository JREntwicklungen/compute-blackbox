// SPDX-License-Identifier: GPL-3.0-only
#include "panel_palette.h"

static __attribute__((noinline,minsize)) void ota_centered(const char *text, unsigned y,
                                                          uint16_t color, unsigned scale)
{
    unsigned width=0;
    for (const char *glyph=text; *glyph; ++glyph)
        width+=1+(font_lookup[(unsigned char)*glyph-32]>>12);
    lcd_text((240-width*scale)/2,y,text,color,BLK,scale);
}

static void ota_show(uint32_t step, int32_t code)
{
    if (step!=1 && step<9) return;
    lcd_rect(0,0,240,240,BLK);
    if (step==1) {
        ota_centered("UPDATING",60,WHT,2);
        ota_centered("COMPUTE",102,COMPUTE_YELLOW,2);
        ota_centered("KEEP USB CONNECTED",161,0xbdf7,1);
        return;
    }
    char detail[24]="Error ";
    char *end=detail+6;
    if (code<0) *end++='-';
    number(end,code<0 ? 0u-(unsigned)code : (unsigned)code);
    lcd_text(8,32,code==1?"Dry run complete":"Update failed",YEL,BLK,1);
    if (code!=1) lcd_text(8,80,detail,WHT,BLK,1);
}
