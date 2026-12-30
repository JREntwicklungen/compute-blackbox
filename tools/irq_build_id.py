#!/usr/bin/env python3
"""Diagnostic-only build ID override in a disposable worktree."""
import sys,json,re,hashlib
from pathlib import Path
from collections import Counter

if sys.argv[1]=="override":
    p=Path(sys.argv[2])
    identity=sys.argv[3]
    assert re.fullmatch(r"[a-f0-9]{12}",identity)
    s=p.read_text()
    marker='cat > "$b/build_id.h" <<EOF'
    assert s.count(marker)==1
    p.write_text(s.replace(marker, 'build_id='+identity+'\n'+marker))
else:
    root=Path(sys.argv[2])
    results={}
    for name in ("sweep-old","committed-new","committed-old","sweep-new"):
        p=root/name
        r=json.loads((p/"report.json").read_text())
        rows=json.loads((p/"irq-profile-symbols.json").read_text())
        worst=max(rows,key=lambda x:x["ticks"])
        hashes={k:hashlib.sha256((p/k).read_bytes()).hexdigest() for k in ("text.bin","ram_text.bin","data.bin")}
        results[name]={"id":(p/"build_id.h").read_text().splitlines()[0],
                       "irq":r["irq_peak_us"],"cpu0":r["cpu0_irq_percent"],"cpu1":r["cpu1_scheduled_percent"],
                       "pcm":r["output_sha256"],"sections":hashes,
                       "worst_misses":[{"address":hex(a),"set":(a>>6)&127,"function":fn,"cpu1":c} for (_,a,c),fn in zip(worst["misses"],worst["miss_functions"])],
                       "miss_histogram":dict(Counter(sum(not c for _,_,c in row["misses"]) for row in rows))}
        print("IDENTITY:",name,json.dumps(results[name]),flush=True)
    for a,b in (("sweep-old","committed-old"),("sweep-new","committed-new"),("sweep-old","sweep-new"),("committed-old","committed-new")):
        print("PAIR:",a,b,json.dumps({k:results[a][k]==results[b][k] for k in ("sections","irq","pcm")}),flush=True)
    (root/"summary.json").write_text(json.dumps(results,indent=2))
    assert len({r["pcm"] for r in results.values()})==1
