// SPDX-License-Identifier: GPL-3.0-only
// Host WAV and timing checks. A separate native fixture exercises all eight
// voices together without adding an artificial pattern to the library build.
#ifdef __PI32V2__
#define llfx_process micro_process
#endif
#include "../modules/pedal-effects/fluerescent-micro.c"

#ifdef __PI32V2__
#undef llfx_process
#ifndef MICRO_STRESS_VOICES
#define MICRO_STRESS_VOICES 255u
#endif

typedef struct {
    Micro module;
    unsigned countdown;
} Stress;

void llfx_process(void *state, const uint8_t *p, int32_t *audio, unsigned frames)
{
    Stress *s = state;
    if (s->countdown < frames) {
        const MicroTables *tables = micro_tables();
        transport_control(&s->module, p, level_gain(p[LEVEL]));
        sound_controls(tables, &s->module, p);
        // Hit closed before open to measure all eight voices through the tail.
        for (unsigned i = 0; i < VOICES; ++i)
            if (MICRO_STRESS_VOICES & (1u << i)) trigger(tables, &s->module, i, 3);
        s->countdown += 12000;
    }
    s->countdown -= frames;
    micro_process(&s->module, p, audio, frames);
}

#elif defined(TEST_LIVE_FOOT)
int fluerescent_running(const void *state)
{
    return ((const Micro *)state)->running;
}

#else
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void defaults(uint8_t p[LLFX_RECALL_PORT_BYTES])
{
    memset(p, 0, LLFX_RECALL_PORT_BYTES);
    p[PATTERN] = 1;
    p[LEVEL] = 100;
    p[BD_PITCH] = p[SD_PITCH] = 12;
    p[BD_DECAY] = p[SD_DECAY] = 100;
    p[LLFX_BPM] = 120;
}

static void dry_and_controls(void)
{
    Micro s = {0};
    uint8_t p[LLFX_RECALL_PORT_BYTES];
    int32_t dry[] = {12345, -54321, -3544321, 2376};
    int32_t audio[4];
    defaults(p);
    p[START_STOP] = p[BUTTON] = 1;
    memcpy(audio, dry, sizeof audio);
    llfx_process(&s, p, audio, 2);
    assert(!s.running && !memcmp(audio, dry, sizeof audio)); // saved START at initial load
    p[START_STOP] = 0;
    llfx_process(&s, p, audio, 2);
    assert(!s.running);
    p[START_STOP] = 1;
    llfx_process(&s, p, audio, 2);
    assert(s.running && s.transport.step == 1 && s.voice[KICK].age == 1);
    p[START_STOP] = 0;
    llfx_process(&s, p, audio, 2);
    assert(s.running && s.voice[KICK].age == 2);  // release
    p[START_STOP] = 1;
    llfx_process(&s, p, audio, 2);
    assert(!s.running && s.voice[KICK].age == 3);
    p[START_STOP] = 0;
    ++p[LLFX_FOOT_PRESSES];
    llfx_process(&s, p, audio, 2);
    assert(s.running && s.voice[KICK].age == 1);
    ++p[LLFX_FOOT_PRESSES];
    llfx_process(&s, p, audio, 2);
    assert(!s.running && s.voice[KICK].age == 2);

    for (unsigned i = 0; i < 30000; ++i) {
        memcpy(audio, dry, sizeof audio);
        llfx_process(&s, p, audio, 2);
        assert(audio[0] - dry[0] == audio[1] - dry[1]);
        assert(audio[2] - dry[2] == audio[3] - dry[3]);
    }
    assert(!s.active && !memcmp(audio, dry, sizeof audio));
}

