// SPDX-License-Identifier: GPL-3.0-only
// Compile with the generated usb_coeff.inc in the include path.
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "../firmware/usb/asrc.c"
static uint32_t rng=0x9e3779b9u;
static uint32_t next(void) {
    rng ^= rng<<13; rng ^= rng>>17; rng ^= rng<<5; return rng;
}
static unsigned reference(const uint32_t *s,unsigned mask,unsigned r,unsigned pos,
                          unsigned step,uint32_t *out,unsigned n) {
    for(unsigned i=0;i<n;++i) {
        const short *c=usb_coeff[(pos>>11)&31];
        unsigned base=r+(pos>>16);
        int32_t l=0,h=0;
        for(unsigned j=0;j<12;++j) {
            uint32_t v=s[(base+j)&mask];
            l+=(int16_t)v*c[j];
            h+=(int16_t)(v>>16)*c[j];
        }
        out[i]=(uint16_t)filter_pcm(l)|((uint32_t)(uint16_t)filter_pcm(h)<<16);
        pos+=step;
    }
    return pos;
}
int main(void) {
    uint32_t ring[512], window[68], a[49], b[49];
    unsigned long cases=0;
    for(unsigned pattern=0;pattern<5;++pattern) {
        for(unsigned i=0;i<512;++i)
            ring[i]=pattern==0?next():pattern==1?0x80007fffu:pattern==2?0x7fff8000u:
                    pattern==3?(i&1?0x80008000u:0x7fff7fffu):0;
        for(unsigned start=0;start<512;++start)
            for(unsigned phase=0;phase<32;++phase)
                for(unsigned k=0;k<3;++k) {
                    unsigned step=(unsigned[]){60211,65536,71332}[k],pos=phase<<11;
                    unsigned n=49;
                    assert(reference(ring,511,start,pos,step,a,n)==
                           filter_stereo(ring,511,start,pos,step,b,n));
                    assert(!memcmp(a,b,n*sizeof *a));
                    for(unsigned j=0;j<68;++j) window[j]=ring[(start+j)&511];
                    assert(reference(window,~0u,0,pos,step,a,n)==
                           filter_stereo(window,~0u,0,pos,step,b,n));
                    assert(!memcmp(a,b,n*sizeof *a));
                    cases+=2;
                }
    }
    printf("ASRC bit-exact: %lu cases\n",cases);
    return 0;
}
