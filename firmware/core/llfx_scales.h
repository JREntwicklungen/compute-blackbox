// SPDX-License-Identifier: GPL-3.0-only
// ABI 1.5. Each run has an 8-bit count and a format byte. Zero keeps
// literal labels. Numeric runs use signed little-endian 16-bit integers.
static unsigned fx_scale_span(const uint8_t *r)
{
    return 2+(r[1] ? (r[1]>>5)+((r[1]&16) ? 4 : 2*r[0]) : 12*r[0]);
}

static int fx_scale_number(const uint8_t *r,unsigned i)
{
    const uint8_t *v=r+2+(r[1]>>5);
    return r[1]&16 ? (int16_t)fx_u16(v)+(int)i*(int16_t)fx_u16(v+2) :
                     (int16_t)fx_u16(v+2*i);
}

static int fx_label(const uint8_t *p,unsigned n);
static unsigned fx_scale_validate(const uint8_t *r,unsigned bytes,unsigned count)
{
    unsigned used=0;
    while (count) {
        if (bytes-used<2 || !r[0] || r[0]>count) return 0;
        unsigned span=fx_scale_span(r);
        if (span>bytes-used) return 0;
        if (!r[1]) {
            for (unsigned i=0;i<r[0];++i) if (!fx_label(r+2+i*12,12)) return 0;
        } else {
            unsigned digits=r[1]&7, suffix=r[1]>>5;
            if (!digits || digits>5 || suffix>5-(digits>1)) return 0;
            for (unsigned i=0;i<suffix;++i) if (r[2+i]<32 || r[2+i]>126) return 0;
            int last=fx_scale_number(r,r[0]-1);
            if ((int16_t)last!=last) return 0;
        }
        count-=r[0];
        used+=span;
        r+=span;
    }
    return used;
}

// Foreground only. At most five digits, sign, decimal point and suffix.
// Zero-fill to make the fixed-width editor response and schema deterministic.
static const char *fx_scale_label(const uint8_t *r,unsigned i)
{
    static char label[12];
    while (i>=r[0]) { i-=r[0]; r+=fx_scale_span(r); }
    if (!r[1]) return (const char *)r+2+12*i;
    int v=fx_scale_number(r,i);
    unsigned value=v<0 ? -v : v, digits=(r[1]&7)-1, n=0;
    char tmp[6];
    do {
        if (digits && n==digits) tmp[n++]='.';
        tmp[n++]='0'+value%10;
        value/=10;
    } while (value || n<=digits);
    memset(label,0,sizeof label);
    char *p=label;
    if (v<0 || (v && (r[1]&8))) *p++=v<0 ? '-' : '+';
    while (n) *p++=tmp[--n];
    memcpy(p,r+2,r[1]>>5);
    return label;
}
