// SPDX-License-Identifier: GPL-3.0-only
// Adapted from NEBULA's gx_engine.c by the NEBULA/OpenPocket contributors.
// COMPUTE port, November 2026. See README.md for the source revision.
#include "gx_engine.h"
#include "levels.h"

_Static_assert(sizeof(Nebel) == 67584, "manifest state size");
enum { GX_RESUME = 128, GX_GAIN_RAMP = 512 };

INLINE float random01(Nebel *e)
{
    uint32_t x = e->random;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    e->random = x;
    return (x >> 8) * (1.f / 16777216.f);
}

INLINE float clamp(float x, float low, float high)
{
    return x < low ? low : x > high ? high : x;
}

INLINE float inv_root(float x)
{
    union { float value; uint32_t bits; } r = {x};
    r.bits = 0x5f375a86u - (r.bits >> 1);
    float a = r.value;
    a *= 1.5f - .5f*x*a*a;
    return a;
}

INLINE float root(float x)
{
    float a = inv_root(x);
    return x*a*(1.5f - .5f*x*a*a);
}

INLINE float smooth(float x) { return x*x*(3.f-2.f*x); }

INLINE float window(float phase, float shape)
{
    float edge = phase < .5f ? phase : 1.f-phase;
    float hann = smooth(2.f*edge);
    if (shape >= 1.f) {
        float tukey = edge >= .1f ? 1.f : smooth(10.f*edge);
        return hann + (shape-1.f)*(tukey-hann);
    }
    // NEBULA's 4% attack, exponential decay and 3% closing ramp.
    float pluck = 25.f*phase;
    if (phase >= .04f) {
        float x = (phase-.04f)*(5.5f/16.f);
        pluck = 1.f-x+.5f*x*x;
        pluck *= pluck; pluck *= pluck; pluck *= pluck; pluck *= pluck;
        if (phase > .97f) pluck *= edge*(1.f/.03f);
    }
    return pluck + shape*(hann-pluck);
}

// Translate the compact output level controls to the shared dB scale.
INLINE float output_gain(unsigned value)
{
    if (!value) return 0.f;
    return llfx_level_gain(value <= 4 ? 2*value-1 : value+4);
}

// Share the control polynomial across edits and launches to limit SRAM text.
static __attribute__((noinline)) float exp2_shared(float x) { return exp2_control(x); }

INLINE void launch_controls(Nebel *e, const uint8_t *values, float sync_hz)
{
    e->overlap = values[1] >> 2;
    e->sync_hz = sync_hz;
    e->jitter = sync_hz ? 0.f : .85f*(1.f - llfx_bits(values,122,5)/31.f);
    e->launch_step = sync_hz ? sync_hz/GX_RATE :
                     e->overlap/(e->mean_length ? e->mean_length : e->size*(1.f+.25f*e->variation));
}

