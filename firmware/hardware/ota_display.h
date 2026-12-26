// SPDX-License-Identifier: GPL-3.0-only
#include "panel_palette.h"
#include "wordmark.h"

static __attribute__((noinline,minsize)) void ota_centered(const char *text, unsigned y,
                                                          uint16_t color, unsigned scale)
{
    unsigned width=0;
    for (const char *glyph=text; *glyph; ++glyph)
        width+=1+(font_lookup[(unsigned char)*glyph-32]>>12);
    lcd_text((240-width*scale)/2,y,text,color,BLK,scale);
}

static void ota_heading(void)
{
    // At 2x, UPDATING has 170 ink pixels and a two-pixel left margin.
    // Spread it to the full 216-pixel wordmark across seven gaps.
    const char *title="UPDATING";
    unsigned x=(240-LOGO_W)/2-2;
    for (unsigned i=0; title[i]; ++i) {
        char glyph[2]={title[i],0};
        lcd_text(x+(LOGO_W-170)*i/7,58,glyph,WHT,BLK,2);
        x+=2*(1+(font_lookup[(unsigned char)title[i]-32]>>12));
    }
}

static void ota_show(uint32_t step, int32_t code)
{
    if (step!=1 && step<9) return;
    lcd_rect(0,0,240,240,BLK);
    if (step==1) {
        ota_heading();
        wordmark_draw(100,0,LOGO_W,COMPUTE_YELLOW);
        ota_centered("KEEP USB CONNECTED",164,0xbdf7,1);
        return;
    }
    char detail[24]="Error ";
    char *end=detail+6;
    if (code<0) *end++='-';
    number(end,code<0 ? 0u-(unsigned)code : (unsigned)code);
    lcd_text(8,32,code==1?"Dry run complete":"Update failed",YEL,BLK,1);
    if (code!=1) lcd_text(8,80,detail,WHT,BLK,1);
}
