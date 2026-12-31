# SPDX-License-Identifier: GPL-3.0-only
"""Compare v18 and v19 PI32 entries. Counts are instructions, never hardware time."""
import argparse
import binascii
import csv
import ctypes as ct
import hashlib
import math
from pathlib import Path
import random
import statistics
import struct
import sys
import tempfile
import wave

from nebelmaschine import Params, knobs, package
from pi32_model import translate


CLONE_AT = 28800  # 600 ms, one active grain reading recorded audio


def dense_example():
    # The descriptor retains DIVISION 4 independently of the SYNC enable.
    p = knobs(SYNC=4, DENSITY=46, FEEDBACK=55, **{"GRAIN SIZE": 758, "SIZE VAR": 30})
    p[24:32] = bytes(8)
    return p


class Entry:
    def __init__(self, path, work, version):
        b = path.read_bytes()
        assert int.from_bytes(b[-4:], "little") == binascii.crc32(b[:-4])
        assert struct.unpack_from("<II", b, 12) == (0x4e45424c, version)
        size, code, entry = struct.unpack_from("<3H", b, 26)
        size |= int.from_bytes(b[38:40], "little") << 16
        offset = (68 + 24*b[32] + int.from_bytes(b[64:68], "little") + 15) & ~15
        self.metadata = b[:8] + b[20:26] + b[32:38] + b[40:offset]
        assert size == {18: 67596, 19: 67584}[version]
        self.State = ct.c_ubyte * size
        work.mkdir()
        model = translate(b[offset:offset+code], entry, work, size, ct.sizeof(Params), 128,
                          count_instructions=True)
        self.process = model.process
        self.counter = ct.c_uint.in_dll(model, "instruction_count")
        # Private, transient layouts of the two measured images. Only the
        # isolated cost / retirement probes below manipulate the voice array.
        self.grains, self.count, self.phase = (0, 1540, 12) if version == 18 else (488, 340, 4)
        self.reset()

    def reset(self):
        self.state = self.State()
        self.voices = ct.c_uint.from_buffer(self.state, self.count)

    def call(self, p, samples, frames):
        self.counter.value = 0
        self.process(self.state, p, samples, frames)
        return self.counter.value

    def clone_voice(self, n, retire_tick):
        assert self.voices.value == 1
        g = bytearray(self.state[self.grains:self.grains+32])
        if retire_tick is not None:
            increment, last = struct.unpack_from("<II", g, 16)
            struct.pack_into("<I", g, self.phase, last - retire_tick * increment)
        self.state[self.grains:self.grains+32*n] = g*n
        self.voices.value = n


def stimuli():
    # 4 seconds at 48 kHz. Leave the onset silent, then exercise the ring
    # across wraps with a stereo impulse, sine, independent noise and drums.
    rng = random.Random(19046)
    samples = [0] * 24000
    samples[960:962] = [4500000, -1000000]
    for i in range(12000):
        samples.extend([int(1500000*math.sin(math.tau*440*i/48000))]*2)
    samples.extend(rng.randrange(-4000000, 4000000) for _ in range(96000))
    with wave.open("web/audio/fluerescent-micro/kit.wav", "rb") as wav:
        assert wav.getparams()[:3] == (1, 2, 48000)
        for (x,) in struct.iter_unpack("<h", wav.readframes(120000)):
            samples.extend([x*128]*2)
    assert len(samples) == 2*192000
    return (ct.c_int32 * len(samples))(*samples)


def stats(a):
    return round(statistics.mean(a), 2), sorted(a)[math.ceil(.99*len(a))-1], max(a)


def report(writer, case, block, phase, rows):
    old, new, voices = zip(*rows)
    a, b = stats(old), stats(new)
    writer.writerow([case, block, phase, len(old), round(statistics.mean(voices), 3),
                     max(voices), *a, *b, round(100*(1-b[0]/a[0]), 2)])