static void momentary_controls(void)
{
    Micro s = {0};
    uint8_t p[LLFX_RECALL_PORT_BYTES];
    defaults(p);
    p[BUTTON] = 1;
    p[LLFX_FOOT_PRESSES] = 255;
    p[START_STOP] = p[NEXT_BEAT] = 1;
    transport_control(&s, p, 0);
    assert(!s.running && s.transport.selected == 0);
    p[START_STOP] = p[NEXT_BEAT] = 0;
    transport_control(&s, p, 0);
    p[PREV_BEAT] = 1;
    for (unsigned i = 0; i < 32; ++i) transport_control(&s, p, 0);
    assert(!s.running && s.transport.selected == 29);
    p[PREV_BEAT] = 0;
    ++p[LLFX_FOOT_PRESSES];
    transport_control(&s, p, 0);
    assert(s.running && s.transport.active == 29);
    p[NEXT_BEAT] = 1;
    for (unsigned i = 0; i < 32; ++i) transport_control(&s, p, 0);
    assert(s.running && s.transport.selected == 0 && s.transport.active == 29);
    p[NEXT_BEAT] = 0;
    transport_control(&s, p, 0);
    p[NEXT_BEAT] = 1;
    transport_control(&s, p, 0);
    assert(s.transport.selected == 1 && s.transport.active == 29);
    p[NEXT_BEAT] = 0;
    p[PATTERN] = 7;
    transport_control(&s, p, 0);
    assert(s.transport.selected == 6);
    p[PREV_BEAT] = p[NEXT_BEAT] = 1;
    transport_control(&s, p, 0);
    assert(s.transport.selected == 6);
    ++p[LLFX_HOLD_CANCEL];
    ++p[LLFX_FOOT_PRESSES];
    transport_control(&s, p, 0);
    assert(s.running);
    p[START_STOP] = 1;
    ++p[LLFX_FOOT_PRESSES];
    transport_control(&s, p, 0);
    assert(!s.running);
    p[START_STOP] = 0;
    transport_control(&s, p, 0);
    assert(!s.running);
}

static void timing(void)
{
    const MicroTables *tables = micro_tables();
    enum { BPM = 137, BARS = 10000 };
    for (unsigned index = 0; index < COUNT(tables->factory_patterns); ++index) {
        const Meter *m = &tables->factory_patterns[index].meter;
        Micro s = {.transport = {.active = index, .selected = index, .swing = 100}};
        unsigned ticks = m->grid == THIRTY_SECOND ? STEP_PHASE / 2 : STEP_PHASE;
        unsigned bar_ticks = m->steps_per_bar * ticks;
        assert(bar_ticks == m->numerator * 16u * STEP_PHASE / m->denominator);
        unsigned grouped = 0;
        for (unsigned i = 0; i < COUNT(m->groups); ++i) {
            assert(step_phase(m, grouped, 100) == grouped * ticks);
            grouped += m->groups[i];
        }
        assert(grouped == m->steps_per_bar && grouped <= MAX_STEPS);
        for (unsigned k = 1; k <= grouped; ++k)
            assert(step_phase(m, k, 100) > step_phase(m, k - 1, 100));
        uint64_t frames = 0;
        for (unsigned bar = 0; bar <= BARS; ++bar) {
            unsigned steps = bar == BARS ? 1 : m->steps_per_bar;
            for (unsigned i = 0; i < steps; ++i) {
                unsigned n = (s.transport.next - s.transport.phase + 2 * BPM - 1) / (2 * BPM);
                frames += n;
                s.transport.phase += n * (2 * BPM);
                schedule(tables, &s);
                if (i == 0) {
                    uint64_t exact = ((uint64_t)bar * bar_ticks + 2 * BPM - 1) / (2 * BPM);
                    assert(frames == exact);
                }
            }
        }
        unsigned previous = s.transport.active;
        s.transport.selected = (index + 1) % COUNT(tables->factory_patterns);
        for (unsigned i = 1; i < m->steps_per_bar; ++i) {
            s.transport.phase = s.transport.next;
            schedule(tables, &s);
            assert(s.transport.active == previous);
        }
        s.transport.phase = s.transport.next;
        schedule(tables, &s);
        assert(s.transport.active == s.transport.selected && !s.transport.bar && s.transport.step == 1);
    }
}

