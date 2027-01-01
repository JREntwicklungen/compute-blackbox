// SPDX-License-Identifier: GPL-3.0-only
// Functional model, not an IRQ timing test. EP4 always moves one packet per
// SOF, even if the CPU0 FIR can only run once a coarse ALNK half completes.
#include "../firmware/usb/asrc.h"
#include <assert.h>
#include <stdio.h>

enum { SECONDS = 10, PHASES = 12 };
static const uint32_t guitar = 0xf4000c00u, host = 0x2100f100u;

typedef struct {
    unsigned max_input, max_ready, min_ready;
    unsigned silent, under, over;
} Stats;

static void observe(Stats *m, const UsbStream *s)
{
    unsigned input = s->write - s->read, ready = s->produced - s->consumed;
    assert(input <= USB_RING && ready <= USB_READY_FRAMES);
    if (input > m->max_input) m->max_input = input;
    if (ready > m->max_ready) m->max_ready = ready;
    if (s->playing && ready < m->min_ready) m->min_ready = ready;
}

static void check_pcm(Stats *m, const uint32_t *pcm, unsigned n,
                      uint32_t expected, int playing, unsigned sof)
{
    if (!playing && sof > 25) m->silent += n;
    // The DC gain of every FIR phase is unity. Use different signed stereo
    // constants in each direction so swapped channels and missing data fail.
    for (unsigned i = 0; i < n; ++i) assert(pcm[i] == (playing ? expected : 0));
}

static void service(UsbStream *s, UsbAsrcBlock *b, float ratio, unsigned q)
{
    int worker = q <= 32;
    if (s->recover) usb_stream_set(s, s->rate, 1);
    if (worker && b->count) {
        usb_filter_block(b);
        usb_publish_block(s, b);
    }
    // CPU1 publishes one poll later. A synchronous CPU0 pass must supply
    // all samples consumed between opportunities, including multiple SOFs.
    for (unsigned i = 0; i < q; i += 48) {
        usb_prepare(s, b, ratio, worker, q);
        if (!b->count || worker) break;
        usb_publish_block(s, b);
    }
}

static int trial(unsigned rate, unsigned q, int ppm, unsigned phase, Stats *m)
{
    UsbAudio a = {0};
    UsbStream *c = &a.capture, *p = &a.playback;
    UsbAsrcBlock capture = {0}, playback = {0};
    uint32_t from_host[USB_MAX_FRAMES], from_adc[16], out[USB_MAX_FRAMES];
    for (unsigned i = 0; i < USB_MAX_FRAMES; ++i) from_host[i] = host;
    for (unsigned i = 0; i < 16; ++i) from_adc[i] = guitar;
    usb_stream_set(c, rate, 1);
    usb_stream_set(p, rate, 1);
    a.clock.core_hz = 48000.f;

    unsigned sof = 0, events = 0, sampled = 0;
    unsigned period = q <= 32 ? 24 : q;
    for (unsigned t = period; t <= SECONDS * 48000; t += period) {
        unsigned due = (uint64_t)(t + phase) * 1000000 / (48 * (1000000 + ppm));
        while (sof < due) {
            unsigned n = rate / 1000 + (rate == 44100 && sof % 10 == 9);
            ++sof;
            usb_push(p, from_host, n);
            unsigned sent = usb_capture_packet(&a, out);
            assert(sent == n);
            check_pcm(&m[0], out, n, guitar, c->playing, sof);
        }
        while (events + q <= t) {
            unsigned slice = q < 16 ? q : 16;
            for (unsigned i = 0; i < q; i += slice) {
                usb_push(c, from_adc, slice);
                int active = usb_take_ready(p, out, slice);
                check_pcm(&m[1], out, slice, host, active, sof);
            }
            events += q;
        }
        observe(&m[0], c);
        observe(&m[1], p);
        if (t - sampled >= 480) {
            usb_clock_sample(&a.clock, sof & 2047, events);
            sampled = t;
        }
        service(c, &capture, a.clock.core_hz / rate, q);
        service(p, &playback, rate / a.clock.core_hz, q);
        observe(&m[0], c);
        observe(&m[1], p);
    }
    assert(a.clock.observations && !a.clock.rejected && sof > 4096);
    m[0].under += c->underruns;
    m[0].over += c->overruns;
    m[1].under += p->underruns;
    m[1].over += p->overruns;
    return c->underruns || c->overruns || p->underruns || p->overruns;
}

int main(void)
{
    unsigned failures = 0;
    for (unsigned q = 8; q <= 128; q *= 2) {
        Stats m[2] = {{.min_ready = USB_READY_FRAMES}, {.min_ready = USB_READY_FRAMES}};
        for (unsigned rate = 44100; rate <= 48000; rate += 3900)
            for (int ppm = -1700; ppm <= 1700; ppm += 3400) {
                unsigned bad = 0;
                for (unsigned i = 0; i < PHASES; ++i)
                    bad += trial(rate, q, ppm, i * 48 / PHASES, m);
                if (bad) fprintf(stderr, "DMA%u %u Hz %+d ppm: XRUN in %u/%d phases\n",
                                 q, rate, ppm, bad, PHASES);
                failures += bad;
            }
        for (unsigned i = 0; i < 2; ++i) {
            printf("DMA%u %s: input peak %u, ready %u..%u, under %u, over %u, silent frames %u\n",
                   q, i ? "OUT" : "IN", m[i].max_input, m[i].min_ready, m[i].max_ready,
                   m[i].under, m[i].over, m[i].silent);
            failures += !!m[i].silent;
        }
    }
    return failures != 0;
}
