// SPDX-License-Identifier: GPL-3.0-only
// CLASSIC FUZZ. Current is in mA, resistance in kOhms, and voltage in V.
#include "drive-common.h"
#include "attack.h"

#ifndef CLASSIC_OS
#define CLASSIC_OS 2
#endif
#define RATE (48000.f * CLASSIC_OS)

enum { FUZZ, TONE, VOLUME, BUFFER, CLEAN_UP, Q1_BIAS, Q2_BIAS, TRANSISTORS,
       WET_KNOBS, DRY_MIX = WET_KNOBS, KNOBS };
enum { BC108, AC128, MOS };

// AC128 at 27 C in the mirrored circuit with 20k/5.85k collectors.
// Junction leakage is already in the DC point. Only the small reverse
// current remains at cutoff, not its open-base beta multiple.
#define GE_VB .227884f
#define GE_VE .87209f

#define RC1_KOHM 20.f

// Constants are selected as immediates for the relocation-free LLFX ABI.
#define DEVICE(t, si, ge, fet) ((t)==BC108 ? (si) : ((t)==AC128 ? (ge) : (fet)))

// Fitted in drive-profiler/classic_fuzz against the training captures.
#define CAL_INPUT_GAIN 0.62759284f
#define CAL_COLLECTOR_SCALE 0.96532939f
#define CAL_BUFFER_HP_HZ 25.386293f
#define CAL_INPUT_LP_HZ 5723.4523f
#define CAL_V80_HP_HZ 40.213768f
#define CAL_V100_HP_HZ 190.84899f
#define CAL_V80_TAPER 0.96431928f
#define CAL_Q1_KNEE 2.8f
#define CAL_Q2_KNEE 3.5f
#define CAL_SATURATION_RAIL 1.0260543f
#define CAL_BLOCKING_SHIFT -0.28714218f
#define CAL_EMITTER_AC 0.96896356f
#define CAL_FUZZ_WIPER 0.99999922f
#define CAL_BUFFER_LOW_KNEE 0.06f
#define CAL_BUFFER_HIGH_KNEE 1.5f
#ifdef CLASSIC_HOST_FIT
enum {
    FIT_INPUT_GAIN,
    FIT_COLLECTOR_SCALE,
    FIT_BUFFER_HP_HZ,
    FIT_INPUT_LP_HZ,
    FIT_V80_HP_HZ,
    FIT_V100_HP_HZ,
    FIT_V80_TAPER,
    FIT_Q1_KNEE,
    FIT_Q2_KNEE,
    FIT_SATURATION_RAIL,
    FIT_BLOCKING_SHIFT,
    FIT_EMITTER_AC,
    FIT_FUZZ_WIPER,
    FIT_BUFFER_LOW_KNEE,
    FIT_BUFFER_HIGH_KNEE,
};
#define CAL(name) (f ? f[FIT_ ## name] : CAL_ ## name)
static const float fitted[] = {
    CAL_INPUT_GAIN, CAL_COLLECTOR_SCALE, CAL_BUFFER_HP_HZ,
    CAL_INPUT_LP_HZ, CAL_V80_HP_HZ, CAL_V100_HP_HZ,
    CAL_V80_TAPER, CAL_Q1_KNEE, CAL_Q2_KNEE,
    CAL_SATURATION_RAIL, CAL_BLOCKING_SHIFT, CAL_EMITTER_AC,
    CAL_FUZZ_WIPER, CAL_BUFFER_LOW_KNEE, CAL_BUFFER_HIGH_KNEE,
};
#else
#define CAL(name) CAL_ ## name
#endif

// Kept as states rather than a look-up table so bias and transistor changes
// remain continuous and interact with the input and emitter capacitors.
typedef struct {
    float limit_knee, vbe1, vbe2, leak, width, knee2, rail2;
    float feedback, source_weight, rail_bias, inter_gain, resistance_cap, base_current, gain1;
    float wiper, charge_step, charge_gain, cap_start, cap_offset, q1_shift;
    float emitter_r, limit_gain, source_step, source_gain, input_lp, input_hp;
    float output_gain, output_hp, shelf, drive_bias;
    float guitar_g, guitar_a1, guitar_a2, cleanup;
} Circuit;

