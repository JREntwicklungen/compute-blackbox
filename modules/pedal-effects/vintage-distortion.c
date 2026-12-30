// SPDX-License-Identifier: GPL-3.0-only
// VINTAGE DISTORTION. Reduced TA7136 signal path at 2x.
// Effective component values and knees from multi-level measurements.
#include "calibration.h"
#include "volume.h"
#define LOCAL static __attribute__((noinline))
#define INL static inline __attribute__((always_inline))
_Static_assert(LLFX_SAMPLE_RATE == 48000, "48 kHz only");

enum {
    HP, PRE, TILT, QGAIN, QPOS, QNEG, COUPLING, FB, SHELF, DRIVE, BAND,
    DP, DN, KNEE, CHARGE, BIAS, OUTPUT, GAIN, B0, B1, B2, A1, A2, COUNT
};
typedef struct {
    float c[COUNT], target[COUNT];
    float input, pre, base, diode, coupling, feedback, rc, output;
    float x1, x2, y1, y2;
    float in[7], mid[7], delay[3];
    int32_t dry[14];
    unsigned key;
    uint16_t index, ramp, startup, reserved;
    LlfxVolume level;
} Vintage;
_Static_assert(sizeof(Vintage)==384,"manifest state size");

INL float pole(float hz) {
    return hz/(30557.74907f+hz); // 96 kHz trapezoidal integrator
}

// R16/C12 and C11/R15/R17, coupled by VR3 (20k), loaded by VR2 (100k).
// Eliminate the wiper, solve the two nodal equations and bilinear transform
// the resulting quadratic at 48 kHz. Units: kOhm, nF. No endpoint division.
LOCAL void tone(float *c, float t, float c11, float c12, float r15)
{
    float u=1.f-t,w=1.f/(1.f+.2f*u*t);
    const float g=1.f/6.8f;
    float a=g+.05f+.01f*u*u*w,b=g+.05f+.01f*t*t*w,x=-.05f+.01f*u*t*w;
    float h=.096f*c11,l=.096f*c12,r=r15*h;
    float d0=a*b-x*x,d1=d0*r+l*b+a*h,d2=l*(b*r+h);
    float n0=g*(u*b-t*x),n1=n0*r+h*(u*g+t*a-u*x),n2=h*t*l;
    float z=1.f/(d0+d1+d2);
    c[A1]=2.f*(d2-d0)*z;
    c[A2]=(d1-d0-d2)*z;
    z*=w;
    c[B0]=(n0+n1+n2)*z;
    c[B1]=2.f*(n0-n2)*z;
    c[B2]=(n0-n1+n2)*z;
}

LOCAL float travel(float d,float v20,float v50,float v70,float v80,float v90,float v100)
{
    if(d<20.f) return 1.f+d*.05f*(v20-1.f);
    if(d<50.f) return v20+(d-20.f)*(1.f/30.f)*(v50-v20);
    if(d<70.f) return v50+(d-50.f)*.05f*(v70-v50);
    if(d<80.f) return v70+(d-70.f)*.1f*(v80-v70);
    if(d<90.f) return v80+(d-80.f)*.1f*(v90-v80);
    return v90+(d-90.f)*.1f*(v100-v90);
}

// Detector and rail constants referred to the diode voltage. The absolute
// capture calibration is unknown. The output law approximates loading
// across both pot travels, with one fixed digital scale per family.
LOCAL void configure(float *c, float d, float t, unsigned mod)
{
    float v;
    if(mod){
        c[HP]=pole(191.9235f); c[PRE]=pole(241.6915f); c[TILT]=-0.436732f;
        c[QGAIN]=-11.10200f; c[QPOS]=1.f/2.016904f; c[QNEG]=1.f/1.625358f;
        c[COUPLING]=pole(13.78971f); c[FB]=pole(180.0000f+5.825534f*d); c[SHELF]=0.995351f;
        c[BAND]=pole(15399.99f-81.40868f*d);
        c[KNEE]=3.673337f; c[CHARGE]=pole(55.31679f); c[BIAS]=-4.2382238f;
        c[OUTPUT]=pole(107.86858f);
        c[GAIN]=0.52143330f*(1.f-0.219992f*(t-.5f)
                          +d*(.00348653f-.000032347f*d));
        tone(c,t-0.520000f*t*(1.f-t),56.33237f,100.61457f,0.65000f);
        v=travel(d,1.025000f,1.949567f,2.797819f,3.460000f,10.290111f,17.746557f);
        c[DP]=1.536025f; c[DN]=1.463975f;
    } else {
        c[HP]=pole(48.7575f); c[PRE]=pole(627.9332f); c[TILT]=-0.884821f;
        c[QGAIN]=-188.98688f; c[QPOS]=1.f/1.304988f; c[QNEG]=1.f/3.105126f;
        c[COUPLING]=pole(21.46875f); c[FB]=pole(30.0830f); c[SHELF]=1.f;
        c[BAND]=pole(9886.90f-16.34651f*d);
        c[DP]=1.514892f; c[DN]=1.485108f;
        c[KNEE]=9.527866f; c[CHARGE]=pole(19.79532f); c[BIAS]=2.879165f;
        c[OUTPUT]=pole(75.71131f);
        c[GAIN]=0.43010787f*(1.f-0.418000f*(t-.5f)
                          -d*(.00137066f-.000005484f*d));
        tone(c,t-0.184194f*t*(1.f-t),23.29446f,104.84660f,2.29057f);
        v=travel(d,1.156221f,1.717537f,2.711884f,4.837283f,12.979353f,17.860579f);
    }
    c[QGAIN]/=LLFX_BLACK_BOX_FS_VOLTS_PEAK;
    c[GAIN]*=LLFX_BLACK_BOX_FS_VOLTS_PEAK;
    c[DRIVE]=v;
    c[SHELF]*=1.f/v-1.f;
}

