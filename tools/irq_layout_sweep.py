#!/usr/bin/env python3
"""Generate reversible linker-only variants, and enforce original resource ceilings."""
import json,sys
from pathlib import Path
from itertools import product

VARIANTS = {"control":(0,0), **{f"audio-{a}-panel-{b}":(a,b) for a,b in product((0,16,32,48),(0,16,32,48)) if a or b}}
def layout(source,name):
    a,b=VARIANTS[name]
    for marker,offset in (("        _audio_xip_begin = .;",a),("        /* Keep panel indicators with the shift register, away from ALNK cache lines. */",b)):
        assert source.count(marker)==1
        source=source.replace(marker, f"        . += {offset};\n"+marker)
    return source

if sys.argv[1]=="generate":
    p=Path(sys.argv[2])
    p.write_text(layout(p.read_text(),sys.argv[3]))
elif sys.argv[1]=="names":
    print(" ".join(VARIANTS))
else:
    root=Path(sys.argv[2])
    base=json.loads((root/"original"/"report.json").read_text())
    baseline=json.loads((root/"original"/"sizes.json").read_text())
    rows=[]
    for name in VARIANTS:
        p=root/name
        if not (p/"report.json").is_file() or not (p/"sizes.json").is_file():
            rows.append({"variant":name,"pass":False,"error":"missing report"})
            continue
        r=json.loads((p/"report.json").read_text())
        sizes=json.loads((p/"sizes.json").read_text())
        delta={k:sizes[k]-v for k,v in baseline.items()}
        timing={k:r[k]-base[k] for k in ("irq_peak_us","cpu0_irq_percent","cpu1_scheduled_percent","cpu0_firmware_percent")}
        ok=all(v<=0 for v in timing.values()) and all(v<=0 for v in delta.values()) and r["output_sha256"]==base["output_sha256"] and not any(r[k] for k in ("late_blocks","overwritten_blocks","masked_blocks","dma_gap_frames"))
        rows.append({"variant":name,"pass":ok,"irq":r["irq_peak_us"],"timing_delta":timing,"size_delta":delta,"pcm_equal":r["output_sha256"]==base["output_sha256"]})
    rows.sort(key=lambda r:(not r["pass"],r.get("irq",float("inf"))))
    (root/"ranking.json").write_text(json.dumps(rows,indent=2))
    for r in rows: print("LAYOUT:",json.dumps(r))