static void autostart(void)
{
    for (unsigned block = 8; block <= 16; block *= 2) {
        Micro s = {0};
        uint8_t p[LLFX_RECALL_PORT_BYTES];
        int32_t first[32] = {0}, out[32] = {0};
        defaults(p);
        p[AUTOSTART] = p[START_STOP] = 1;
        p[PATTERN] = 20;
        p[LLFX_BPM] = 137;
        llfx_process(&s, p, first, block);
        assert(s.running && s.transport.active == 19 && s.transport.phase == block * 137);
        assert(s.transport.step == 1 && !s.transport.bar && s.voice[KICK].age == block/2);
        // Technical discontinuity, scene/contact cancel, tempo and parameter edits.
        p[AUTOSTART] = p[START_STOP] = 0;
        p[LLFX_RESET] = 1;
        ++p[LLFX_HOLD_CANCEL];
        p[LLFX_BPM] = 174;
        llfx_process(&s, p, out, block);
        assert(s.running && s.transport.phase == block * (137 + 174));
        p[LLFX_RESET] = 0;
        p[LLFX_HOLD_CANCEL] = 0;
        llfx_process(&s, p, out, block);
        p[AUTOSTART] = p[NEXT_BEAT] = 1;
        llfx_process(&s, p, out, block);
        assert(s.transport.selected == 20 && s.transport.active == 19);
        p[LLFX_BPM] = 137;
        // A reused instance must start exactly like a cold one, even with
        // a pending selection, a held button and unchanged PATTERN.
        for (int repeat = 0; repeat < 2; ++repeat) {
            memcpy(p + LLFX_RECALL_VALUES, p, 16);
            ++p[LLFX_RECALL_SEQ];
            memset(out, 0, sizeof out);
            llfx_process(&s, p, out, block);
            assert(s.running && !s.transport.bar && s.transport.selected == 19);
            assert(s.transport.phase == block * 137 && !memcmp(out, first, sizeof out));
        }
        p[START_STOP] = 1;
        llfx_process(&s, p, out, block);
        assert(!s.running);
        // Scrub while PRESS is still held. No false START or NEXT edge.
        memset((uint8_t *)&s + 16, 0, sizeof s - 16);
        llfx_process(&s, p, out, block);
        assert(!s.running && s.transport.selected == 19);
        p[START_STOP] = p[NEXT_BEAT] = 0;
        for (unsigned i = 0; i < 32; ++i) {
            p[AUTOSTART] = i & 1;
            llfx_process(&s, p, out, block);
            assert(!s.running);
        }
        // Bypass: the host publishes saved values while callbacks are suspended.
        for (unsigned enabled = 0; enabled <= 1; ++enabled) {
            memset((uint8_t *)&s + 16, 0, sizeof s - 16);
            p[AUTOSTART] = enabled;
            p[PATTERN] = 17;
            memcpy(p + LLFX_RECALL_VALUES, p, 16);
            ++p[LLFX_RECALL_SEQ];
            p[AUTOSTART] = !enabled;
            p[PATTERN] = 4;
            llfx_process(&s, p, out, block);
            assert(s.running == enabled);
            if (enabled) assert(s.transport.active == 16 && s.transport.phase == block * 137);
        }
    }
}

static void library(void)
{
    const MicroTables *tables = micro_tables();
    uint8_t p[LLFX_RECALL_PORT_BYTES];
    defaults(p);
    Micro m = {0};
    transport_control(&m, p, 0);
    for (unsigned reverse = 0; reverse < 2; ++reverse) {
        for (unsigned i = 1; i <= PATTERNS; ++i) {
            unsigned key = reverse ? PREV_BEAT : NEXT_BEAT;
            p[key] = 1;
            transport_control(&m, p, 0);
            assert(m.transport.selected == (reverse ? PATTERNS-i : i%PATTERNS));
            p[key] = 0;
            transport_control(&m, p, 0);
        }
    }
    unsigned offset = 0;
    for (unsigned n = 0; n < PATTERNS; ++n) {
        const FactoryPattern *f = &tables->factory_patterns[n];
        assert(f->offset == offset);
        offset += f->meter.steps_per_bar * f->meter.bars;
        assert(offset <= COUNT(tables->factory_hits));
        defaults(p);
        p[PATTERN] = n+1;
        p[AUTOSTART] = 1;
        p[LLFX_BPM] = 250;
        p[BD_DECAY] = p[SD_DECAY] = 200;
        Micro a = {0}, b = {0};
        unsigned peak = 0;
        unsigned bar_frames = f->meter.numerator * 4u * 11520u / f->meter.denominator;
        for (unsigned i = 0; i < 2u * bar_frames * f->meter.bars; i += 16) {
            int32_t x[32] = {0}, y[32] = {0};
            llfx_process(&a, p, x, 16);
            llfx_process(&b, p, y, 8);
            llfx_process(&b, p, y+16, 8);
            assert(!memcmp(x, y, sizeof x));
            for (unsigned k = 0; k < COUNT(x); ++k) {
                unsigned v = abs(x[k]);
                if (v > peak) peak = v;
            }
        }
        assert(peak > 0 && peak < LLFX_FS);
    }
    assert(offset == COUNT(tables->factory_hits));
    // Zero-based sixteenth positions in the two-bar score.
    const FactoryPattern *e = &tables->factory_patterns[19];
    assert(e->meter.bars == 2 && e->meter.steps_per_bar == 16);
    for (unsigned i = 0; i < 32; ++i) {
        unsigned kick = i == 0 || i == 6 || i == 16 || i == 22 || i == 26 || i == 29;
        unsigned snare = i % 8 == 4;
        unsigned hat = i != 1 && i != 13 && i != 17;
        assert(tables->factory_hits[e->offset+i] == (kick*3 | snare*12 | (hat<<10)));
    }
}

