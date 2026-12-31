# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import sys
import wave
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from di_probe import analyze

path=Path(sys.argv[1])
raw=path.read_bytes()
assert len(raw)==30000*48*4
target=path.with_suffix('.wav')
try:
    for replay in (False,True):
        data=bytearray(raw)
        if replay:
            a,b,c=[n*48*4 for n in (3800,4050,4300)]
            data[b:c]=raw[a:b]
        with wave.open(str(target),'wb') as f:
            f.setparams((2,2,48000,0,'NONE','NONE'))
            f.writeframes(data)
        r=analyze(target)
        assert r['valid_packets']>=29996
        assert r['ranges']['gap_125us']==[4,4]
        assert r['ranges']['pending_polls']==[1,1]
        assert r['ranges']['clock_residual']==[0,0]
        if replay:
            assert [v['delta'] for v in r['serial_deviations']]==[-250,250]
            assert r['marker_copies'][0]['matched']==250
            assert r['pcm_replays'][0]['offset']==12000
        else:
            assert not r['marker_copies'] and not r['serial_deviations']
            assert not r['pcm_replays']
    # Synthetic 63.89-frame spacing with saturated input, a wrapping overrun
    # counter and a single skipped serial. No hardware WAV enters the repo.
    import struct
    tagged=bytearray()
    for i in range(1600):
        seq=i+(i>=800)
        group=seq//16
        status=(6,14,6,0,15*group,11,1,5*group,0,0,0,0,0,10,0,0)[seq%16]
        word=52|((seq&4095)<<6)|((status&15)<<18)
        for j in range(48):
            tag=(256 if word&(1<<(j//2)) else -256) if j<44 else 0
            tagged.extend(struct.pack('<hh',0,tag))
    with wave.open(str(target),'wb') as f:
        f.setparams((2,2,48000,0,'NONE','NONE'))
        f.writeframes(b''.join(tagged[k:k+4] for j in range(1600*6389//100)
                               for k in [4*(j*4800//6389)]))
    r=analyze(target)
    assert abs(r['wav_frames_per_packet']-63.89)<.04 and not r['marker_copies']
    assert [v['delta'] for v in r['serial_deviations']]==[1]
    assert r['ranges']['gap_125us']==[11,11] and r['ranges']['input_32']==[14,14]
    for name,delta in [('missed_in',5),('overruns',15)]:
        assert r[name+'_intervals']==98 and r[name+'_mod16_sum']==98*delta
finally:
    target.unlink(missing_ok=True)
print('PASS clean DI, unchanged L, 250-packet replay across serial wrap')
