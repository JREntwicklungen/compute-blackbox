# SPDX-License-Identifier: GPL-3.0-only
"""Experimental stability matrix; failures are evidence, not permission to deploy."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess
from dma_admission_compumulator import MODULES, ROOT
from dma_services_compumulator import check

def run(fw, root, case):
    graph, dma, rate, direction, send = case
    name = f"{graph}-{dma}-{rate}-{direction}-{send}"
    names = [] if graph == "dry" else ["NAM-DUAL.llfx"]
    if graph == "nam-cab":
        names.append("CAB-IR.llfx")
    cap = direction in ("capture", "duplex")
    play = direction in ("playback", "duplex")
    expected = {"send_gated": send, "usb_return": 2 if play else 0,
                "fx_live.enabled": (1 << len(names))-1, "llp_missing": 0}
    spec = {"dma": dma, "modules": [str(MODULES / n) for n in names],
            "usb_send": send, "usb_return": 2 if play else 0,
            "usb_attach_ms": 2200, "tail_frames": 36000,
            "require_execution": names, "require_cpu1_jobs": bool(names),
            "events": [{"frame": 128, "expect": expected}]}
    if graph == "nam-cab":
        spec.update(ir=str(MODULES / "ir/Atlanta.llir"), parameters={"1": {"Long": 0}})
    path = root / (name + ".json")
    path.write_text(json.dumps(spec))
    dest = root / name
    cmd = [ROOT / "tools/compumulator.sh", "run", "--mode", "strict",
           "--firmware", fw, "--scenario", path, "--out", dest,
           "--usb-rate", str(rate), "--warmup-ms", "3200"]
    if cap: cmd.append("--usb-capture")
    if play: cmd.append("--usb-playback")
    proc = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True)
    (root / (name + ".log")).write_text(proc.stdout)
    row = {"case": name, "exit": proc.returncode, "passed": False}
    try:
        r = json.loads((dest / "report.json").read_bytes())
        b, a = r["before"], r["after"]
        keys = ("nam_lane.jobs", "nam_lane.misses", "wet.misses", "spl.misses",
                "spl.drops", "spl.overruns", "usb_audio.capture.underruns",
                "usb_audio.capture.overruns", "usb_audio.playback.underruns",
                "usb_audio.playback.overruns", "runtime_deadline_misses")
        delta = {k:a[k]-b[k] for k in keys if k in a and k in b}
        row.update(usb=r["usb"], slack=r["minimum_slack_us"], irq=r["irq_peak_us"],
                   diagnostics=[d["reason"] for d in r["diagnostics"]],
                   failure=r["failure"], delta=delta,
                   state={k:a.get(k) for k in (*expected,"adaptive_services",
                       "adaptive_reason","adaptive_warning","usb_audio.capture.enabled",
                       "usb_audio.playback.enabled")},
                   cpu1=r["cpu1_scheduled_percent"],
                   cpu1_work=r.get("cpu1_outside_dispatcher_percent"))
        check(r)
        assert not proc.returncode, "simulator failed"
        assert r["last_dma_frames"] == r["peak_dma_frames"] == dma, "DMA changed"
        assert all(a.get(k)==v for k,v in expected.items()), "routing/graph mismatch"
        assert all(delta.get(k,0)==0 for k in keys if k!="nam_lane.jobs"), "XRUN/DSP fault"
        if names: assert delta.get("nam_lane.jobs",0)>0, "no NAM jobs"
        u=r["usb"]
        if cap: assert u["rate"]==rate and u["packets"]>0 and not u["underruns"], "capture failed"
        if play: assert u["out_packets"]>0 and not u["out_lost"], "playback failed"
        row["passed"]=True
    except (AssertionError, KeyError, OSError, ValueError) as e:
        row["error"]=str(e) or "strict assertion failed"
        if not (dest / "report.json").exists(): row["log"]=proc.stdout[-2500:]
    print("USB MATRIX:", json.dumps(row), flush=True)
    return row

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware",type=Path)
    parser.add_argument("out",type=Path)
    args=parser.parse_args()
    root=args.out.resolve()
    root.mkdir(parents=True,exist_ok=True)
    # First pass: both rates and every DMA, plus independent direction controls.
    cases=[]
    for dma in (8,16,32,64):
        cases.append(("nam",dma,48000,"off",0))
        for rate in (44100,48000):
            cases.extend([("dry",dma,rate,"duplex",2),
                          ("nam",dma,rate,"capture",2),
                          ("nam",dma,rate,"playback",0),
                          ("nam",dma,rate,"duplex",2),
                          ("nam-cab",dma,rate,"duplex",2),
                          ("nam-cab",dma,rate,"duplex",3)])
    # Avoid competing for the shared simulator build on first invocation.
    rows=[run(args.firmware.resolve(),root,cases[0])]
    with ThreadPoolExecutor(max_workers=2) as pool:
        rows.extend(pool.map(lambda c:run(args.firmware.resolve(),root,c),cases[1:]))
    (root/"matrix.json").write_text(json.dumps(rows,indent=2))
    print("USB MATRIX SUMMARY:",sum(r["passed"] for r in rows),"/",len(rows),flush=True)
    if not all(r["passed"] for r in rows): raise SystemExit(1)

if __name__=="__main__":
    main()
