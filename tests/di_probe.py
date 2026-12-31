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
finally:
    target.unlink(missing_ok=True)
print('PASS clean DI, unchanged L, 250-packet replay across serial wrap')