INLINE void controls(Nebel *e, const uint8_t *values)
{
    float size = GX_RATE*.001f*llfx_bits(values,0,10);
    float variation = .01f*llfx_bits(values,127,7);
    float pitch = (int)llfx_bits(values,23,6)-24;
    float spread = llfx_bits(values,29,7)*.01f;
    unsigned scale = llfx_bits(values,36,3);
    float reverse = llfx_bits(values,39,7)*.01f;
    float glide = ((int)llfx_bits(values,80,5)-12)/12.f;
    if (size != e->size || variation != e->variation || pitch != e->pitch ||
        spread != e->spread || scale != e->scale || reverse != e->reverse || glide != e->glide) {
        e->mean_length = 0.f;
    }
    e->size = size;
    e->variation = variation;
    e->pitch = pitch;
    e->spread = spread;
    e->scale = scale;
    e->reverse = reverse;
    if (!e->random || glide != e->glide) {
        e->glide_ratio = exp2_shared(glide);
        e->rate_limit = 8.f/(e->glide_ratio > 1.f ? e->glide_ratio : 1.f);
    }
    e->glide = glide;
    float shape = .02f*llfx_bits(values,16,7);
    if (!e->random || shape != e->shape) e->window_pending = 65;
    e->shape = shape;
    e->position = llfx_bits(values,46,11)*24.f;
    float spray = llfx_bits(values,57,5)/31.f;
    e->spray = GX_RATE*spray*spray;
    e->scan = ((int)llfx_bits(values,62,5)-15)/15.f;
    e->motion_rate = (.02f/GX_RATE)*exp2_shared(llfx_bits(values,70,5)*.256960f);
    e->depth = llfx_bits(values,75,5)/31.f;
    e->width = llfx_bits(values,112,5)/31.f;

    int tone = (int)llfx_bits(values,85,7)-50;
    float lp = tone < 0 ? 10500.f*exp2_shared(tone*.0781378f) : 10500.f;
    float hp = tone > 0 ? 20.f*exp2_shared(tone*.1245764f) : 20.f;
    e->lowpass = 1.f-exp2_shared(lp*(-9.06472f/GX_RATE));
    e->highpass = 1.f-exp2_shared(hp*(-9.06472f/GX_RATE));
    unsigned feedback = llfx_bits(values,92,7);
    e->feedback_target = .0136f*feedback +
        .0014f*clamp((float)feedback-50.f,0.f,50.f) +
        .034f*clamp((float)feedback-80.f,0.f,20.f) +
        .11f*clamp((float)feedback-95.f,0.f,5.f);

    float dry_target = output_gain(llfx_bits(values,99,7));
    float wet_target = output_gain(llfx_bits(values,106,6));
    if (dry_target != e->dry_target || wet_target != e->wet_target) e->gain_ramp = GX_GAIN_RAMP;
    e->dry_target = dry_target;
    e->wet_target = wet_target;
}

INLINE void freeze_control(Nebel *e, const uint8_t *p, int first)
{
    unsigned foot = llfx_bits(e->saved,69,1), latch_mode = llfx_bits(e->saved,68,1);
    unsigned assignment = foot + 4*latch_mode;
    unsigned which = LLFX_FOOT_UP;
    uint8_t count = llfx_foot_presses(p,which);
    if (e->cancel!=p[LLFX_HOLD_CANCEL]) e->latch=0;
    else if (first) e->latch = foot && latch_mode && (count & 1);
    else if (assignment != e->assignment) e->latch = 0;
    else if (foot && latch_mode) e->latch ^= (count ^ e->last_press) & 1;
    e->cancel=p[LLFX_HOLD_CANCEL];
    e->last_press = count;
    e->assignment = assignment;
    unsigned frozen = llfx_bits(e->saved,67,1) || (foot && (latch_mode ? e->latch : llfx_foot_held(p,which)));
    if (frozen != e->frozen) {
        // The launch bound assumes a constant recorder velocity. Promote old
        // fixed steps on either edge. A signed Q16 step (at most 8x) is
        // exactly representable in float. Never demote an in-flight voice.
        for (unsigned j = 0; j < e->voices; ++j) {
            Grain *g = e->grains + j;
            if (!g->multiplier) {
                g->rate = (float)g->step;
                g->multiplier = 1.f;
            }
        }
        e->frozen = frozen;
        e->mean_length = 0.f;
        if (!frozen) {
            e->scan_offset = 0.f;
            e->resume_from = e->history[(e->write-1)&GX_MASK];
            e->resume_left = GX_RESUME;
        }
    }
}

INLINE int scale_offset(Nebel *e)
{
    unsigned range = (unsigned)(e->spread*24.f+.5f);
    int octaves = (int)(range/12);
    int octave = (int)(random01(e)*(2*octaves+1))-octaves;
    // Scale degrees packed as four-bit semitone offsets (the first is 0).
    unsigned notes = 0, count = 1;
    if (e->scale == 2) { notes = 0x70; count = 2; }
    if (e->scale == 3) { notes = 0xb975420; count = 7; }
    if (e->scale == 4) { notes = 0xa875320; count = 7; }
    if (e->scale == 5) { notes = 0xa7530; count = 5; }
    int note = (int)((notes >> (4*(unsigned)(random01(e)*count))) & 15) + 12*octave;
    if (note > (int)range) note -= 12;
    if (note < -(int)range) note += 12;
    return note > (int)range ? 0 : note;
}

