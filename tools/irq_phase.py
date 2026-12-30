#!/usr/bin/env python3
"""Compare matched boot phases; never replace the original strict gate."""
import json,sys
from pathlib import Path
IDS=("868b796a4103","9d4e781d54ff","0123456789ab","fedcba987654")
WARM=("1500","1501","1517","1750","3200")
LAYOUTS=("original","candidate")
PROFILES=("m12-unified","m12-modern")
METRICS=("irq_peak_us","cpu0_irq_percent","cpu1_scheduled_percent","cpu0_firmware_percent")
FAULTS=("late_blocks","overwritten_blocks","masked_blocks","dma_gap_frames")
def read(p): return json.loads(p.read_text())
if sys.argv[1]=="sample":
    p=Path(sys.argv[2])
    r=read(p/"report.json")
    print("PHASE:",p.parent.parent.name,p.parent.name,p.name,json.dumps({k:r[k] for k in METRICS}),flush=True)
else:
    root=Path(sys.argv[2])
    rows=[]
    for profile in PROFILES:
        data={}
        for layout in LAYOUTS:
            for i in IDS:
                for w in WARM:
                    p=root/("phase-"+profile+"-"+layout)/layout/i/w
                    if not (p/"report.json").is_file():
                        p=root/("phase-"+profile+"-"+layout)/profile/layout/i/w
                    if (p/"report.json").is_file() and (p.parent/"sizes.json").is_file():
                        data[layout,i,w]=(read(p/"report.json"),read(p.parent/"sizes.json"))
        failures=[]
        count=0
        worst={layout:{k:0 for k in METRICS} for layout in LAYOUTS}
        for i in IDS:
            for w in WARM:
                if any((layout,i,w) not in data for layout in LAYOUTS):
                    failures.append([i,w,["missing"]])
                    continue
                r,s=data["candidate",i,w]
                b,bs=data["original",i,w]
                count+=1
                for layout,report in (("original",b),("candidate",r)):
                    for k in METRICS: worst[layout][k]=max(worst[layout][k],report[k])
                bad=[k for k in METRICS if r[k]>b[k]]
                bad += [k for k in bs if s[k]>bs[k]]
                if r["irq_peak_us"]>7.520486111111111: bad.append("fixed_irq_ceiling")
                if r["output_sha256"]!=b["output_sha256"]: bad.append("pcm")
                bad += [k for k in FAULTS if r[k]]
                if bad: failures.append([i,w,bad])
        row={"profile":profile,"count":count,"worst":worst,"pass":count==20 and not failures,"failures":failures}
        rows.append(row)
        print("PHASE FINAL:",json.dumps(row),flush=True)
    (root/"ranking.json").write_text(json.dumps(rows,indent=2))
    if not all(r["pass"] for r in rows): sys.exit(1)
