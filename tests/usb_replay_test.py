#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Regression for the measured replay offsets. No recording is checked in."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import wave

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
from usb_replay import analyze, probe48

# Source start, delay and exact copied length, measured in 48 kHz frames.
CASES=[(1694,12171,12169),(261817,12171,12169),(393040,12171,12121),
       (479114,12171,12120),(682508,12163,5887)]


def check(tmp, raw, rate):
    path=tmp/'probe.wav'
    def inspect(data):
        with wave.open(str(path),'wb') as out:
            out.setparams((2,2,rate,0,'NONE','NONE'))
            out.writeframes(data)
        return analyze(path)
    clean=inspect(raw)
    assert not clean['replays']
    assert clean['probe']['valid_packets']==20000
    assert all(e['sequence_step']==1 for e in clean['probe']['events'])
    assert clean['probe']['first']==0
    if rate!=48000:
        return
    # A stretched mono export can hide a copy from exact PCM comparison.
    # Start near the 12-bit serial wrap. Shift back 250 then skip 250.
    right = b''.join(raw[i:i+2] for i in range(3700*192+2,5000*192,4))
    def stretch(track):
        return b''.join(track[j:j+2] for i in range(len(track)*5//8)
                        for j in [2*(i*4//5)])
    baseline,_ = probe48(stretch(right),2)
    assert not baseline['marker_copies'] and not baseline['serial_deviations']
    shifted = right[:500*96]+right[250*96:750*96]+right[1000*96:]
    report,_ = probe48(stretch(shifted),2)
    assert [x['delta'] for x in report['serial_deviations']]==[-250,250]
    assert [x['matched'] for x in report['marker_copies']]==[250]
    try:
        probe48(bytes(len(right)),2)
    except ValueError:
        pass
    else:
        raise AssertionError('Silence decoded as markers')
    for both in (False,True):
        data=bytearray(raw)
        for start,delay,count in CASES:
            a,b,n=4*start,4*(start+delay),4*count
            for byte in range(4 if both else 2):
                data[b+byte:b+byte+n:4]=raw[a+byte:a+byte+n:4]
        report=inspect(data)
        assert [(x['source'],x['offset'],x['frames']) for x in report['replays']]==CASES
        backwards=[e['frame'] for e in report['probe']['events'] if e['sequence_step']<0]
        if both:
            assert len(backwards)==len(CASES),backwards
            for pos,(start,delay,_) in zip(backwards,CASES):
                assert abs(pos-start-delay)<=96,(start,pos)
        else:
            assert not backwards
    print('PASS 5 exact replays: distinguish left-only copies from copies including EP4 markers')


with tempfile.TemporaryDirectory() as name:
    tmp=Path(name)
    with (tmp/'usb_coeff.inc').open('wb') as out:
        subprocess.run([sys.executable,'tools/usb_filter.py'],cwd=ROOT,stdout=out,check=True)
    exe=tmp/'capture'
    subprocess.run([os.environ.get('CC','cc'),'-std=c11','-O2','-Wall','-Wextra','-Werror',
                    '-fsanitize=undefined','-fno-sanitize-recover=all','-DCOMPUTE_WET=1',
                    '-I'+name,'tests/usb_replay.c','firmware/usb/asrc.c','-o',exe],cwd=ROOT,check=True)
    for rate in (44100,48000):
        for worker in (0,1):
            check(tmp,subprocess.check_output([exe,str(rate),str(worker)]),rate)
            print('PASS',rate,'worker',worker,'20 s, wrap, stale epochs, 20000 markers')