typedef struct {
    Circuit c;
    EqHistory guitar;
    LlfxVolume level, shelf;
    uint8_t knobs[WET_KNOBS];
    int32_t dry[2];
    float source_scale, inverse_scale;
    unsigned slew, collect, quiet, attack_cooldown, window;
    uint8_t attack_armed, init, fade, source_ready;
    float cutoff, source_lp, coupling, charge, previous, blocking;
    float full1, full2, half1, output_dc, tone;
    float held, attack_peak, rms, clean_amount;
    float attack_fast, attack_slow, last, from, peak, prev_peak;
    float fuzz, bias1, bias2;
} Classic;

#ifndef CLASSIC_HOST_FIT
_Static_assert(sizeof(Classic) == 320, "manifest state_bytes");
#endif

INL float clamp(float x, float lo, float hi)
{
    return x < lo ? lo : (x > hi ? hi : x);
}

// Share a single control-rate polynomial across all five sites.
static __attribute__((noinline)) float control_exp2(float x)
{
    return eq_exp2(x);
}

INL float pole(float hz, float rate)
{
    float g = 3.14159265f * hz;
    return g / (rate + g);
}

// Smooth one-sided conduction. Both slope and value are continuous.
INL float positive(float x, float w)
{
    if (x >= w) return x;
    if (x <= -w) return 0.f;
    float q = x + w;
    return .25f*q*(q/w);
}

INL float root(float x)
{
    union { float f; uint32_t i; } u = {x};
    u.i = 0x5f375a86u - (u.i >> 1);
    float r = u.f, h = .5f*x;
    r *= 1.5f - h*r*r;
    return x * (r * (1.5f - h*r*r));
}

