# SPDX-License-Identifier: GPL-3.0-or-later
"""SCHIM DLY host, native and optional strict firmware checks."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import ctypes as ct
import json
import math
import os
from pathlib import Path
import random
import struct
import subprocess
import tempfile
import zlib

from palindrom_dly import BANK, FS, RAW_OFFSET, ROOT, level, pulse, read, wav

SOURCE = ROOT / "modules/pedal-effects/schim-dly.c"
SPEC = json.loads(SOURCE.with_suffix(".json").read_text())


def strict(firmware, module, out, selected=()):
    out.mkdir(parents=True, exist_ok=True)
    source = [0]*48000
    for at, hz in ((500, 220), (500, 330), (2300, 175), (7100, 247), (11100, 294)):
        pulse(source, at, 640, FS*.13, hz)
    wav(out/"phrase.wav", source)
    wav(out/"short.wav", source[:8000])

    def run(case):
        name, modules, dma, overrides, options = case
        mask = (1 << len(modules))-1
        spec = dict(dma=dma, modules=list(map(str, modules)), parameters=overrides,
                    require_execution=[p.name for p in modules], **options)
        spec.setdefault("events", []).insert(0, {"frame":128, "expect":{"fx_live.enabled":mask}})
        path = out/f"{name}.json"
        path.write_text(json.dumps(spec, indent=2))
        dest = out/name
        with (out/f"{name}.log").open("w") as log:
            subprocess.run([ROOT/"tools/compumulator.sh", "run", "--mode", "strict", "--mhz", "360",
                            "--firmware", firmware, "--elf", firmware.with_name("compute.elf"),
                            "--scenario", path, "--input", out/("short.wav" if name.startswith("tails") else "phrase.wav"), "--out", dest],
                           check=True, stdout=log, stderr=subprocess.STDOUT)
        r = json.loads((dest/"report.json").read_text())
        print(f"{name} IRQ {r['cpu0_irq_percent']:.2f}% peak {r['irq_peak_us']:.2f} us "
              f"slack {r['minimum_slack_us']:.2f} us DMA {r['last_dma_frames']}", flush=True)
        a, b = r["before"], r["after"]
        assert not r["failure"] and not r["diagnostics"] and r["mode"] == "strict", name
        assert r["peak_dma_frames"] == r["last_dma_frames"] == 8, name
        assert r["clock_mhz"] == r["capture_clock_mhz"] == 360, name
        assert not any(r[k] for k in ("late_blocks", "overwritten_blocks", "masked_blocks", "dma_gap_frames")), name
        assert r["minimum_slack_us"] > 0 and b["fx_live.enabled"] == mask and not b["llp_missing"], name
        assert a["runtime_deadline_misses"] == b["runtime_deadline_misses"], name
        if module in modules:
            crc = int.from_bytes(module.read_bytes()[-4:], "little")
            assert b[f"slot{modules.index(module)}.crc"] == crc, name
        if name == "edits":
            assert a["slot0.budget_key"] != b["slot0.budget_key"]
        if name.startswith("tails"):
            y = read(dest/"output.wav")
            during = level(y, 5100, 6800)
            assert (during > 4000 if name == "tails-1" else during <= 32), (name, during)
            assert level(y, 74000, 80000) <= 32, name
        if name.startswith("nam"):
            assert b["spl.bound"] and not b["spl.long_on"] and b["nam_lane.jobs"] > a["nam_lane.jobs"]
            for key in ("nam_lane.misses", "spl.misses", "spl.drops", "spl.overruns", "fm1_cpu1_fault.count"):
                assert a[key] == b[key], (name, key)

    def cases():
        for dma in (8, "minimal"):
            for name, modules in (("empty", []), ("palindrom", [BANK/"palindrom-dly.llfx"]),
                                  ("digital", [BANK/"ddly.llfx"]), ("schim", [module])):
                yield f"{name}-{dma}", modules, dma, {}, {}
                if modules:
                    yield f"nam-{name}-{dma}", [BANK/"NAM-DUAL.llfx", BANK/"CAB-IR.llfx", *modules], dma, {
                        "1":{"Long":0}}, {"ir":str(BANK/"ir/Atlanta.llir"), "require_cpu1_jobs":True}

            extreme = dict(TIME=10, PITCH=0, REVERSE=0, FEEDBACK=100, WET=61, DRY=0)
            yield f"nam-slow-{dma}", [BANK/"NAM-DUAL.llfx", BANK/"CAB-IR.llfx", module], dma, {
                "1":{"Long":0}, "2":extreme}, {"ir":str(BANK/"ir/Atlanta.llir"), "require_cpu1_jobs":True}
            yield f"fast-{dma}", [module], dma, {"0":dict(extreme, PITCH=48, REVERSE=1)}, {}
        yield "edits", [module], 8, {"0":dict(extreme, REVERSE=1)}, {
            "mappings":[[21,0,1,0,48], [22,0,2,0,1], [23,0,0,10,80]],
            "events":[{"frame":t, "cc":cc, "value":v} for t,cc,v in (
                (1920,21,127), (3600,22,0), (5400,21,64), (7200,23,127),
                (9000,21,0), (12000,22,127), (14400,23,0), (18000,21,44))]}
        yield "maximum", [module], 8, {"0":dict(extreme, TIME=1200, REVERSE=1)}, {
            "tail_frames":94000, "pcm":[{"start":57600, "end":115200, "min_rms":200}]}
        yield "sync", [module], 8, {"0":{"SYNC":1, "DIVISION":4, "TIME":10}}, {}
        for tails in (0, 1):
            yield f"tails-{tails}", [module], 8, {"0":dict(extreme, TIME=50, PITCH=24, TAILS=tails)}, {
                "mappings":[[21,0,8]], "tail_frames":76000, "events":[
                    {"frame":4064, "cc":21, "value":0},
                    {"frame":5000, "expect":{"fx_live.enabled":0}},
                    {"frame":72000, "cc":21, "value":127},
                    {"frame":74000, "expect":{"fx_live.enabled":1}}]}

    jobs = [case for case in cases() if not selected or case[0] in selected]
    names = {case[0] for case in jobs}
    assert set(selected) <= names
    with ThreadPoolExecutor(max_workers=3) as pool:
        list(pool.map(run, jobs))
    # 1/8 @ 120 BPM is the same 250 ms as Factory Default.
    if {"sync", "schim-8"} <= names:
        assert read(out/"sync/output.wav") == read(out/"schim-8/output.wav")


def params(time=250, pitch=12, reverse=1, feedback=35, wet=52, dry=61, retrig=1, sync_frames=0):
    p = bytearray(128)
    struct.pack_into("<H8B", p, 0, time, pitch+24, reverse, feedback, wet, dry, retrig, 4,
                     3 if sync_frames else 1)
    struct.pack_into("<f", p, 24, sync_frames)
    return p


def render(proc, x, p, *, block=64, raw=None, edits=None):
    state = ct.create_string_buffer(SPEC["state_bytes"])
    result = []
    for i in range(0, len(x)//2, block):
        if edits and i in edits:
            p = edits[i]
        audio = x[2*i:2*(i+block)]
        data = (ct.c_int32 * len(audio))(*audio)
        side = type(data)(*(audio if raw is None else raw[2*i:2*(i+block)]))
        port = bytearray(p)
        struct.pack_into("P", port, RAW_OFFSET, ct.addressof(side))
        proc(state, (ct.c_uint8 * 128).from_buffer(port), data, len(audio)//2)
        result.extend(data)
        p[16] = 0
    return result


def mono(y):
    return [(l+r)*.5 for l, r in zip(y[::2], y[1::2])]


def tone(hz, frames):
    return [v for i in range(frames) for v in [round(.18*FS*math.sin(2*math.pi*i*hz/48000))]*2]


def verify_host(proc):
    rng = random.Random(490)
    x = [rng.randrange(-8*FS, 8*FS) for _ in range(4096)]
    assert render(proc, x, params(wet=0), block=7) == x
    assert not any(render(proc, x, params(wet=0, dry=0)))
    wet = dict(wet=61, dry=0, feedback=0, retrig=0)
    # Measure signed pitch independently of the reader using rising zero crossings.
    n = 4800
    x = tone(1000, n*4)
    for st in range(-24, 25):
        ratio = 2**(st/12)
        for reverse in (0, 1):
            y = mono(render(proc, x, params(100, st, reverse, **wet)))
            assert not any(y[:n])
            for i in (n, 2*n, 3*n):
                part = y[i+150:i+int(n/max(1, ratio))-50]
                crossings = [j-a/(b-a) for j, (a, b) in enumerate(zip(part, part[1:])) if a < 0 <= b]
                hz = 48000*(len(crossings)-1)/(crossings[-1]-crossings[0])
                assert abs(hz/(1000*ratio)-1) < .001, (st, reverse, hz)
                if ratio >= 1.25:
                    assert max(map(abs, y[i+int(n/ratio)+400:i+n-16])) < 50
    print("PASS 49 pitches x 2 directions, 3 launches per pitch, error <0.1%")
    # Pitch edits at a new capture must leave every subsequent start on the grid.
    pitches = [24, -24, 12, 0, 7, -4]*12
    edits = {960*i:params(20, st, 1, **wet) for i, st in enumerate(pitches)}
    y = mono(render(proc, tone(1000, 960*(len(pitches)+1)), params(), edits=edits))
    for j, st in enumerate(pitches, 1):
        segment = y[960*j:960*(j+1)]
        assert max(map(abs, segment[130:215])) > FS*.12, (j, st)
        if st >= 12:
            assert max(map(abs, segment[810:930])) < 50, (j, st)
        if st <= 0:
            assert max(map(abs, segment[810:930])) > FS*.12, (j, st)
    # Two distinct timestamps distinguish a true reversal from a delayed copy.
    for ms in (10, 250, 800, 1200):
        t = ms*48
        x = [0]*(6*t)
        pulse(x, t//3, 80, FS//4)
        pulse(x, 3*t//4, 80, FS//8)
        for reverse in (0, 1):
            y = render(proc, x, params(ms, 0, reverse, 75, 61, 0, 0))
            assert not any(y[:2*t]) and y[::2] != y[1::2]
            for j in (1, 2):
                at = j*t
                mid = mono(y[2*at:2*(at+t)])
                peak = max(range(t), key=lambda k: abs(mid[k]))
                assert abs(peak - (2*t//3 if reverse and j == 1 else t//3)) < 20, (ms, reverse, peak)
    # A two-note attack must survive three successive octave shifts in both directions.
    for st in (-12, 12):
        t = 12000
        x = [0]*(8*t)
        for f in (320, 480):
            pulse(x, 1400, 1920, FS*.13, f)
        for reverse in (0, 1):
            y = mono(render(proc, x, params(250, st, reverse, 80, 61, 0, 0)))
            for j in (1, 2, 3):
                part = y[j*t:(j+1)*t]
                def power(freq):
                    w = 2*math.pi*freq/48000
                    return abs(complex(sum(v*math.sin(w*i) for i,v in enumerate(part)),
                                       sum(v*math.cos(w*i) for i,v in enumerate(part))))
                for f in (320, 480):
                    target = f*2**(st*j/12)
                    assert power(target) > max(1e6, 4*power(target*1.2)), (st, reverse, j, f)
    print("PASS stereo dry and wet, order, 10–1200 ms, polyphonic feedback ±12/24/36 st")
    # RAW sidechain differs from the in-chain input. Reset the recording
    # at frame 960 even when the phrase reaches this slot 600 frames later.
    x = [0]*20000
    pulse(x, 1560, 180, FS*.2)
    raw = [0]*len(x)
    raw[1921] = FS//4
    y = render(proc, x, params(80, 0, 1, 0, 61, 0), raw=raw)
    assert level(y, 7900, 8100) > FS*.12 and level(y, 5900, 6300) < 100
    plain = render(proc, x, params(80, 0, 1, **wet), raw=raw)
    assert level(plain, 5900, 6300) > FS*.12
    assert plain == render(proc, x, params(10, 0, 1, sync_frames=3840, **wet))
    x = [0]*90000
    for at in range(600, 44000, 12000):
        pulse(x, at, 400, FS*.2)
    assert level(render(proc, x, params(1200)), 12000, 42000) > 4000
    reset = params(1200, -24, 1, 100, 61, 0)
    reset[16] = 1
    x = tone(440, 57600)+[0]*130000
    assert not any(render(proc, x, params(1200), edits={57600:reset})[115200:])
    p = params(50, 24, 0, **wet)
    good = level(render(proc, tone(750, 4800), p), 2600, 2900)
    alias = level(render(proc, tone(6000, 4800), p), 2600, 2900)
    assert good > FS*.1 and alias < good*.003, (good, alias)
    # A continuously recirculating forward loop should shed DC and sub-bass.
    for hz in (5, 800):
        y = render(proc, tone(hz, 9600)+[0]*76800, params(200, 0, 0, 100, 61, 0, 0))
        first = level(y, 12000, 16800)
        last = level(y, 40800, 45600)
        assert last < .01*first if hz == 5 else last > .95*first
    print("PASS RAW attack/re-arm, SYNC, reset, HPF and anti-aliasing")


def verify_package(proc, path, work):
    from pi32_model import translate
    img = path.read_bytes()
    assert img[:8] == b"LLFX\x82\x01\x05\x01"
    assert struct.unpack_from("<4I", img, 8) == (len(img), int(SPEC["id"], 0), 1, 48000)
    assert struct.unpack_from("<H", img, 26)[0] == SPEC["state_bytes"]
    assert img[40:60].split(b"\0")[:2] == [b"SCHIM DLY", b"DLY"]
    assert img[32] == 10 and img[35:38] == bytes(3)
    assert [img[68+24*i+19] for i in range(10)] == [1,0,0,0,3,2,0,6,4,12]
    assert zlib.crc32(img[:-4]) == int.from_bytes(img[-4:], "little")
    start = (68+24*img[32]+int.from_bytes(img[64:68],"little")+15)&~15
    size, entry = struct.unpack_from("<HH",img,28)
    assert img[start+size+24:start+size+40] == params()[:16]
    native = translate(img[start:start+size], entry, work, SPEC["state_bytes"], 128,
                       raw_input=True, raw_input_offset=68).process
    x = tone(443, 24000)
    for block in (8, 16):
        edits = {i*3840:params(20, st, i%2, 100, 61, 0) for i, st in enumerate((-24, 24, -7, 0, 12, 5))}
        a = render(proc, x, params(), block=block, edits=edits)
        b = render(native, x, params(), block=block, edits=edits)
        assert a == b, next((i,l,r) for i,(l,r) in enumerate(zip(a,b)) if l!=r)
    print(f"PASS {len(img)} B, factory, CRC and exact PI32/host PCM with RAW, DMA8/16")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    parser.add_argument("--firmware", type=Path)
    parser.add_argument("--case", action="append", default=[])
    parser.add_argument("--out", type=Path, default=ROOT/"build/schim-strict")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        shared = Path(tmp)/"schim.so"
        subprocess.run([os.getenv("CC","cc"), "-std=c11", "-O2", "-ffp-contract=off", "-Wall", "-Wextra",
                        "-Werror", "-shared", "-fPIC", "-DLLFX_SAMPLE_RATE=48000", "-DLLFX_HEADROOM=1",
                        "-I", ROOT/"sdk/llfx", SOURCE, "-lm", "-o", shared], check=True)
        proc = ct.CDLL(str(shared)).llfx_process
        proc.restype = None
        verify_host(proc)
        verify_package(proc, args.package, Path(tmp))
    if args.firmware:
        strict(args.firmware.resolve(), args.package.resolve(), args.out.resolve(), args.case)
