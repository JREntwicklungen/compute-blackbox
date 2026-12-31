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


def probe48(data, width):
    """Mono EP4 diagnostic track, nominal 48-frame packets, possibly resampled.
    Infer WAV spacing from the four silent trailer samples, never from serials.
    Marker equality does not imply PCM equality or measure USB wall time.
    """
    import re
    from statistics import median
    level = 256 << (8*(width-2))
    samples = [int.from_bytes(data[i:i+width], 'little', signed=True)
               for i in range(0,len(data),width)]
    quiet = bytes(abs(x)<.45*level for x in samples)
    centers = [(m.start()+m.end()-1)/2 for m in re.finditer(b'\x01+', quiet)
               if 3 <= len(m.group()) <= 6]
    spans = [(b-a)/32 for a,b in zip(centers,centers[32:]) if 46*32 <= b-a <= 62*32]
    if not spans:
        raise ValueError('No sustained 48-frame EP4 cadence')
    period = median(spans)
    words = []
    for t in centers:
        if t+period >= len(samples):
            break
        word = sum((samples[round(t+(3+2*i)*period/48)]>0)<<i for i in range(22))
        words.append(word if word&63 in (11,52) else None)
    def follows(i):
        a,b = words[i-1:i+1]
        return (a is not None and b is not None and abs(centers[i]-centers[i-1]-period)<2
                and ((b>>6)-(a>>6))%4096==1)
    valid = [i for i in range(1,len(words)-1) if follows(i) or follows(i+1)]
    if len(valid)<max(64,len(words)*.8):
        raise ValueError('No reliable EP4 marker train')
    rows = [(round(centers[i]+2*period/48+.5), (words[i]>>6)&4095,
             int(words[i]&63==52), words[i]>>18) for i in valid]
    # Require a full run of matching serials, playing flags and status nibbles.
    last, copies, jumps = {}, [], []
    for i,(frame,seq,playing,status) in enumerate(rows):
        if i:
            prev,old = rows[i-1][:2]
            skipped = (seq-old-round((frame-prev)/period)+2048)%4096-2048
            if skipped:
                jumps.append(dict(at_s=round(frame/48000,6),delta=skipped))
        key = seq,playing,status
        j = last.get(key)
        last[key] = i
        if j is None or i-j>1000 or (copies and i<copies[-1]['end']):
            continue
        n = 0
        while i+n<len(rows) and j+n<i and rows[i+n][1:]==rows[j+n][1:]:
            if n and ((rows[i+n][1]-rows[i+n-1][1])%4096!=1 or
                      (rows[j+n][1]-rows[j+n-1][1])%4096!=1):
                break
            n += 1
        if n>=100:
            copies.append(dict(at_s=round(frame/48000,6),matched=n,
                               offset_frames=frame-rows[j][0],end=i+n))
    for copy in copies:
        del copy['end']
    return dict(wav_frames_per_packet=period,valid_packets=len(rows),
                marker_copies=copies,serial_deviations=jumps), rows


def analyze(path, trace=None, mono_probe=False, timing=False):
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
    if mono_probe and (channels,rate)!=(1,48000):
        raise ValueError('Expected mono 48 kHz probe WAV')
    if channels==2 or mono_probe:
        result['probe'], rows = probe48(buf,width) if mono_probe else decode(channel(1),width,rate)
        fields = FIELDS
        if timing:
            fields = ('epoch','poll_gap_125us','pending_polls') + FIELDS[3:]
            probe = result['probe']
            if 'last_status' in probe:
                probe['last_status'] = {fields[FIELDS.index(k)]:v for k,v in probe['last_status'].items()}
            for slot in (1,2):
                values = [v for _,seq,_,v in rows if seq%8==slot]
                probe[fields[slot]] = {k:values.count(k) for k in sorted(set(values))}
        if trace and rows:
            with Path(trace).open('x') as out:
                print('frame,sequence,playing,field,value',file=out)
                for pos,seq,playing,value in rows:
                    print(pos,seq,playing,fields[seq%8],value,sep=',',file=out)
    return result


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('wav',type=Path)
    parser.add_argument('--trace',help='New CSV file for decoded right-channel packets')
    parser.add_argument('--mono-probe',action='store_true',help='Decode isolated EP4 R at 48 kHz')
    parser.add_argument('--timing',action='store_true',help='EP4 timing image only: peak gaps in 125 us bins and consecutive pending polls, both capped at 15')
    args=parser.parse_args()
    print(json.dumps(analyze(args.wav,args.trace,args.mono_probe,args.timing),indent=2))