INL void configure(Classic *s, const uint8_t *p, const float *f)
{
    Circuit *c = &s->c;
    (void)f;
    unsigned tr = p[TRANSISTORS];
    const float rc1 = RC1_KOHM;
    const float rc2 = DEVICE(tr,4.65f,5.85f,4.65f);
    const float b2 = DEVICE(tr,330.f,105.f,330.f);
    const float vbe1 = DEVICE(tr,.610f,GE_VB,1.8798f);
    const float vbe2 = DEVICE(tr,.622f,.24975f,.6206f);
    const float ei = DEVICE(tr,.808f,GE_VE,.7833f);
    const float supply = 9.22f, fb = 123.f;
    // Near-uniform dB steps in the midband. Sweep the remaining emitter
    // resistance exponentially, then drive the pair up to 12 dB harder.
    // Normalize with 1/(1-2^-5.5). The extension adds 0.48 dB/step.
    float travel = s->fuzz * (1.f/75.f);
    float wiper = travel >= 1.f ? 1.f : (1.f-control_exp2(-5.5f*travel))*1.02259640f;
    float drive = travel > 1.f ? control_exp2(.079726274f*(s->fuzz-75.f)) : 1.f;
#ifdef CLASSIC_HOST_FIT
    // The identification harness addresses the physical pot directly.
    if (f) { wiper = .01f*s->fuzz; drive = 1.f; }
#endif
    wiper = clamp(wiper * CAL(FUZZ_WIPER), 0.f, 1.f);
    c->wiper = wiper/(wiper+.0051f);
    c->emitter_r = 1.f-wiper + .0051f*c->wiper;
    c->charge_step = 1000.f / (22e-6f * 1e6f * RATE * (wiper+.0051f));
    // Transport the DC charge with the moving tap. At zero travel
    // the capacitor is grounded, so use the filtered collector current.
    if (s->init && c->charge_gain != wiper)
        s->charge = wiper * (c->charge_gain > 0.f ? s->charge/c->charge_gain : -s->output_dc);
    c->charge_gain = wiper;
    float source = p[BUFFER] ? 10.f : 6.4f;
    c->source_step = 1000.f / (2.2f * RATE * source);
    c->source_gain = drive * (p[BUFFER] ? CAL(INPUT_GAIN) : .90f*CAL(INPUT_GAIN));
    c->input_hp = pole(CAL(BUFFER_HP_HZ), 48000.f);
    c->input_lp = pole(CAL(INPUT_LP_HZ), 48000.f);
    float to_rail = tr == MOS ? 1.f/680.f : 0.f;
    float to_ground = tr == MOS ? 1.f/1000.f : 0.f;
    float load = 1.f/(1.f/source + 1.f/fb + to_rail + to_ground);
    c->feedback = load/fb;
    c->source_weight = load/source;
    c->rail_bias = load*to_rail*supply;
    c->vbe2 = vbe2;
    c->leak = DEVICE(tr,0.f,.000125f,0.f);
    // GE Q1: (1/gm + RE + RB/beta) * Ic at 396 uA. The fitted
    // silicon knee would soften the active region of the Ge stage.
    float knee = DEVICE(tr,.027f*CAL(Q1_KNEE),.0356f,0.f);
    c->width = knee*2.7f;
    c->knee2 = DEVICE(tr,.040f,.072f,.036f)*CAL(Q2_KNEE);
    c->limit_knee = c->knee2*1.6f;
    // Q1 injection and Q2 collector compliance are separate controls.
    float a = .02f*(s->bias1-50.f);
    float b = .02f*(s->bias2-50.f);
    c->q1_shift = a*(tr == MOS ? .22f + 1.50f*a*a : .052f + .27f*a*a);
    c->vbe2 += b*(.13f + 1.10f*b*b);
    c->rail2 = (supply-DEVICE(tr,.080f,.063f,.080f)) * (1.f-.99f*b*b*(b < 0.f));
    // A fitted AC degeneration factor leaves the nominal DC resistance
    // and emitter voltage intact. The equivalent source carries the offset.
    c->cap_offset = (1.f-CAL(EMITTER_AC))*c->emitter_r*ei;
    c->emitter_r *= CAL(EMITTER_AC);
    float active = 1.f / (1.f + rc1 / (b2*c->emitter_r));
    float feedback_resistance = c->feedback*rc1*active;
    c->inter_gain = active/c->emitter_r;
    c->resistance_cap = c->feedback*(1.f-active);
    c->q1_shift += c->rail_bias+c->feedback*active*(supply-c->vbe2);
    c->base_current = load*DEVICE(tr,1.f/240.f,1.f/75.7f,0.f);
    float iq = (supply - vbe2 - (1.f+rc1/b2)*ei)/rc1;
    c->cap_start = -vbe1;
    if (tr == MOS) {
        c->gain1 = feedback_resistance;
        c->vbe1 = vbe1 - root(iq*.04444444f);
    } else {
        float forward = iq-c->leak;
        float resistance = c->base_current + feedback_resistance + knee/iq;
        // Both nominal currents exceed the soft knee. Only trial fits
        // can move that knee into the quiescent operating point.
        float knee_input = forward;
#ifdef CLASSIC_HOST_FIT
        if (f && forward < c->width) knee_input = 2.f*root(c->width*forward)-c->width;
#endif
        c->gain1 = 1.f/resistance;
        c->vbe1 = vbe1 + c->base_current*forward + feedback_resistance*iq - knee_input*resistance;
    }
    c->drive_bias = CAL(BLOCKING_SHIFT)*DEVICE(tr,1.f,.50f,.35f);
    c->rail2 *= CAL(SATURATION_RAIL);
    c->limit_gain = 1.f/(c->emitter_r + rc2);
    c->output_gain = .68f*CAL(COLLECTOR_SCALE);
    // Fixed post-Q2 trim to match HM2 at factory defaults. Keep the
    // offline circuit fit in the original capture's voltage scale.
#ifdef CLASSIC_HOST_FIT
    if (!f)
#endif
        c->output_gain *= .68198509f;

    // Loaded 470k audio pot and output coupling. Fit endpoint poles on
    // the two buffered series; interpolate across the wiper travel.
    float volume = (control_exp2(.04f*p[VOLUME])-1.f)*(1.f/15.f);
    // Give the center of the control a useful gain without changing
    // the two identified hardware positions, 80 and 100.
    if (p[VOLUME] < 80) {
        float u = p[VOLUME]*(1.f/80.f);
        volume += 1.05f*u*u*(1.f-u);
    }
    float position80 = (control_exp2(3.2f)-1.f)*(1.f/15.f);
    float sweep = clamp((volume-position80)/(1.f-position80), 0.f, 1.f);
    c->output_hp = pole(CAL(V80_HP_HZ) + (CAL(V100_HP_HZ)-CAL(V80_HP_HZ))*sweep, 48000.f);
    c->output_gain *= volume*(1.f + (CAL(V80_TAPER)-1.f)*(1.f-sweep));
    c->shelf = control_exp2(.01993f*((float)p[TONE]-50.f))-1.f;
    c->cleanup = .01f*p[CLEAN_UP];

    // Bilinear coefficients for 8.6k, 4 H and 570 pF with each load.
    // DC is normalized because the input stage already models its load.
    if (!p[BUFFER]) {
        c->guitar_g = DEVICE(tr,.344927447f,.388238936f,.244495872f);
        c->guitar_a1 = DEVICE(tr,.231013180f,.173058632f,.614870546f);
        c->guitar_a2 = DEVICE(tr,.079682786f,.067188099f,.150333310f);
    }
}

