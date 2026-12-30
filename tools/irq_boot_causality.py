#!/usr/bin/env python3
"""Diagnostic-only intervention; never ship fixed identity or hash."""
import sys,json
from pathlib import Path
from collections import Counter
if sys.argv[1]=="modify":
    p=Path(sys.argv[2])
    s=p.read_text()
    variant=sys.argv[3]
    if variant in ("fixed-display","both"):
        old='lcd_text(8,215,"BUILD " BUILD_ID,WHT,BLK,1);'
        assert s.count(old)==1
        # Fixed test glyph sequence removes variable font lookup, width and SPI traffic.
        s=s.replace(old,'lcd_text(8,215,"BUILD 868b796a4103",WHT,BLK,1);')
    if variant in ("fixed-hash","both"):
        old='preset_hash(2166136261u,BUILD_ID,sizeof BUILD_ID-1)'
        assert s.count(old)==1
        # Same call and input length, fixed bytes. Do not deploy this intervention.
        s=s.replace(old,'preset_hash(2166136261u,"868b796a4103",sizeof BUILD_ID-1)')
    p.write_text(s)
else:
    p=Path(sys.argv[2])
    r=json.loads((p/"report.json").read_text())
    rows=json.loads((p/"irq-profile-symbols.json").read_text())
    worst=max(rows,key=lambda x:x["ticks"])
    print("BOOT CAUSALITY:",p.name,json.dumps({"irq":r["irq_peak_us"],"cpu0":r["cpu0_irq_percent"],"cpu1":r["cpu1_scheduled_percent"],"pcm":r["output_sha256"],"boot_ms":r.get("boot_ms"),"capture_start_tick":r.get("capture_start_tick"),"misses":worst["misses"],"histogram":dict(Counter(sum(not c for _,_,c in row["misses"]) for row in rows))}),flush=True)