INLINE void spawn(Nebel *e)
{
    if (e->voices == GX_VOICES) return;
    float tri = 4.f*(e->motion < .5f ? e->motion : 1.f-e->motion)-1.f;
    float lfo = tri*(2.f-(tri < 0.f ? -tri : tri))*e->depth;
    float st = e->pitch + lfo*.3f;
    if (e->spread > 0.f) st += e->scale ? (float)scale_offset(e) :
                               (2.f*random01(e)-1.f)*e->spread*12.f;
    float rate = clamp(exp2_shared(st/12.f),.03125f,e->rate_limit);
    if (random01(e) < e->reverse) rate = -rate;
    float end_rate = rate*e->glide_ratio, write_rate = e->frozen ? 0.f : 1.f;
    float towards = clamp((rate > end_rate ? rate : end_rate)-write_rate,0.f,8.f);
    float away = clamp(write_rate-(rate < end_rate ? rate : end_rate),0.f,9.f);
    // Bound the whole monotone glide, including its interior extremum relative
    // to the recorder. Shorten an extreme transposition to fit the history.
    const float guard = 320.f;
    float len = e->size*(1.f+e->variation*(1.5f*random01(e)-.5f));
    float travel = towards+away;
    if (travel*len > GX_HISTORY-2.f*guard) len = (GX_HISTORY-2.f*guard)/travel;
    float d = e->position + random01(e)*e->spray + lfo*(.2f*GX_RATE);
    if (e->frozen) {
        d += e->scan_offset;
        d -= GX_HISTORY*(int)(d/GX_HISTORY);
        if (d < 0.f) d += GX_HISTORY;
    }
    d = clamp(d,guard+towards*len,GX_HISTORY-guard-away*len);
    Grain *g = &e->grains[e->voices++];
    g->pos = (e->write << 16) - (uint32_t)(d*65536.f);
    unsigned length = (unsigned)len;
    // Estimate the lifetime after both variation and clipping. A dropped
    // launch never replaces an existing voice or biases the estimate.
    if (!e->sync_hz) {
        float total = (float)length;
        e->mean_length = e->mean_length ? e->mean_length + .0625f*(total-e->mean_length) : total;
        e->launch_step = e->overlap/e->mean_length;
    }
    float inverse_len = 1.f/length;
    g->increment = (uint32_t)(4294967296.f*inverse_len);
    // The final sample is reached before the Q32 phase wraps.
    g->last_phase = (length-1)*g->increment;
    if (e->glide) {
        g->rate = 65536.f*rate;
        g->multiplier = exp2_shared(e->glide*inverse_len);
    } else {
        // Fixed motion starts and ends at least 320 samples from the
        // writer. Truncation drifts < 48000 / 65536 samples over the longest
        // grain, well inside the margin to the 257-sample seam region.
        g->step = (int32_t)(65536.f*rate);
        g->multiplier = 0.f;
    }
    g->phase = 0;
    float pan = .5f+(random01(e)-.5f)*e->width;
    g->left = root(1.f-pan);
    g->right = root(pan);
}

// Smooth cubic soft clip with a +/-0.75 full-scale ceiling.
INLINE float saturate_return(float x)
{
    float u = clamp(x*(1.f/32768.f),-1.f,1.f);
    return 24576.f*u*(1.5f-.5f*u*u);
}

INLINE float convert(Filter *f, float x)
{
    // Both low-pass sections use b1 = 2*b0 for unity passband gain.
    return filter(f+1,(Poles){1.f,-.313856551f,.455936891f},
                  filter(f,(Poles){.058872744f,-.226658571f,.051437586f},x,2.f),2.f);
}

typedef struct { float left, right, energy; } Cloud;