INL float first_current(const Circuit *c, float base, unsigned transistor)
{
    if (transistor == MOS) {
        // Invert I_D plus square-root gate overdrive with source feedback.
        float over = positive(base, .055f);
        float linear = 2.f*over/(root(.04444f+4.f*c->gain1*over)+.2108185f);
        return linear*linear;
    }
    return positive(base*c->gain1, c->width) + c->leak;
}

INL float second_current(const Circuit *c, float current1, float k)
{
    float inter = 9.22f-RC1_KOHM*current1;
    float limit = (c->rail2-k)*c->limit_gain;
    float ie = positive((inter-c->vbe2-k)*c->inter_gain, c->knee2);
    return clamp(ie-positive(ie-limit, c->limit_knee), 0.f, 3.f);
}

INL float pair(Classic *s, float x, unsigned transistor)
{
    const Circuit *c = &s->c;
    float k = c->wiper*s->charge+c->cap_offset;
    float input = x-s->coupling;
    // Eliminate Q2's emitter current in its forward region. Its emitter
    // voltage feeds Q1's base node through R4/TP2 on the C3 device side.
    float base = c->source_weight*input+c->resistance_cap*k+c->q1_shift-c->vbe1
                 + c->drive_bias*s->blocking;
    float current1 = first_current(c, base, transistor);
    float current2 = second_current(c, current1, k);
    float emitter = k + c->emitter_r*current2;
    // C1 on the FUZZ wiper, with 5R1 in series. C3's charge uses the
    // actual emitter voltage, including Q2 cutoff and saturation.
    s->charge += c->charge_step*(c->charge_gain*current2-s->charge);
    float vbase = c->source_weight*input+c->feedback*emitter+c->rail_bias
                  - c->base_current*(current1-c->leak);
    if (transistor != MOS) {
        float nominal = transistor == BC108 ? .610f : GE_VB;
        vbase = clamp(vbase, nominal-.105f, nominal+.23f);
    }
    s->coupling += c->source_step*(input-vbase);
    return -current2;
}