static void bleep(void)
{
    const MicroTables *tables = micro_tables();
    const Meter *m = &tables->factory_patterns[BLEEP].meter;
    assert(m->bars == 4 && m->steps_per_bar == 32);
    Micro s = {.transport = {.active = BLEEP, .selected = BLEEP}};
    unsigned kicks = 0, hats = 0, snares = 0;
    for (unsigned i = 0; i < 128; ++i) {
        assert(s.transport.next == s.transport.step * (STEP_PHASE / 2));
        s.transport.phase = s.transport.next;
        s.active = 0;
        schedule(tables, &s);
        // From the supplied MIDI. The close doubles repeat every six
        // thirty-seconds and run across the bar lines.
        assert(s.transport.bar == i / 32);
        assert(!!(s.active & (1u << KICK)) == (!(i & 1) || i % 6 == 1));
        assert(!!(s.active & (1u << OPEN_HAT)) == (i % 4 == 0));
        assert(!!(s.active & (1u << SNARE)) == (i % 32 == 16));
        if (s.active & (1u << KICK)) {
            unsigned v = (i & 1) ? 70 : i % 8 == 4 ? 63 : 76;
            assert(s.voice[KICK].velocity == (v + (i >= 64 ? 9 : 0)) * (1.f / 85));
            ++kicks;
        }
        if (s.active & (1u << SNARE)) {
            assert(s.voice[SNARE].velocity == (i >= 64 ? 99 : 85) * (1.f / 99));
            ++snares;
        }
        if (s.active & (1u << OPEN_HAT)) {
            assert(s.voice[OPEN_HAT].velocity == (i % 8 ? 49.f / 102 : 1.f));
            ++hats;
        }
    }
    assert(kicks == 86 && hats == 32 && snares == 4);
    s.transport.phase = s.transport.next;
    schedule(tables, &s);
    assert(!s.transport.bar && s.transport.step == 1);
}

static void kick_and_level(void)
{
    const MicroTables *tables = micro_tables();
    assert(level_gain(0) == 0.f && level_gain(50) == LLFX_FS * .008f * 75);
    assert(level_gain(100) == 2 * level_gain(50));
    for (unsigned i = 0; i < 25; ++i) {
        float pitch = tables->semitone_ratio[i];
        Micro s = {.kick_pitch = pitch, .kick_speed = 1.f};
        trigger(tables, &s, KICK, 3);
        float energy = 0.f, previous = 0.f;
        unsigned crossings = 0;
        for (unsigned j = 0; j < 104; ++j) {
            float x = clave(tables, pitch, j);
            float y = mix_voice(tables, &s, KICK);
            // During the initial LOW ramp its phase is zero, so the
            // difference directly measures the pitched strike in the mix.
            if (j < 48) {
                float error = 2 * y - tables->kick_start * (j / 48.f) - x;
                assert(error > -.00001f && error < .00001f);
            }
            if (previous < 0.f && x >= 0.f) ++crossings;
            energy += x * x;
            previous = x;
        }
        assert(energy > .25f && energy < .45f && clave(tables, pitch, 104) == 0.f);
        assert(crossings >= 9.f * pitch - 1.f && crossings <= 9.f * pitch + 1.f);
    }
}

static void choke_and_retrigger(void)
{
    const MicroTables *tables = micro_tables();
    Micro s = {.rng = 0x7d34a9u};
    s.kick_speed = s.snare_speed = .5f;
    s.kick_pitch = 1.f;
    s.snare_pitch = 12;
    for (unsigned voice = KICK; voice <= SNARE; ++voice) {
        for (unsigned i = 0; i < 64; ++i) {
            float before = s.voice[voice].last;
            trigger(tables, &s, voice, 2 + i%2);
            assert(s.voice[voice].carry == before);
            assert(!s.voice[voice].age);
            // 250 BPM, thirty-seconds, 200% decay. The prior tail is still live.
            for (unsigned j = 0; j < 720; ++j) mix_voice(tables, &s, voice);
            assert(s.active & (1u << voice));
        }
        s.active = 0;
    }
    trigger(tables, &s, OPEN_HAT, 3);
    for (unsigned i = 0; i < 1000; ++i) drum_sample(tables, &s);
    float previous = s.voice[OPEN_HAT].last;
    trigger(tables, &s, OPEN_HAT, 2);
    assert(drum_sample(tables, &s) == previous);
    trigger(tables, &s, CLOSED_HAT, 3);
    assert(s.active & (1u << OPEN_HAT));
    for (unsigned i = 0; i < 98; ++i) drum_sample(tables, &s);
    assert(!(s.active & (1u << OPEN_HAT)));
    assert(s.active & (1u << CLOSED_HAT));
}

