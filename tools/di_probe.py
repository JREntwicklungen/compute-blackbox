#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Decode the da17 dry DI timing image only. Use original stereo PCM at 48 kHz."""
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
    # A host-resampled 48-frame packet occupied 63.89 WAV frames in the
    # NAM recording. Keep the original search first and verify this extra
    # range against serial continuity below, never the WAV clock alone.
    stretched = not spans
    if stretched:
        spans = [(b-a)/32 for a,b in zip(centers,centers[32:]) if 62*32 < b-a <= 65*32]
    if not spans:
        raise ValueError('No sustained 48-frame EP4 cadence')
    period = median(spans)
    words = []
    for t in centers:
        if t+period >= len(samples):
            break
        word = sum((samples[round(t+(3+2*i)*period/48)]>0)<<i for i in range(22))
        words.append(word if word&63 in (11,52,13,50) else None)
    irq=sum(w is not None and w&63 in (13,50) for w in words)>len(words)//2
    sync=(13,50) if irq else (11,52)
    words=[w if w is not None and w&63 in sync else None for w in words]
    def follows(i):
        a,b = words[i-1:i+1]
        return (a is not None and b is not None and abs(centers[i]-centers[i-1]-period)<2
                and ((b>>6)-(a>>6))%4096==1)
    valid = [i for i in range(1,len(words)-1) if follows(i) or follows(i+1)]
    if len(valid)<max(64,len(words)*.8):
        raise ValueError('No reliable EP4 marker train')
    if stretched and sum(follows(i) for i in valid)<.98*len(valid):
        raise ValueError('Unreliable stretched EP4 serials')
    rows = [(round(centers[i]+2*period/48+.5), (words[i]>>6)&4095,
             int(words[i]&63==sync[1]), words[i]>>18) for i in valid]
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
    return dict(irq_attribution=irq,wav_frames_per_packet=period,valid_packets=len(rows),
                marker_copies=copies,serial_deviations=jumps), rows


def analyze(path, trace=None):
    with wave.open(str(path),'rb') as f:
        channels,width,rate,n=f.getparams()[:4]
        if channels!=2 or rate!=48000 or width not in (2,3,4):
            raise ValueError('Expected stereo 48 kHz integer PCM')
        raw=f.readframes(n)
    if len(raw)!=2*n*width:
        raise ValueError('Truncated WAV')
    def channel(ch):
        out=bytearray(n*width)
        for k in range(width):
            out[k::width]=raw[ch*width+k::2*width]
        return bytes(out)
    report,rows=probe48(channel(1),width)
    report['pcm_replays']=repeats(channel(0),width,rate)
    fields=['frame','sequence','epoch','input_32','ready_8','underruns','overruns',
            'gap_125us','pending_polls','missed_in','clock_residual','step_q16']
    if report['irq_attribution']:
        fields[8]='audio_in_peak_125us'
    def signed(x):
        return (x+32768)%65536-32768
    blocks=[]
    for i,(frame,seq,_,_) in enumerate(rows):
        if seq%16 or i+16>len(rows):
            continue
        chunk=rows[i:i+16]
        if any(s!=seq+j or abs(t-frame-j*report['wav_frames_per_packet'])>2
               for j,(t,s,_,_) in enumerate(chunk)):
            continue
        status=[r[3] for r in chunk]
        word=sum(x<<(4*j) for j,x in enumerate(status[8:]))
        blocks.append([frame,seq,*status[:8],signed(word),65536+signed(word>>16)])
    if not blocks:
        raise ValueError('No complete status windows')
    if trace:
        import csv
        with Path(trace).open('x',newline='') as f:
            writer=csv.writer(f)
            writer.writerow(fields)
            writer.writerows(blocks)
    # These are 4-bit residues, not totals. Only count consecutive snapshots
    # in the recorded sequence, omitting transitions across jumps or copies.
    if not report['marker_copies']:
        for slot,name in ((4,'overruns'),(7,'missed_in')):
            samples=[(f,s,v) for f,s,_,v in rows if s%16==slot]
            deltas=[(v-old)%16 for (t,prev,old),(f,s,v) in zip(samples,samples[1:])
                    if (s-prev)%4096==16 and abs(f-t-16*report['wav_frames_per_packet'])<=2]
            report[name+'_mod16_sum']=sum(deltas)
            report[name+'_intervals']=len(deltas)
    report['windows']=len(blocks)
    report['ranges']={name:[min(col),max(col)] for name,col in zip(fields,zip(*blocks))}
    return report


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('wav')
    parser.add_argument('--trace',help='New CSV of complete 16-packet windows')
    args=parser.parse_args()
    print(json.dumps(analyze(args.wav,args.trace),indent=2))
