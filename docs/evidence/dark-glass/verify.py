# SPDX-License-Identifier: GPL-3.0-only
"""Host regressions and optional private A2-Full measurements. Never writes audio or weights."""
import argparse
import ctypes as ct
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile

import numpy as np

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / 'modules/pedal-effects/dark-glass.c'
DEFAULT = [50]*8 + [1, 1, 2, 1]
ULTRA = [70, 40, 100, 50, 60, 40, 60, 50, 2, 1, 0, 1]
SOL = [78, 72, 63, 40, 52, 56, 35, 52, 2, 1, 0, 1]  # approximate, from photo
F = np.array([30, 50, 80, 100, 150, 200, 300, 400, 500, 700, 1000, 1500,
              2000, 2500, 3000, 3500, 4000, 5000, 6000, 7000, 8000, 10000, 15000])
LEVELS = np.array([-52, -36, -24, -12, -6])
FS = 48000


def db(x):
    return 20*np.log10(abs(x)+1e-12)


def rms(x):
    return np.sqrt(np.mean(x*x, axis=-1))


def native(tmp, factor):
    library = tmp / f'dg{factor}.so'
    wrapper = f"""
    #include "{SOURCE}"
    unsigned size(void) {{ return sizeof(Glass); }}
    void run(void *s, unsigned char *p, int *x, int n) {{
        for (int i=0; i<n; i+=8) llfx_process(s,p,x+2*i,8);
    }}
    void drive_stage(unsigned char *p, float *x, int n) {{
        Glass s = {{0}};
        controls(&s,p);
        for (int i=0; i<n; i++) {{
            float v=x[i];
            v-=lp(&s.buffer,v,.00010405f);
            x[i]=preamp(&s,v);
        }}
    }}
    """
    subprocess.run(['cc', '-std=c11', '-O2', '-ffp-contract=off', '-fPIC', '-shared',
                    '-DLLFX_SAMPLE_RATE=48000', '-DLLFX_HEADROOM=1', f'-DDG_OS={factor}',
                    '-I', ROOT/'sdk/llfx', '-x', 'c', '-', '-o', library],
                   input=wrapper, text=True, check=True)
    lib = ct.CDLL(str(library))
    lib.run.argtypes = [ct.c_void_p, ct.c_char_p, ct.c_void_p, ct.c_int]
    lib.run.restype = None
    lib.drive_stage.argtypes = [ct.c_char_p, ct.c_void_p, ct.c_int]
    lib.drive_stage.restype = None
    # Black Mirror AC fixture, in -> drive, before GRUNT, LEVEL and master.
    # At DRIVE 50 the reverse-log pot plus end stops gives Rg = 21.175 kOhm.
    t = np.arange(FS)/FS
    for hz, expected in [(40, -1.81), (110, 9.75), (220, 16.27), (1000, 24.55)]:
        x = np.asarray(.0001*np.sin(2*np.pi*hz*t), dtype=np.float32)
        lib.drive_stage(bytes(DEFAULT+[0]*4), x.ctypes.data, len(x))
        gain = db(rms(x[FS//2:])*np.sqrt(2)/.0001)
        assert abs(gain-expected) < .2, (hz, gain, expected)

    def render(p, x, state=None):
        assert len(x) % 8 == 0 and len(p) == 12
        if state is None:
            state = ct.create_string_buffer(lib.size())
        v = np.ascontiguousarray(np.column_stack([x, x])*2**23, dtype=np.int32)
        lib.run(state, bytes(p+[0]*4), v.ctypes.data, len(x))
        assert np.array_equal(v[:, 0], v[:, 1])
        return v[:, 0]/2**23

    render.state = lambda: ct.create_string_buffer(lib.size())
    return render


def stimulus():
    t = np.arange(9600)/FS
    x = np.sin(2*np.pi*F[:, None]*t)
    x = np.vstack([x, np.sin(2*np.pi*110*t),
                   .5*(np.sin(2*np.pi*80*t)+np.sin(2*np.pi*710*t)),
                   np.where(t < .055, 0, np.sin(2*np.pi*100*t)*np.exp(-15*(t-.055)))])
    return (10**(LEVELS[:, None, None]/20)*x).flatten()


def measures(y):
    y = y.reshape(len(LEVELS), len(F)+3, 9600)
    a = np.fft.rfft(y[:, :, -4800:])/2400
    z = a[:, np.arange(len(F)), F//10]*1j
    h = a[:, -3, 11*np.arange(1, 11)]
    im = a[:, -2]
    burst = y[:, -1, 2640:9360].reshape(len(y), 14, -1)
    return dict(fr=db(z)-LEVELS[:, None], phase=np.angle(z, deg=True), h=db(h),
                thd=db(np.linalg.norm(h[:, 1:], axis=-1)/abs(h[:, 0])),
                imd=db(np.linalg.norm(im[:, [55, 63, 79, 87]], axis=-1) /
                       np.linalg.norm(im[:, [8, 71]], axis=-1)),
                burst=db(rms(burst)), swing=db(np.ptp(y[:, -3, -4800:], axis=-1)/2))


def describe(name, m):
    print(name, 'swing', m['swing'].round(1), 'THD', m['thd'].round(1),
          'IMD', m['imd'].round(1), 'onset', m['burst'][:, 0].round(1),
          'H2..5 @ -24', (m['h'][2, 1:5]-m['h'][2, 0]).round(1))


def captures(path, profiler, rates):
    sys.path.insert(0, str(profiler/'multicapture'))
    from reference import Reference
    x = stimulus()
    for f in sorted(path.glob('*.nam')):
        print(f.name, hashlib.sha256(f.read_bytes()).hexdigest())
        with Reference(f) as model:
            ref = measures(model(x))
        describe('Full', ref)
        if f.stem == 'DARKGLASS B7K ULTRA (NO CAB)':
            p, delay = ULTRA, 33.3
        elif f.stem == 'B7K-Sol':
            p, delay = SOL, -.5
        else:
            continue
        for factor, render in enumerate(rates, 1):
            m = measures(render(p, x))
            describe(factor, m)
            diff = m['fr']-ref['fr']
            phase = (m['phase']-ref['phase']-(delay+2*(factor == 1))*F*360/FS+180)%360-180
            band = (F >= 50) & (F <= 8000)
            for tag, a in [('MAE dB', abs(diff)), ('bias dB', diff), ('MAE deg', abs(phase))]:
                print(tag, a[:, band].mean(axis=1).round(2))
            print('30 Hz dB error', diff[:, 0].round(1), 'onset MAE',
                  abs(m['burst'][:, 0]-ref['burst'][:, 0]).mean().round(2))
            print('H1 gain -36, -12', m['fr'][[1, 3]].round(1), ref['fr'][[1, 3]].round(1))


def checks(run):
    t = np.arange(FS)/FS
    x = .125*np.sin(2*np.pi*110*t)
    dry = DEFAULT.copy()
    dry[1] = 0
    y = run(dry, x)
    assert np.array_equal(y, run([100, 0, 0, 50]+dry[4:8]+[2, 2, 1, 0], x))
    assert not run([50, 100, 0]+DEFAULT[3:], x).any()
    assert not run([50, 50, 50, 0]+DEFAULT[4:], x).any()
    assert max(abs(2*run([50, 50, 50, 25]+DEFAULT[4:], x)-run(DEFAULT, x))) < 2e-6
    impulse = np.zeros(FS)
    # Keep the EQ impulse above PCM quantization noise and below limiting.
    impulse[0] = .05
    flat = np.fft.rfft(run(dry, impulse))
    for j, freqs in enumerate([[100], [250, 500, 1000], [1500, 3000], [5000]], 4):
        for k, freq in enumerate(freqs):
            p = dry.copy()
            if j in (5, 6):
                p[j+5] = k
            for value in (0, 100):
                p[j] = value
                gain = db(np.fft.rfft(run(p, impulse))/flat)
                print(j, freq, value, round(gain[freq], 2))
                assert abs(gain[freq]-(12 if value else -12)) < .35
                if j in (5, 6):
                    assert abs(abs(gain[20:20001]).argmax()+20-freq) < .02*freq
    for j, freq in [(8, 80), (9, 5000)]:
        x = .0002*np.sin(2*np.pi*freq*t)
        p = DEFAULT.copy()
        p[:3] = [20, 100, 100]
        outputs = []
        for setting in range(3):
            p[j] = setting
            outputs.append(rms(run(p, x)[FS//2:]))
        assert outputs[0] < outputs[1] < outputs[2]
    for j in range(4, 8):
        s = run.state()
        p = dry.copy()
        p[j] = 0
        x = .3*np.sin(2*np.pi*110*t)
        run(p, x, s)
        p[j] = 100
        assert max(abs(np.diff(run(p, x, s)[:1100], 2))) < .005
    rng = np.random.default_rng(42)
    state = run.state()
    for i in range(2048):
        p = list(rng.integers(2, size=12)*np.array([100]*8+[2, 2, 2, 1]))
        assert max(abs(run(p, rng.uniform(-7.99, 7.99, 512), state))) < 2
    assert max(abs(run(DEFAULT, np.zeros(10*FS), state)[-FS:])) < 1e-5
    for level in (.06, .25, .9):
        x = level*(.68*np.sin(2*np.pi*30.87*t)+.21*np.sin(2*np.pi*61.74*t)
                   +.11*np.sin(2*np.pi*246.96*t))*np.exp(-3*t)
        y = run(DEFAULT, x)
        print('B0', level, 'peak dBFS', db(max(abs(y))).round(2), 'gain', db(rms(y)/rms(x)).round(2))
        assert .001 < max(abs(y)) < 1
    assert max(abs(run([100, 100, 100, 50]+[100]*4+[2, 2, 2, 1], x))) < 1


def nominal_output(run):
    sys.path.insert(0, str(ROOT/'tests'))
    from gain_staging import stimulus
    x = np.asarray(stimulus()[::2])/2**23
    y = run(DEFAULT, x)
    # Factory RMS before device Master, HEAVY METAL v5 and BLUES DRIVER v4.
    target = (-21.67 - 22.47)/2
    level, peak = db(rms(y)), db(max(abs(y)))
    print('SDK chord RMS and peak dBFS', round(level, 3), round(peak, 3))
    assert abs(level-target) < .05 and peak < 0


def alias(run):
    for freq in [313, 997, 1999, 3001, 4967, 7001]:
        x = .125*np.sin(2*np.pi*freq*np.arange(2*FS)/FS)
        result = []
        for drive in (50, 100):
            y = run([drive, 100, 100]+DEFAULT[3:], x)[-FS:]
            z = abs(np.fft.rfft(y))
            z[0] = 0
            folded = np.arange(len(z)) % freq != 0
            result.append(db(np.linalg.norm(z[folded])/np.linalg.norm(z[~folded])).round(1))
        print('nonharmonic dB', freq, *result)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--captures', type=Path)
    parser.add_argument('--profiler', type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        rates = [native(Path(work), factor) for factor in (1, 2)]
        for factor, run in enumerate(rates, 1):
            print('OS', factor)
            checks(run)
            alias(run)
        nominal_output(rates[1])
        for drive in (0, 25, 50, 75, 100):
            describe(drive, measures(run([drive, 100, 100]+DEFAULT[3:], stimulus())))
        if args.captures:
            if not args.profiler:
                parser.error('Supply --profiler with its built multicapture bridge')
            captures(args.captures, args.profiler, rates)
