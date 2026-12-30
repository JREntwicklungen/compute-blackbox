#!/usr/bin/env python3
"""Compare completed ALNK IRQ events, not sampled block maxima."""
import json
import sys
from collections import Counter
from pathlib import Path

def summarize(folder):
    report=json.loads((folder/"report.json").read_text())
    rows=json.loads((folder/"irq-profile-symbols.json").read_text())
    hz=report["ticks_per_second"]
    if not rows:
        raise ValueError("no completed IRQ observations")
    durations=sorted(r["ticks"] for r in rows)
    peak=durations[-1]*1e6/hz
    if abs(peak-report["irq_peak_us"])>1e-6:
        raise ValueError("profile peak differs from native observer")
    top=[]
    for r in sorted(rows,key=lambda r:-r["ticks"])[:12]:
        top.append({"irq":r["irq"],"block":r["block"],"us":r["ticks"]*1e6/hz,
                    "nested":r["nested"],"nested_functions":r["nested_functions"],
                    "boundary_samples":dict(Counter(r["functions"])),
                    "trace":list(zip(r["samples"],r["functions"]))})
    return {"peak_us":peak,"count":len(rows),"p50_us":durations[len(rows)//2]*1e6/hz,
            "p99_us":durations[int((len(rows)-1)*.99)]*1e6/hz,
            "histogram_ticks":dict(Counter(durations)),
            "nested_count":sum(bool(r["nested"]) for r in rows),
            "pcm":report["output_sha256"],"top":top}

if __name__=="__main__":
    result={Path(p).name:summarize(Path(p)) for p in sys.argv[1:]}
    Path("build/irq-diff/summary.json").write_text(json.dumps(result,indent=2))
    for k,v in result.items():
        print("IRQ DIFF:",k,json.dumps({x:y for x,y in v.items() if x not in ("top","histogram_ticks")}))
        print("IRQ TOP:",k,json.dumps(v["top"][0]))