INL float low(float x,float *s,float k)
{
    float b=(x-*s)*k,y=*s+b;
    *s=y+b;
    return y;
}

INL float transistor(float x,float slope)
{
    // Bounded inverse square root as in PV53. Two Newton steps, x*x>=0.
    float u=x*slope,q=1.f+u*u;
    union {float f; uint32_t i;} bits={q};
    bits.i=0x5f375a86u-(bits.i>>1);
    float r=bits.f,h=.5f*q;
    r*=1.5f-h*r*r;
    r*=1.5f-h*r*r;
    return x*r;
}

INL float step(Vintage *s, const float *c, float x)
{
    x-=low(x,&s->input,c[HP]);
    x=(x+c[TILT]*low(x,&s->pre,c[PRE]))*c[QGAIN];
    // Q2 base current and coupling charge change the duty cycle on attack.
    if(c[BIAS]>0.f){
        float over=-x-c[KNEE];
        x+=c[BIAS]*low(over>0.f?over:0.f,&s->base,c[CHARGE]);
    }
    float v=transistor(x,x>0.f?c[QPOS]:c[QNEG]);
    v-=low(v,&s->coupling,c[COUPLING]);
    // Frequency-dependent closed-loop gain, bandwidth and shunt clipping.
    v=(v+c[SHELF]*low(v,&s->feedback,c[FB]))*c[DRIVE];
    v=low(v,&s->rc,c[BAND]);
    // MODDED: a window on the negative swing drives the charge storage.
    // Once both stages saturate the duty cycle becomes more symmetric.
    if(c[BIAS]<0.f){
        float over=-v-c[KNEE];
        if(over>0.555942f) over=0.6031971f-0.085f*over;
        v+=c[BIAS]*low(over>0.f?over:0.f,&s->diode,c[CHARGE]);
    }
    float limit=v>0.f?c[DP]:c[DN];
    if(v>limit) return limit*(1.f-1.f/3.f);
    if(v< -limit) return -limit*(1.f-1.f/3.f);
    float q=v/limit;
    return v*(1.f-q*q*(1.f/3.f));
}

// Same 15-tap polyphase pair and 7-frame stereo DI as TOMMY OD v4.
LOCAL float halfway(float *h,float x)
{
    float y=.62403951f*(h[2]+h[3])-.16664168f*(h[1]+h[4])
           +.06176405f*(h[0]+h[5])-.01916188f*(x+h[6]);
    h[6]=h[5]; h[5]=h[4]; h[4]=h[3]; h[3]=h[2];
    h[2]=h[1]; h[1]=h[0]; h[0]=x;
    return y;
}

void llfx_process(void *state,const uint8_t *params,int32_t *pcm,unsigned frames)
{
    Vintage *s=state;
    const uint8_t *p=llfx_parameter_data(params);
    unsigned key=1u+p[0]+(p[1]<<8)+(p[4]<<16);
    float *c=s->c;
    if(s->key!=key){
        configure(s->target,p[0],.01f*p[1],p[4]);
        if(!s->key){
            for(unsigned i=0;i<COUNT;i++) c[i]=s->target[i];
            s->startup=64;
        } else s->ramp=((s->key^key)&65536u)?768:192;
        s->key=key;
    }
    llfx_volume_set(&s->level,p[2]);
    float dry=.01f*p[3];
    for(unsigned i=0;i<frames;i++,pcm+=2){
        if(s->ramp){
            float f=1.f/(float)s->ramp--;
            for(unsigned j=0;j<COUNT;j++) c[j]+=(s->target[j]-c[j])*f;
            // Only a ramp can change the active charge detector. Keep the
            // other history clear for reversals without two stores per phase.
            if(c[BIAS]>0.f) s->diode=0.f; else s->base=0.f;
        }
        float x=llfx_pcm_to_volts(llfx_mono(pcm));
        float full=s->in[3],mid=halfway(s->in,x);
        float exact=step(s,c,full);
        // Keep a register spill boundary between the two inline PI32 phases.
        __asm__ volatile("" ::: "memory");
        float fractional=step(s,c,mid);
        float z=.5f*(s->delay[2]+halfway(s->mid,fractional));
        s->delay[2]=s->delay[1]; s->delay[1]=s->delay[0]; s->delay[0]=exact;

        float y=c[B0]*z+c[B1]*s->x1+c[B2]*s->x2+c[A1]*s->y1+c[A2]*s->y2;
        s->x2=s->x1; s->x1=z; s->y2=s->y1; s->y1=y;
        y-=low(y,&s->output,c[OUTPUT]);
        // The host scrubs histories on bypass. Fade in the wet filter startup
        // while leaving TOMMY's digital stereo path and its delay untouched.
        if(s->startup) y*=(64u-s->startup--)*(1.f/64.f);
        int32_t wet=llfx_volts_to_pcm(y*c[GAIN]*llfx_volume_tick(&s->level));
        unsigned j=s->index;
        int32_t l=s->dry[j],r=s->dry[j+1];
        s->dry[j]=pcm[0]; s->dry[j+1]=pcm[1]; s->index=j==12?0:j+2;
        // Keep filling the delay ring at zero mix for immediate MIDI changes.
        if(dry==0.f){
            pcm[0]=pcm[1]=wet;
        } else {
            pcm[0]=llfx_audio_sample(wet+dry*l);
            pcm[1]=llfx_audio_sample(wet+dry*r);
        }
    }
}
