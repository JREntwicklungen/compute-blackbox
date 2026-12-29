// SPDX-License-Identifier: GPL-3.0-only
#include "categories.h"

// The category follows the first NUL in the 20-byte LLFX display field.
static unsigned llfx_category(const uint8_t display[20])
{
    unsigned start=0, end;
    while (start<20 && display[start]) ++start;
    if (start==20) return LLFX_CAT_FX;
    ++start;
    while (start<20 && display[start]==' ') ++start;
    for (end=start;end<20 && display[end]>=32 && display[end]<=126;++end) {}
    while (end>start && display[end-1]==' ') --end;
    for (const uint8_t *p=llfx_category_aliases;*p;) {
        unsigned header=*p++, length=header&15;
        const uint8_t *alias=p;
        p+=length;
        if (length!=end-start) continue;
        unsigned n=0;
        for (;n<end-start;++n) {
            unsigned c=display[start+n];
            if (c>='a' && c<='z') c+='A'-'a';
            if (c!=(unsigned char)alias[n]) break;
        }
        if (n==end-start) return header>>4;
    }
    return LLFX_CAT_FX;
}