INLINE Cloud render_cloud(Nebel *e)
{
#ifdef __PI32V2__
#define GX_OFFSET(t, f) __builtin_offsetof(t, f)
    _Static_assert(GX_HISTORY == 32768 && sizeof(Grain) == 32 &&
                   GX_OFFSET(Grain, pos) == 0 && GX_OFFSET(Grain, phase) == 4 &&
                   GX_OFFSET(Grain, step) == 8 && GX_OFFSET(Grain, rate) == 8 &&
                   GX_OFFSET(Grain, multiplier) == 12 && GX_OFFSET(Grain, increment) == 16 &&
                   GX_OFFSET(Grain, last_phase) == 20 && GX_OFFSET(Grain, left) == 24 &&
                   GX_OFFSET(Grain, right) == 28 && GX_OFFSET(Nebel, grains) % 8 == 0 &&
                   GX_OFFSET(Nebel, window) == GX_OFFSET(Nebel, write) + 4, "PI32 mixer layout");
#undef GX_OFFSET
    // A single tick, with no stack traffic in the voice loop. r0/r1 walk
    // the packed array, r2/r3 address the window and history. r4/r5 hold
    // stereo sums. A negative integer in r6 disables power this tick.
    // On update ticks its bits represent nonnegative float power, from +0.
    register Grain *g __asm__("r0") = e->grains;
    register Grain *end __asm__("r1") = g+e->voices;
    register const float *env __asm__("r2") = e->window;
    register const int16_t *hist __asm__("r3") = e->history;
    register float left __asm__("r4"), right __asm__("r5");
    register unsigned power __asm__("r6") = 0u - (e->norm_clock & 7u);
    __asm__ volatile(
        "r4 = 0\n"
        "r5 = 0\n"
        "r7 = 0x37800000\n"
        "if (r0 >= r1) goto .Ldone\n"
        // r8/r9 = position/phase. Interpolate the window into r14.
        ".Lmix:\n"
        "r9_r8 = d[r0+0]\n"
        "r10 = r9 >> 26\n"
        "r10 <<= 2\n"
        "r10 += r2\n"
        "r13 = uextra(r9, p:10, l:16)\n"
        "r11 = [r10+0]\n"
        "r13 = utof(r13)\n"
        "r12 = [r10+4]\n"
        "r12 = r12 - r11 (f)\n"
        "r13 = r13 * r7 (f)\n"
        "r15 = uextra(r8, p:16, l:15)\n"
        "r12 = r12 * r13 (f)\n"
        "r14 = r11 + r12 (f)\n"
        "r13_r12 = d[r0+8]\n"
        "if (r13 != 0) goto .Lglide\n"
        // r15 is masked once. Mirror sample zero so index+1 is contiguous.
        // r12 holds the signed step. Advance only after extracting the fraction.
        ".Lsample:\n"
        "r11 = r15 << 1\n"
        "r10 = r8.l (u)\n"
        "r11 += r3\n"
        "r8 += r12\n"
        "r12 = h[r11+0] (s)\n"
        "r10 = utof(r10)\n"
        "r11 = h[r11+2] (s)\n"
        "r12 = itof(r12)\n"
        "r11 = itof(r11)\n"
        "r10 = r10 * r7 (f)\n"
        "r11 = r11 - r12 (f)\n"
        "r11 = r10 * r11 (f)\n"
        "ifs (r6 >= 0) {\n"
        "r15 = r14 * r14 (f)\n"
        "r6 = r6 + r15 (f)\n"
        "}\n"
        "r10 = r12 + r11 (f)\n"
        "r13_r12 = d[r0+16]\n"
        "r10 = r14 * r10 (f)\n"
        "r15_r14 = d[r0+24]\n"
        "r14 = r10 * r14 (f)\n"
        "r15 = r10 * r15 (f)\n"
        "r4 = r4 + r14 (f)\n"
        "r5 = r5 + r15 (f)\n"
        "if (r9 == r13) goto .Lretire\n"
        "r9 += r12\n"
        "d[r0++=32] = r9_r8\n"
        "if (r0 < r1) goto .Lmix\n"
        "goto .Ldone\n"
        // GLIDE and any grain which outlived a FREEZE transition.
        // Convert before advancing. window[-1] in the layout is the write head.
        ".Lglide:\n"
        "r10 = r12 * r13 (f)\n"
        "r12 = ftoi(r12) (trunc)\n"
        "[r0+8] = r10\n"
        "r10 = [r2+-4]\n"
        "r10 = r15 - r10\n"
        "r10 += 257\n"
        "r10 = uextra(r10, p:0, l:15)\n"
        "if (r10 > 513) goto .Lsample\n"
        "r10 += -257\n"
        "r10 = abs(r10)\n"
        "r10 += -1\n"
        "r11 = 0\n"
        "r10 = smax(r10, r11)\n"
        "r10 = itof(r10)\n"
        "r11 = 0x3B800000\n"
        "r10 = r10 * r11 (f)\n"
        "r14 = r14 * r10 (f)\n"
        "goto .Lsample\n"
        // Fill from the tail and mix the replacement at this same tick.
        ".Lretire:\n"
        "r1 += -32\n"
        "if (r0 == r1) goto .Ldone\n"
        "r9_r8 = d[r1+0]\n"
        "r11_r10 = d[r1+8]\n"
        "r13_r12 = d[r1+16]\n"
        "r15_r14 = d[r1+24]\n"
        "d[r0+0] = r9_r8\n"
        "d[r0+8] = r11_r10\n"
        "d[r0+16] = r13_r12\n"
        "d[r0+24] = r15_r14\n"
        "goto .Lmix\n"
        ".Ldone:\n"
        : "+r"(g), "+r"(end), "=r"(left), "=r"(right), "+r"(power)
        : "r"(env), "r"(hist)
        : "r7", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15", "memory");
    union { unsigned bits; float f; } level = {power};
    e->voices = end - e->grains;
    return (Cloud){left, right, level.f};
#else
    float left = 0.f, right = 0.f, energy = 0.f;
    Grain *end = e->grains + e->voices;
    unsigned write = e->write;
    for (Grain *g=e->grains; g<end;) {
        unsigned phase = g->phase, point = phase >> 26;
        float frac = ((phase >> 10) & 65535)*(1.f/65536.f);
        float amp = e->window[point] + frac*(e->window[point+1]-e->window[point]);
        unsigned pos = g->pos, index = (pos >> 16)&GX_MASK;
        // An in-flight grain can approach the seam after changing Freeze.
        if (g->multiplier) {
            unsigned edge = (index-write+257u)&GX_MASK;
            if (edge < 514) {
                unsigned distance = edge>=257 ? edge-257 : 257-edge;
                amp *= (distance>1 ? distance-1 : 0)*(1.f/256.f);
            }
        }
        float a = e->history[index], b = e->history[index+1];
        float sample = (a+(pos&65535)*(1.f/65536.f)*(b-a))*amp;
        left += sample*g->left;
        right += sample*g->right;
        if (!(e->norm_clock & 7u)) energy += amp*amp;
        if (phase != g->last_phase) {
            int32_t step;
            if (g->multiplier) {
                step = (int32_t)g->rate;
                g->rate *= g->multiplier;
            } else step = g->step;
            g->pos = pos + (uint32_t)step;
            g->phase = phase + g->increment;
            ++g;
        } else {
            // Fill the gap with the last voice and mix it next.
            --e->voices;
            --end;
            *g = *end;
        }
    }
    return (Cloud){left, right, energy};
#endif
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Nebel *e = state;
    int first = !e->random;
    const uint8_t *values = llfx_parameter_data(p);
    // DENSITY shares the first word with the other grain controls. A density
    // edit or a tempo change only needs to update the launch clock.
    uint32_t first_word = llfx_clock_word(e->saved,0) ^ llfx_clock_word(values,0);
    unsigned i = 4;
    while (i+4 <= sizeof e->saved && llfx_clock_word(e->saved,i)==llfx_clock_word(values,i)) i+=4;
    while (i < sizeof e->saved && e->saved[i] == values[i]) ++i;
    float sync_hz = llfx_sync_hz(p,0.f);
    if (first || first_word || i < sizeof e->saved || e->sync_hz != sync_hz) {
        if (first || (first_word & ~0xfc00u) || i < sizeof e->saved) {
            for (unsigned j=0; j<sizeof e->saved; ++j) e->saved[j] = values[j];
            controls(e,values);
        } else {
            e->saved[1] = values[1];
        }
        launch_controls(e,values,sync_hz);
    }
    if (first) {
        e->random = 0x9e3779b9;
        // Fresh and scrubbed instances start with zeroed history, resume
        // anchor and wet gain. Fade the recording before it reaches any grain.
        e->resume_left = GX_RESUME;
        // controls() armed the gain ramp. Leave a muted dry path at zero:
        // a preset recall can reuse a scrubbed slot just like a bypass toggle.
        if (e->dry_target) e->dry = 1.f;
        e->countdown = 1.f;
        e->norm = 1.41421356f;
        e->feedback = e->feedback_target;
    }
    freeze_control(e,p,first);
    for (unsigned k=0; k<frames; k+=2, pcm+=4) {
        float x = convert(e->dec,llfx_mono(pcm)*(1.f/256.f));
        (void)convert(e->dec,llfx_mono(pcm+2)*(1.f/256.f));
        if (!e->frozen) {
            float s = clamp(x + e->fb_last,-32768.f,32767.f);
            // Start at zero or join the frozen history at its last sample.
            // Slew the write itself so grains and recirculation see the splice.
            if (e->resume_left) {
                float mix = (GX_RESUME-e->resume_left)*(1.f/GX_RESUME);
                s = e->resume_from + mix*(s-e->resume_from);
                --e->resume_left;
            }
            e->history[e->write] = (int16_t)s;
            if (!e->write) e->history[GX_HISTORY] = (int16_t)s;
            e->write = (e->write+1)&GX_MASK;
        } else {
            e->scan_offset -= e->scan;
            if (e->scan_offset >= GX_HISTORY) e->scan_offset -= GX_HISTORY;
            if (e->scan_offset < 0.f) e->scan_offset += GX_HISTORY;
        }
        e->motion = wrap1(e->motion+e->motion_rate);
        e->countdown += e->launch_step;
        if (e->countdown >= 1.f) {
            e->countdown -= 1.f + (random01(e)-.5f)*e->jitter;
            spawn(e);
        }
        // Refresh one point per tick after a Shape edit (2.71 ms per sweep).
        // Continued edits keep the cursor moving. The first sweep completes
        // before a new instance can read its first captured sample.
        if (e->window_pending) {
            unsigned point = e->window_cursor;
            e->window[point] = window(point*(1.f/64.f),e->shape);
            e->window_cursor = point == 64 ? 0 : point+1;
            --e->window_pending;
        }
        Cloud mix = render_cloud(e);
        float left = mix.left, right = mix.right, energy = mix.energy;
        // Equal-power pans distribute the envelope energy across two channels.
        // A unity floor preserves individual grain fades and bounds makeup.
        if (!(e->norm_clock++ & 7u)) {
            float target = energy>1.f ? 1.41421356f*inv_root(energy) : 1.41421356f;
            e->norm += .0625f*(target-e->norm);
        }
        left *= e->norm;
        right *= e->norm;
        float mono = .5f*(left+right);
        // 66 Hz DC/low-frequency rejection in the loop. The color of the
        // saturated return is recorded, then read by later grains.
        e->fb_dc += .01713f*(mono-e->fb_dc);
        e->feedback += .005f*(e->feedback_target-e->feedback);
        e->fb_last = saturate_return((mono-e->fb_dc)*(e->feedback*(8.f/9.f)));
        float sum[2] = {left,right};
        if (e->gain_ramp && !--e->gain_ramp) {
            e->dry = e->dry_target;
            e->wet = e->wet_target;
        } else if (e->gain_ramp) {
            e->dry += (e->dry_target-e->dry)*.02f;
            e->wet += (e->wet_target-e->wet)*.02f;
        }
        for (unsigned ch=0; ch<2; ++ch) {
            e->lp[ch] += e->lowpass*(sum[ch]-e->lp[ch]);
            e->hp[ch] += e->highpass*(e->lp[ch]-e->hp[ch]);
            float cloud = e->lp[ch]-e->hp[ch];
            float a = convert(e->up[ch],cloud*512.f);
            float b = convert(e->up[ch],0.f);
            pcm[ch] = pcm24(pcm[ch]*e->dry+a*e->wet);
            pcm[2+ch] = pcm24(pcm[2+ch]*e->dry+b*e->wet);
        }
    }
}