INL float pickup(Classic *s, float x, unsigned transistor, float amount)
{
    const Circuit *c = &s->c;
    float lo;
    eq_integrate(&s->guitar, x, c->guitar_g, c->guitar_a1, c->guitar_a2, &lo);
    float loaded = x + DEVICE(transistor,.90f,.97f,.56f)*(lo-x);
    float recovered = loaded + amount*(x-loaded);
    // The buffer HP and this shelf never run together. Their shared
    // integrator is reset at every BUFFER transition.
    // Keep the v2 pole. At full recovery the tilt runs from -7.5 dB
    // at DC to +12 dB at the top, independent of the FUZZ setting.
    float low_band = low(recovered, &s->cutoff, pole(2200.f, 48000.f));
    return recovered + amount*(2.98107171f*recovered - 3.55937520f*low_band);
}

INL float buffer(Classic *s, float x, const float *f)
{
    (void)f;
    float ac = x-low(x, &s->cutoff, s->c.input_hp);
    // The biased MPSA14 follower has finite travel and an asymmetric limit.
    float bound = ac < 0.f ? 2.12f*CAL(BUFFER_LOW_KNEE) : 5.7f*CAL(BUFFER_HIGH_KNEE);
    float n = ac/bound;
    float d = 1.f+n*n;
    return s->c.source_gain*ac*root(d)/d;
}

INL float cleanup(Classic *s, const int32_t *raw, const int32_t *pcm, unsigned frame)
{
    // Profile 1 has RAW INPUT and uses the SDK's shared onset detector.
    int32_t dry[2] = {pcm[0], pcm[1]};
    if (raw) {
        dry[0] = llfx_raw_input_sample(raw, frame, 0);
        dry[1] = llfx_raw_input_sample(raw, frame, 1);
    }
    float left = __builtin_fabsf(llfx_pcm_to_volts(dry[0]));
    float right = __builtin_fabsf(llfx_pcm_to_volts(dry[1]));
    float level = left > right ? left : right;
    // Scale only the detector floors. Actual pick level and the CLEAN UP
    // depth curve stay in physical volts, preserving guitar volume changes.
    float floor_scale = .50118723f*s->source_scale;
    if (llfx_attack_threshold(dry, &s->attack_fast, &s->attack_slow, &s->attack_cooldown,
                              &s->attack_armed, 12000.f*floor_scale)) {
        s->attack_armed = 0;
        s->attack_cooldown = LLFX_ATTACK_COOLDOWN;
        s->collect = 672;
        s->attack_peak = level;
        s->peak = s->prev_peak = 0.f;
        s->window = 0;
    }
    s->rms += .00065f*(level-s->rms);
    if (s->collect) {
        if (level > s->attack_peak) s->attack_peak = level;
        if (!--s->collect) s->held = s->attack_peak;
    } else {
        if (level > s->peak) s->peak = level;
        if (++s->window == 2160) {
            // Estimate the source from strong playing on the existing 45 ms
            // clock. The rectified envelope averages over ~32 ms. Follow
            // stronger playing immediately, relax over ~4.5 s of active
            // playing and freeze on quiet notes, tails and pauses. A 100 mV
            // reference matches v7. Never raise the floors above v7.
            if (s->rms > .0125f) {
                float scale = clamp(10.f*s->rms, .5f, 1.f);
                if (scale < s->source_scale && s->source_ready)
                    scale = s->source_scale + .01f*(scale-s->source_scale);
                s->source_scale = scale;
                s->inverse_scale = 1.f/scale;
                s->source_ready = 1;
            }
            // Slow legato and knob adaptation on plateaus. A falling
            // peak train retains the original note's estimate.
            if (s->peak > .004f*floor_scale && s->peak > s->prev_peak*.988f)
                s->held += .065f*(s->peak-s->held);
            s->prev_peak = s->peak;
            s->peak = 0.f;
            s->window = 0;
        }
    }
    if (s->rms < .0018f*floor_scale) {
        if (s->quiet < 14400) ++s->quiet;
        else if (!s->collect) {
            // After the 300 ms hold, ease back in ~650 ms in silence.
            // A lingering 0.05-0.25 mV envelope stretches this time
            // constant up to ~6.9 s without tracking individual pitches.
            float env = s->rms*s->inverse_scale;
            float tail = clamp((env-.00005f)*5000.f, 0.f, 1.f);
            s->held += (.000032f-.000029f*tail)*(.20f-s->held);
        }
    } else s->quiet = 0;
    float depth = clamp((.20f-s->held)*5.5f, 0.f, 1.f);
    s->clean_amount += .00052f*(s->c.cleanup*depth - s->clean_amount);
    return s->clean_amount;
}

