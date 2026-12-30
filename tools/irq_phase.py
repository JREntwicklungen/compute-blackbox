#!/usr/bin/env python3
"""Compare matched boot phases; never replace the original strict gate."""
import json,sys
from pathlib import Path
IDS=("868b796a4103","9d4e781d54ff","0123456789ab","fedcba987654")
WARM=("1500","1501","1517","1750","3200")
LAYOUTS=("original","control","audio-0-panel-16","audio-0-panel-32","audio-0-panel-48","audio-16-panel-48")
METRICS=("irq_peak_us","cpu0_irq_percent","cpu1_scheduled_percent","cpu0_firmware_percent")
FAULTS=("late_blocks","overwritten_blocks","masked_blocks","dma_gap_frames")
def read(p): return json.loads(p.read_text())
if sys.argv[1]=="sample":
    p=Path(sys.argv[2])
    r=read(p/"report.json")
    print("PHASE:",p.parent.parent.name,p.parent.name,p.name,json.dumps({k:r[k] for k in METRICS}),flush=True)
else:
    root=Path(sys.argv[2])
    data={}
    for layout in LAYOUTS:
        for i in IDS:
            for w in WARM:
                p=root/("phase-"+layout)/layout/i/w
                if (p/"report.json").is_file() and (p.parent/"sizes.json").is_file():
                    data[layout,i,w]=(read(p/"report.json"),read(p.parent/"sizes.json"))
    rows=[]
    for layout in LAYOUTS:
        worst=0
        failures=[]
        count=0
        for i in IDS:
            for w in WARM:
                key=(layout,i,w)
                base=("original",i,w)
                if key not in data or base not in data:
                    failures.append([i,w,"missing"])
                    continue
                r,s=data[key]
                b,bs=data[base]
                worst=max(worst,r["irq_peak_us"])
                count+=1
                bad=[k for k in METRICS if r[k]>b[k]]
                bad += [k for k in bs if s[k]>bs[k]]
                if r["irq_peak_us"]>7.520486111111111: bad.append("fixed_irq_ceiling")
                if r["output_sha256"]!=b["output_sha256"]: bad.append("pcm")
                bad += [k for k in FAULTS if r[k]]
                if bad: failures.append([i,w,bad])
        rows.append({"layout":layout,"count":count,"worst_irq_us":worst,"pass":count==20 and not failures,"failures":failures})
    rows.sort(key=lambda r:(not r["pass"],len(r["failures"]),r["worst_irq_us"]))
    (root/"ranking.json").write_text(json.dumps(rows,indent=2))
    for row in rows: print("PHASE RANK:",json.dumps(row),flush=True)
    # Diagnostic run must not appear qualified when no candidate passes.
    if not any(r["pass"] for r in rows if r["layout"]!="original"): sys.exit(1)
