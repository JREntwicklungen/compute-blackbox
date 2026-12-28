"""Small-signal pedal curves, gesture timing and RAW PI32/host equivalence."""
import cmath
import ctypes as C
import json
import math
import os
from pathlib import Path
import random
import struct
import subprocess
import sys
import tempfile

SRC = Path("modules/pedal-effects/wah.c")
SPEC = json.loads(SRC.with_suffix(".json").read_text())
FS = 1 << 23
RAW = 68 + C.sizeof(C.c_void_p)
Port = C.c_uint8 * (RAW + C.sizeof(C.c_void_p))
State = C.c_uint32 * (SPEC["state_bytes"] // 4)


def port(model=0, pedal=0, env=0, depth=0, rate=50, shape=0, ms=150, dry=0, wet=100,
         latch=1, hz=0):
    p = Port(pedal, env+100, depth, rate, model, ms & 255, ms >> 8, shape,
             dry, wet, latch, 1, 4, int(hz > 0))
    C.c_float.from_buffer(p, 28).value = hz
    return p


def render(fn, p, x, raw=None, block=16, state=None):
    s = state if state is not None else State()
    data = (C.c_int32 * len(x))(*x)
    rx = (C.c_int32 * len(x))(*raw) if raw is not None else None
    ptr = C.c_void_p.from_buffer(p, RAW)
    for i in range(0, len(x), 2*block):
        ptr.value = C.addressof(rx) + i*4 if rx is not None else None
        fn(s, p, C.byref(data, i*4), min(block, (len(x)-i)//2))
    ptr.value = None
    return list(data)


def response(fn):
    # VOX rows from the V847 AC model (see WAH.md). Q measured at -3 dB.
    vox = [(450, 12.6, 9.06), (557, 10.1, 8.46), (750, 7.5, 8.03),
           (1060, 5.4, 7.74), (1600, 3.6, 7.60)]
    for model in range(4):
        for pedal in range(0, 101, 25):
            p = pedal/100
            y = render(fn, port(model, pedal), [FS//2]*2+[0]*16382)
            assert y[0] and y[::2] == y[1::2]
            assert max(map(abs, y[-256:])) < 8

            def db(hz):
                z = cmath.exp(-1j*math.tau*hz/48000)
                h = 0j
                for sample in y[-2::-2]:
                    h = sample + z*h
                return 20*math.log10(abs(h)/(FS/2))

            if model == 0:
                f, q, peak = 450*2**(2.3*p), 8/4**p, 6-1.6*p
            elif model == 1:
                f, q, peak = vox[pedal//25]
                assert abs(db(100)+12) < .6
            elif model == 2:
                ri = 52200*(2200/52200)**p
                rf = 10*ri
                g = 1/ri+1/3900
                f = math.sqrt(g/rf)/(math.tau*12e-9)
                q = math.sqrt(g*rf)/2
                peak = (5.86-.28)/math.hypot(1, f/7875)
                assert abs(db(30)+11.05) < 1
            else:
                f, q, peak = 180*10**p, 1/(.5-.25*p), 10**((5+7*p)/20)
                assert abs(db(41.2)) < .3
            center = db(f)
            assert abs(center-20*math.log10(peak)) < .35, (model, pedal, center, peak)
            w = math.asinh(.5/q)
            skirts = [center-db(f*math.exp(side*w)) for side in (-1, 1)]
            assert all(1.3 < x < 4.5 for x in skirts), (model, pedal, skirts)
            print(model, pedal, round(f), "Hz, dB at 41/100/center/3000/6000",
                  [round(db(h), 2) for h in (41, 100, f, 3000, 6000)])


def modulation(fn):
    def positions(p, n, raw=None, audio=None):
        state = State()
        pos = C.c_float.from_buffer(state, 40)
        out = []
        for i in range(n):
            render(fn, p, audio or [0]*32, raw, state=state)
            out.append(pos.value)
        return out

    raw = [0, 0xa5c00000]*16
    base = positions(port(pedal=50), 128)
    up = positions(port(pedal=50, env=20), 128, raw)
    down = positions(port(pedal=50, env=-20), 128, raw)
    assert up == positions(port(pedal=50, env=20), 128, [-FS//2, 0]*16, [FS]*32)
    assert base == positions(port(pedal=50, env=50), 128, None, [FS]*32)
    assert up[-1] > base[-1] > down[-1]
    assert positions(port(env=-100), 128, raw) == [0]*128
    assert positions(port(pedal=100, env=100), 128, raw) == [1]*128
    lfo = positions(port(pedal=50, depth=15, rate=100), 128)
    both = positions(port(pedal=50, env=20, depth=15, rate=100), 128, raw)
    assert max(abs(a+b-c-d) for a,b,c,d in zip(up,lfo,base,both)) < 2e-5
    for shape in range(5):
        for hz, period in ((0, 150), (12, 250)):
            x = positions(port(depth=100, shape=shape, rate=100, hz=hz), period*5)
            assert max(x)-min(x) > .3 and min(x) >= 0 and max(x) <= 1
            if shape == 0:
                assert x[0] < x[period//2] > x[period-1]
            elif shape < 3:
                assert (x[5] < x[period-1]) == (shape == 1)
            elif shape == 3:
                assert len(set(x[:period])) == 1 and len(set(x)) > 4
            else:
                assert max(abs(a-b) for a,b in zip(x,x[1:])) < .02
    # Native clock port. All 18 tempo divisions, including live tempo changes.
    s = State()
    for div in range(18):
        for bpm in (60, 180):
            hz = bpm/240*(1, 1.5, 2/3)[div//6]*2**(div%6)
            phase = s[3]
            render(fn, port(depth=90, hz=hz), [0]*32, state=s)
            assert abs(((s[3]-phase) % 2**32)*3000/2**32 - hz) < .00001


def decay(fn):
    # A muted guitar/bass string at t=100 ms. Measure time to 1/e of
    # the peak follower after muting, separate from the position glide.
    for hz in (41.2, 82.4, 196):
        x = [round(.18*FS*math.sin(math.tau*hz*i/48000)) for i in range(4800)]
        for ms in (40, 150, 800):
            s = State()
            p = port(env=50, ms=ms)
            render(fn, p, [0]*9600, [a for v in x for a in (v,v)], state=s)
            env = C.c_float.from_buffer(s, 36)
            render(fn, p, [0]*32, state=s)
            start = env.value
            assert .14 < start < .19
            render(fn, p, [0]*(ms*96), state=s)
            assert abs(env.value/start-math.exp(-1)) < .001


def parity(fn, package, work):
    from pi32_model import translate
    blob = Path(package).read_bytes()
    size, code, entry = struct.unpack_from("<HHH", blob, 26)
    assert size == C.sizeof(State) and blob[33] == 3 and not any(blob[35:38])
    assert (blob[34] >> 1) & 15 == 2
    start = (68+24*blob[32]+int.from_bytes(blob[64:68], "little")+15) & ~15
    model = translate(blob[start:start+code], entry, work, size, C.sizeof(Port),
                      raw_input=True, raw_input_offset=68)
    rng = random.Random(95)
    x = [rng.randrange(-FS//2, FS//2) for _ in range(8192)]
    raw = [rng.randrange(-FS//3, FS//3) for _ in x]
    mono = [(a+b)//2 for a,b in zip(x[::2],x[1::2]) for _ in range(2)]
    assert render(fn, port(dry=100, wet=0), x, raw) == mono
    wet = render(fn, port(), x)
    assert wet == render(fn, port(rate=100, shape=4, hz=24), x, raw)
    for dry,level in ((0,0), (200,0), (0,200), (100,100), (200,200)):
        y = render(fn, port(dry=dry,wet=level), x, raw)
        assert max(abs(v-(dry*a+level*b)/100) for v,a,b in zip(y,mono,wet)) <= 4
    for m in range(4):
        for shape in range(5):
            p = port(m, 40, -30, 65, 100, shape, 45, 50, 100, hz=32 if shape%2 else 0)
            ref = render(fn, p, x, raw)
            for block in (8,16):
                assert render(model.process, p, x, raw, block) == ref, (m,shape,block)
    for latch in (0, 1):
        p = port(latch=latch, wet=0)
        s = State()
        for count, held, bypass in [(0,0,not latch), (1,1,latch), (1,0,True),
                                    (2,1,False), (2,0,not latch)]:
            p[18], p[19] = held, count
            y = render(model.process, p, x[:512], state=s)
            assert y[256:] == (x[256:512] if bypass else [0]*256)
        p[18],p[19],p[21] = 1,3,1
        assert render(fn, p, x[:512], state=s)[256:] == (x[256:512] if not latch else [0]*256)
    print("PASS WAH all models, controls, RAW and exact PI32 PCM at DMA8/16")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as work:
        lib = Path(work)/"wah.so"
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-Wall", "-Wextra",
                        "-Werror", "-ffp-contract=off", "-shared", "-fPIC", "-DLLFX_HEADROOM=1",
                        "-DLLFX_SAMPLE_RATE=48000", "-Isdk/llfx", SRC, "-o", lib], check=True)
        fn = C.CDLL(str(lib)).llfx_process
        response(fn)
        modulation(fn)
        decay(fn)
        parity(fn, sys.argv[1], Path(work))