INL void ramp(LlfxVolume *v, float target)
{
    if (!v->phase) {
        v->gain = v->target = target;
        v->phase = 1;
    } else if (target != v->target) {
        v->target = target;
        v->step = (target-v->gain)*(1.f/64.f);
        v->phase = 65;
    }
}

INL float tick(Classic *s, float x, unsigned tr, unsigned buffered, float amount, const float *f)
{
    if (buffered) x = buffer(s, x, f);
    else x = s->c.source_gain*pickup(s, x, tr, amount);
    float envelope = clamp(__builtin_fabsf(x)*3.3f, 0.f, 1.f);
    s->blocking += .0013f*(envelope-s->blocking);
    x = low(x, &s->source_lp, s->c.input_lp);
#if CLASSIC_OS == 2
    float half = pair(s, .5f*(x+s->previous), tr);
    float full = pair(s, x, tr);
    s->previous = x;
    float y = (full+s->full2 + 4.f*(half+s->half1) + 6.f*s->full1)*.0625f;
    s->full2 = s->full1;
    s->full1 = full;
    s->half1 = half;
#else
    float y = pair(s, x, tr);
#endif
    y -= low(y, &s->output_dc, s->c.output_hp);
    y += llfx_volume_tick(&s->shelf)*(y-low(y, &s->tone, pole(1800.f, 48000.f)));
    return y*llfx_volume_tick(&s->level);
}

// Cold equilibrium includes both soft knees. At DC the capacitor currents
// vanish. For a candidate Q2 current, solve the implicit Q1 base equation
// analytically and use the exact audio-rate Q2 transfer for the residual.
INL float dc_gate(const Circuit *c, unsigned tr, float k, float emitter, float to_base)
{
    float gate = to_base*(c->feedback*emitter+c->rail_bias);
    if (tr == MOS) return gate;
    float bias = c->resistance_cap*k+c->q1_shift-c->vbe1;
    float p = (c->source_weight*gate+bias)*c->gain1;
    float q = c->source_weight*to_base*c->base_current*c->gain1;
    float width = c->width;
    float forward = p/(1.f+q);
    if (forward < width) {
        float soft = p+width;
        float u = soft > 0.f ? soft/(root(width+q*soft)+root(width)) : 0.f;
        forward = u*u;
    }
    float nominal = tr == BC108 ? .610f : GE_VB;
    return clamp(gate-to_base*c->base_current*forward, nominal-.105f, nominal+.23f);
}

static __attribute__((noinline)) void start(Classic *s, unsigned transistor)
{
    const Circuit *c = &s->c;
    s->blocking = 0.f;
    float current = DEVICE(transistor,.808f,GE_VE,.7833f);
    float gate = -c->cap_start;
    if (c->charge_gain >= .95f || s->bias1 != 50.f || s->bias2 != 50.f) {
        float reactance = c->wiper*c->charge_gain;
        float to_base = 1.f/(1.f-c->source_weight);
        float lo = 0.f, hi = 3.f;
        for (unsigned i=0; i<23; ++i) {
            current = .5f*(lo+hi);
            float k = c->cap_offset+reactance*current;
            gate = dc_gate(c, transistor, k, k+c->emitter_r*current, to_base);
            float base = c->source_weight*gate+c->resistance_cap*k+c->q1_shift-c->vbe1;
            float found = second_current(c, first_current(c, base, transistor), k);
            if (found < current) hi = current;
            else lo = current;
        }
        if (hi < .00004f) current = 0.f;
    }
    s->coupling = -gate;
    s->charge = current*c->charge_gain;
    float dc = pair(s, 0.f, transistor);
    s->full1 = s->full2 = s->half1 = s->output_dc = dc;
}