static void put_int(FILE *f, unsigned x, unsigned bytes)
{
    for (unsigned i = 0; i < bytes; ++i) fputc((x >> (i * 8)) & 255, f);
}

static FILE *wave(const char *path, unsigned frames)
{
    FILE *f = fopen(path, "wb");
    assert(f);
    fwrite("RIFF", 1, 4, f);
    put_int(f, 36 + frames * 2, 4);
    fwrite("WAVEfmt ", 1, 8, f);
    put_int(f, 16, 4);
    put_int(f, 1, 2);
    put_int(f, 1, 2);
    put_int(f, LLFX_SAMPLE_RATE, 4);
    put_int(f, LLFX_SAMPLE_RATE * 2, 4);
    put_int(f, 2, 2);
    put_int(f, 16, 2);
    fwrite("data", 1, 4, f);
    put_int(f, frames * 2, 4);
    return f;
}

static void render(FILE *f, Micro *s, uint8_t *p, unsigned duration)
{
    for (unsigned i = 0; i < duration; i += 8) {
        int32_t stereo[16] = {0};
        unsigned block = duration - i < 8 ? duration - i : 8;
        llfx_process(s, p, stereo, block);
        for (unsigned j = 0; j < block; ++j) {
            assert(stereo[2*j] == stereo[2*j + 1]);
            assert(abs(stereo[2*j]) < LLFX_FS);
            put_int(f, (unsigned)(stereo[2*j] / 256), 2);
        }
    }
}

static void hit(FILE *f, uint8_t *p, unsigned voice, unsigned velocity, unsigned frames)
{
    const MicroTables *tables = micro_tables();
    Micro s = {.initialized = 1, .rng = 0xa5295ba7u, .gain = level_gain(p[LEVEL])};
    sound_controls(tables, &s, p);
    trigger(tables, &s, voice, velocity);
    render(f, &s, p, frames);
}

static void demos(char **paths)
{
    enum { HIT = LLFX_SAMPLE_RATE * 3 / 5 };
    uint8_t p[LLFX_RECALL_PORT_BYTES];
    defaults(p);
    FILE *f = wave(paths[0], (VOICES + 3) * HIT * 2);
    for (unsigned i = 0; i < VOICES; ++i) {
        unsigned frames = i == CRASH ? HIT * 4 : HIT;
        hit(f, p, i, 2, frames);
        hit(f, p, i, 3, frames);
    }
    fclose(f);

    const unsigned pitch[] = {0, 12, 24, 12, 12};
    const unsigned decay[] = {100, 100, 100, 25, 200};
    f = wave(paths[1], 2 * COUNT(pitch) * HIT);
    for (unsigned voice = KICK; voice <= SNARE; ++voice) {
        for (unsigned j = 0; j < COUNT(pitch); ++j) {
            p[voice == KICK ? BD_PITCH : SD_PITCH] = pitch[j];
            p[voice == KICK ? BD_DECAY : SD_DECAY] = decay[j];
            hit(f, p, voice, 3, HIT);
        }
    }
    fclose(f);

    const unsigned examples[] = {1, 12, 27, 29, 30};
    const MicroTables *tables = micro_tables();
    unsigned lengths[COUNT(examples)], total = 0;
    for (unsigned i = 0; i < COUNT(examples); ++i) {
        const Meter *m = &tables->factory_patterns[examples[i] - 1].meter;
        lengths[i] = m->steps_per_bar * 2 * LLFX_SAMPLE_RATE / 8;
        total += lengths[i] + HIT;
    }
    f = wave(paths[2], total);
    for (unsigned i = 0; i < COUNT(examples); ++i) {
        Micro s = {0};
        defaults(p);
        p[PATTERN] = examples[i];
        int32_t audio[2] = {0};
        llfx_process(&s, p, audio, 1);
        p[START_STOP] = 1;
        render(f, &s, p, 8);
        p[START_STOP] = 0;
        render(f, &s, p, lengths[i] - 9);
        p[START_STOP] = 1;
        render(f, &s, p, HIT + 1);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    assert(argc == 1 || argc == 4);
    dry_and_controls();
    momentary_controls();
    timing();
    autostart();
    library();
    bleep();
    kick_and_level();
    choke_and_retrigger();
    if (argc == 4) demos(argv + 1);
    printf("FLUERESCENT MICRO host checks passed, state %zu bytes\n", sizeof(Micro));
}
#endif
