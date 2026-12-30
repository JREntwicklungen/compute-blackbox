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
    # XIP charge is the simulator's explicit refill penalty, not a physical
    # measurement. CPU1 charges are reported separately, never subtracted
    # from CPU0 wall time. Compare residuals and instruction counts.
    for r in rows:
        r["cpu0_flash_ticks"]=sum(t for _,t,c1 in r["flash"] if not c1)
        r["cpu1_flash_ticks"]=sum(t for _,t,c1 in r["flash"] if c1)
        r["cpu0_flash_count"]=sum(not c1 for _,_,c1 in r["misses"])
        r["residual_ticks"]=r["ticks"]-r["cpu0_flash_ticks"]
    # An IRQ already active at capture start may have pre-capture counters.
    grouped=Counter((r["cpu0_flash_count"],r["instructions"],r["residual_ticks"]) for r in rows if r["instructions"] < 100000)
    top=[]
    for r in sorted(rows,key=lambda r:-r["ticks"])[:12]:
        top.append({"irq":r["irq"],"block":r["block"],"us":r["ticks"]*1e6/hz,
                    "instructions":r["instructions"],"core0_elapsed":r["core0_elapsed"],
                    "core1_scheduled_ticks":r["core1_scheduled_ticks"],
                    "cpu0_flash_count":r["cpu0_flash_count"],"cpu0_flash_us":r["cpu0_flash_ticks"]*1e6/hz,
                    "cpu1_flash_ticks":r["cpu1_flash_ticks"],"residual_us":r["residual_ticks"]*1e6/hz,
                    "flash_events":r["flash"],"misses":[{"tick":t,"address":hex(a),"line":hex(a & ~63),"set":(a>>6)&127,"cpu1":c,"function":fn} for (t,a,c),fn in zip(r["misses"],r["miss_functions"])],"nested":r["nested"],"nested_functions":r["nested_functions"],
                    "boundary_samples":dict(Counter(r["functions"])),
                    "trace":list(zip(r["samples"],r["functions"]))})
    return {"peak_us":peak,"count":len(rows),"p50_us":durations[len(rows)//2]*1e6/hz,
            "p99_us":durations[int((len(rows)-1)*.99)]*1e6/hz,
            "histogram_ticks":dict(Counter(durations)),
            "nested_count":sum(bool(r["nested"]) for r in rows),
            "cost_groups":[{"refills":k[0],"instructions":k[1],"residual_us":k[2]*1e6/hz,"count":v} for k,v in grouped.most_common(12)],
            "pcm":report["output_sha256"],"top":top}

if __name__=="__main__":
    result={Path(p).name:summarize(Path(p)) for p in sys.argv[1:]}
    Path("build/irq-diff/summary.json").write_text(json.dumps(result,indent=2))
    for k,v in result.items():
        print("IRQ DIFF:",k,json.dumps({x:y for x,y in v.items() if x not in ("top","histogram_ticks")}))
        print("IRQ TOP:",k,json.dumps(v["top"][0]))