void llfx_process(void *state, const uint8_t *port, int32_t *pcm, unsigned frames)
{
    Classic *s = state;
    const uint8_t *p = llfx_parameter_data(port);
    unsigned buffered = p[BUFFER], tr = p[TRANSISTORS];
    unsigned cleaning = !buffered && p[CLEAN_UP];
    if (buffered) s->knobs[CLEAN_UP] = p[CLEAN_UP];
    unsigned changed = !unchanged(s->knobs, p, WET_KNOBS);
    unsigned switched = s->knobs[BUFFER] != buffered || s->knobs[TRANSISTORS] != tr;
    if (!s->init) {
        s->fuzz = p[FUZZ];
        s->bias1 = p[Q1_BIAS];
        s->bias2 = p[Q2_BIAS];
    } else if (changed && (s->knobs[FUZZ]!=p[FUZZ] || s->knobs[Q1_BIAS]!=p[Q1_BIAS] || s->knobs[Q2_BIAS]!=p[Q2_BIAS])) {
        s->slew = 64;
    }
    if (s->slew) {
        unsigned n = s->slew < frames ? s->slew : frames;
        float k = (float)n/s->slew;
        s->fuzz += k*(p[FUZZ]-s->fuzz);
        s->bias1 += k*(p[Q1_BIAS]-s->bias1);
        s->bias2 += k*(p[Q2_BIAS]-s->bias2);
        s->slew -= n;
        changed = 1;
    }
    if (changed || !s->init) {
        configure(s, p, (const float *)0);
        if (!s->init && (p[Q1_BIAS] != 50 || p[Q2_BIAS] != 50)) ramp(&s->level, 0.f);
        ramp(&s->level, s->c.output_gain);
        ramp(&s->shelf, s->c.shelf);
        if (!s->init || s->knobs[TRANSISTORS] != tr) start(s, tr);
        if (s->init && switched) {
            s->from = s->last;
            s->fade = 96;
        }
        if (s->knobs[BUFFER] != buffered) {
            s->guitar = (EqHistory){0};
            s->cutoff = s->clean_amount = 0.f;
        }
        if (cleaning && (!s->init || s->knobs[BUFFER] || !s->knobs[CLEAN_UP])) {
            s->collect = s->quiet = s->window = 0;
            s->source_scale = s->inverse_scale = 1.f;
            s->source_ready = 0; // v7 until a clear reference is available
            s->held = .20f;
            s->attack_peak = s->rms = s->peak = s->prev_peak = 0.f;
            s->attack_fast = s->attack_slow = 0.f;
            s->attack_cooldown = 0;
            s->attack_armed = 1;
        }
        s->init = 1;
        for (unsigned j=0; j<WET_KNOBS; ++j) s->knobs[j] = p[j];
    }
    float mix = .01f*p[DRY_MIX];
    const int32_t *raw = cleaning ? llfx_raw_input(port) : 0;
    for (unsigned i=0; i<frames; ++i, pcm+=2) {
        float x = llfx_pcm_to_volts(llfx_mono(pcm));
        float amount = 0.f;
        if (cleaning) amount = cleanup(s, raw, pcm, i);
        else if (!buffered && s->clean_amount > 1e-5f) amount = s->clean_amount *= .990f;
        float y = tick(s, x, tr, buffered, amount, (const float *)0);
        if (s->fade) {
            if (s->fade == 96) s->from -= y;
            y += s->from*((float)s->fade*(1.f/96.f));
            --s->fade;
        }
        s->last = y;
        // Match the wet path's one-frame latency even while DRY MIX is off.
        // Add the stereo slot input independently of the mono fuzz volume.
        int32_t l = s->dry[0], r = s->dry[1];
        s->dry[0] = pcm[0];
        s->dry[1] = pcm[1];
        int32_t wet = llfx_volts_to_pcm(y);
        pcm[0] = llfx_audio_sample(wet + mix*l);
        pcm[1] = llfx_audio_sample(wet + mix*r);
    }
}