def compare(pair, signal, writer, case, block, events, frames, isolate=None):
    old, new = pair
    for target in pair:
        target.reset()
    buf = ct.c_int32 * (block*2)
    results = []
    for frame in range(0, frames, block):
        if frame in events:
            p = events[frame]
        if isolate is not None and frame == CLONE_AT:
            for target in pair:
                target.clone_voice(*isolate)
        a = buf.from_buffer_copy(signal, frame*8)
        b = buf.from_buffer_copy(a)
        before = old.call(p, a, block)
        after = new.call(p, b, block)
        if bytes(a) != bytes(b):
            i = next(i for i, x in enumerate(a) if x != b[i])
            raise AssertionError((case, block, frame+i//2, i%2, a[i], b[i]))
        assert old.voices.value == new.voices.value <= 48, (case, frame, old.voices.value, new.voices.value)
        results.append((before, after, old.voices.value))
    if isolate is not None:
        assert new.voices.value == (0 if isolate[1] is not None else isolate[0])
        report(writer, case, block, "forced", results[CLONE_AT//block:])
    else:
        report(writer, case, block, "first", results[:1])
        fill = 96000//block
        if case == "dense":
            fill = next(i+1 for i, row in enumerate(results) if row[2] >= 46)
            print(f"{block} frames, >=46 voices by frame {fill*block}", file=sys.stderr)
        report(writer, case, block, "fill", results[1:fill])
        report(writer, case, block, "live" if len(events) > 1 else "steady", results[96000//block:])
        if len(events) > 1:
            report(writer, case, block, "edits", [results[i//block] for i in events if i])


def exercise(args, pair, writer):
    signal = stimuli()
    preset = dense_example()
    assert pair[0].metadata == pair[1].metadata
    writer.writerow("case frames phase calls voices max_voices old_mean old_p99 old_max "
                    "new_mean new_p99 new_max saved_pct".split())
    for block in (8, 16):
        p = knobs(SYNC=1, bpm=60, DRY=0, WET=57, SPRAY=0, POSITION=20,
                  **{"GRAIN SIZE": 1000, "SIZE VAR": 0, "MOTION DEP": 0})
        p[61] |= 128
        for n in (0, 1, 48):
            compare(pair, signal, writer, f"fixed-{n}", block, {0: p}, CLONE_AT+2048, (n, None))
        for tick in (0, block//2-1):
            compare(pair, signal, writer, f"retire-tick-{tick}", block, {0: p},
                    CLONE_AT+block, (48, tick))
        # Stress the old voices with an edit, crossing into the guarded path
        # on the very block that retires them all on its final wet tick.
        change = knobs(DENSITY=48, FEEDBACK=100, FREEZE=1, GLIDE=24, SHAPE=100)
        compare(pair, signal, writer, "retire-freeze", block, {0: p, CLONE_AT: change},
                CLONE_AT+block, (48, block//2-1))
    for block in (8, 16, 32, 64, 128):
        dense = {"GRAIN SIZE": 1000, "SIZE VAR": 100, "DENSITY": 48, "FEEDBACK": 100}
        # Retain old grains across edits, including both recorder transitions.
        edits = {0: preset, 96000: knobs(**dense, GLIDE=24, SPREAD=70, SCALE=3, REVERSE=90),
                 102400: knobs(**dense, FREEZE=1, SCAN=30, SHAPE=100),
                 115200: knobs(**dense, REVERSE=100, SHAPE=0),
                 121600: knobs(DENSITY=1, GLIDE=0, FEEDBACK=100),
                 128000: knobs(**dense, SYNC=12, bpm=73),
                 134400: knobs(**dense, SYNC=12, bpm=240, HOLD=1, **{"FOOT MODE": 1}),
                 140800: knobs(**dense, HOLD=1, **{"FOOT MODE": 1}),
                 153600: knobs(**dense, HOLD=1, **{"FOOT MODE": 1}),
                 160000: knobs(DENSITY=48, GLIDE=24, REVERSE=100, SCALE=5, SPREAD=100,
                               FEEDBACK=100, **{"GRAIN SIZE": 10, "SIZE VAR": 100}),
                 179200: preset}
        for frame in (128000, 134400):
            edits[frame][61] |= 128
        edits[140800][19], edits[153600][19] = 1, 2
        compare(pair, signal, writer, "edits", block, edits, 192000)
        compare(pair, signal, writer, "dense", block, {0: preset}, 192000)
    if args.quick:
        return
    for name, p in [("factory", knobs()), ("glide", knobs(GLIDE=24, DENSITY=46,
                    FEEDBACK=55, **{"GRAIN SIZE": 758})),
                    ("reverse", knobs(REVERSE=100, SPREAD=100, SCALE=3, GLIDE=0, FEEDBACK=100,
                                      DENSITY=48, **{"GRAIN SIZE": 10, "SIZE VAR": 100}))]:
        for block in (8, 16):
            compare(pair, signal, writer, name, block, {0: p}, 192000)
    for ms in (10, 85, 758, 1000):
        for density in (1, 8, 16, 24, 32, 36, 40, 46, 48):
            p = Params.from_buffer_copy(preset)
            struct.pack_into("<H", p, 44, ms | density << 10)
            compare(pair, signal, writer, f"{ms}ms-{density}", 8, {0: p}, 192000)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--before", type=Path, default=Path("archive/llfx/nebelmaschine/nebelmaschine-v18.llfx"))
    parser.add_argument("--after", type=Path, default=package)
    parser.add_argument("--quick", action="store_true", help="omit density sweep and secondary presets")
    args = parser.parse_args()
    assert hashlib.sha256(args.before.read_bytes()).hexdigest() == (
        "e0302a70bf19627e33eb85fd08aa3150cb29a7d76525a2fd46fb21e1cc792463")
    with tempfile.TemporaryDirectory() as work:
        pair = [Entry(path, Path(work)/str(v), v) for path, v in [(args.before, 18), (args.after, 19)]]
        exercise(args, pair, csv.writer(sys.stdout, lineterminator="\n"))
