#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Detect exact adjacent-quarter-second replays and decode optional EP4 markers."""
import argparse
import json
import wave
from pathlib import Path


def repeats(data, width, rate):
    """Match sample bytes, including 24-bit PCM. Delay and copied length differ."""
    low, high = rate * 250 // 1000, rate * 256 // 1000
    size = len(data) // width
    seed = 48
    result = []
    pos = 0
    while pos + low + seed <= size:
        key = data[pos*width:(pos+seed)*width]
        # Skip silence, held samples and other low-information anchors.
        if len(set(key)) >= 12:
            start = (pos+low)*width
            end = (pos+high+seed)*width
            found = data.find(key, start, end)
            while found >= 0:
                if found % width == 0:
                    lag = found//width-pos
                    left, right = pos, pos+seed
                    while left and data[(left-1)*width:left*width] == data[(left+lag-1)*width:(left+lag)*width]:
                        left -= 1
                    while right+lag < size and data[right*width:(right+1)*width] == data[(right+lag)*width:(right+lag+1)*width]:
                        right += 1
                    if right-left >= rate//10:
                        result.append(dict(source=left, replay=left+lag, frames=right-left,
                                           offset=lag, start_s=round((left+lag)/rate, 6),
                                           delay_ms=round(lag*1000/rate, 4)))
                        pos = right-seed
                        break
                found = data.find(key, found+1, end)
        pos += seed
    return result


FIELDS = ('epoch', 'input_32', 'ready_16', 'underruns', 'overruns',
          'stalls', 'discarded_epoch', 'missed_in')


def decode(data, width, rate):
    # Signed PCM, little endian. Sample the sign of each two-frame symbol.
    # Require consistent packet trains; isolated sync matches are not evidence.
    signs = data[width-1::width].translate(bytes([1]*128+[0]*128))
    candidates = {}
    for phase in (0, 1):
        stream = signs[phase::2]
        for playing, prefix in enumerate((b'\1\1\0\1\0\0', b'\0\0\1\0\1\1')):
            i = stream.find(prefix)
            while 0 <= i <= len(stream)-22:
                word = sum(v << k for k, v in enumerate(stream[i+6:i+22]))
                candidates[2*i+phase] = (word & 4095, playing, word >> 12)
                i = stream.find(prefix, i+1)
    lengths = (48,) if rate == 48000 else (44,45)
    good = []
    for pos, entry in sorted(candidates.items()):
        if good and pos-good[-1][0] < min(lengths)-2:
            continue
        def neighbor(direction):
            return any(candidates.get(pos+direction*n, (None,))[0] == (entry[0]+direction)%4096
                       for n in lengths)
        if neighbor(1) or neighbor(-1):
            good.append((pos, *entry))
    if len(good)<max(10,len(signs)//4800):
        return dict(valid_packets=0, warning='No reliable marker train'), []
    events = []
    last = {}
    changes = []
    for i, (pos, seq, playing, status) in enumerate(good):
        if i:
            prev, old, live, _ = good[i-1]
            step = (seq-old+2048)%4096-2048
            if step!=1 or pos-prev not in lengths or live!=playing:
                events.append(dict(frame=pos, start_s=round(pos/rate,6), sequence_step=step,
                                   distance=pos-prev, playing=playing))
        field = FIELDS[seq%8]
        if field in last and last[field]!=status and field not in ('input_32','ready_16'):
            changes.append(dict(frame=pos, field=field, old=last[field], new=status))
        last[field]=status
    return dict(valid_packets=len(good), first=good[0][0], last=good[-1][0],
                events=events, changes=changes, last_status=last), good


def analyze(path, trace=None):
    with wave.open(str(path),'rb') as f:
        channels, width, rate, count = f.getparams()[:4]
        if channels not in (1,2) or width not in (2,3,4) or rate not in (44100,48000):
            raise ValueError('Use mono/stereo signed PCM WAV, 44.1 or 48 kHz')
        buf = f.readframes(count)
    if len(buf)!=count*channels*width:
        raise ValueError('Truncated WAV')
    def channel(index):
        if channels==1:
            return buf
        out=bytearray(count*width)
        for k in range(width):
            out[k::width]=buf[index*width+k::2*width]
        return bytes(out)
    result=dict(rate=rate,frames=count,replays=repeats(channel(0),width,rate))
    if channels==2:
        result['probe'], rows = decode(channel(1),width,rate)
        if trace and rows:
            with Path(trace).open('x') as out:
                print('frame,sequence,playing,field,value',file=out)
                for pos,seq,playing,value in rows:
                    print(pos,seq,playing,FIELDS[seq%8],value,sep=',',file=out)
    return result


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('wav',type=Path)
    parser.add_argument('--trace',help='New CSV file for decoded right-channel packets')
    args=parser.parse_args()
    print(json.dumps(analyze(args.wav,args.trace),indent=2))
