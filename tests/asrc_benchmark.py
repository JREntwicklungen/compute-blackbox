# SPDX-License-Identifier: GPL-3.0-only
"""Compare the candidate and matched reference with identical USB workloads."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
from dma_admission_compumulator import MODULES, ROOT

def execute(fw, spec, dest):
    cmd=[ROOT/"tools/compumulator.sh","run","--mode","strict","--firmware",fw,
         "--scenario",spec,"--out",dest,"--usb-capture","--usb-playback",
         "--usb-rate","48000","--warmup-ms","3200"]
    p=subprocess.run(cmd,cwd=ROOT,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
    (dest.parent/(dest.name+".log")).write_text(p.stdout)
    path=dest/"report.json"
    if not path.exists(): return {"exit":p.returncode,"log":p.stdout[-2000:]}
    r=json.loads(path.read_bytes())
    # Sampling is an estimate; total CPU instructions include all work.
    result={k:r.get(k) for k in ("instructions","cpu0_firmware_percent",
        "cpu0_irq_percent","cpu1_scheduled_percent","irq_peak_us","minimum_slack_us",
        "output_sha256","last_dma_frames","late_blocks","dma_gap_frames","usb","failure")}
    result["exit"]=p.returncode
    result["diagnostics"]=[d["reason"] for d in r["diagnostics"]]
    result["asrc_samples"]=[{x["function"]:x["sampled_us"] for x in core
        if any(s in x["function"] for s in ("filter_stereo","usb_prepare","usb_filter_block","usb_pump_asrc","usb_render_batch"))}
        for core in r["profile"]]
    result["usb_pcm_sha256"]=hashlib.sha256((dest/"usb.wav").read_bytes()).hexdigest() if (dest/"usb.wav").exists() else None
    return result

def main():
    p=argparse.ArgumentParser()
    p.add_argument("reference",type=Path)
    p.add_argument("out",type=Path)
    a=p.parse_args()
    out=a.out.resolve();out.mkdir(parents=True,exist_ok=True)
    ref=a.reference.resolve()
    objdump=Path(os.environ["JIELI_TOOLCHAIN"])/"common/bin/objdump"
    rows=[]
    for profile in ("m12-unified","m12-modern"):
        folder=out/profile;folder.mkdir()
        images={}
        for tag,root in (("base",ref),("head",ROOT)):
            d=root/"build"/profile
            images[tag]=next(d.glob("*.fwsc"))
            for opt,ext in (("-d","asm"),("-t","symbols"),("-h","sections")):
                data=subprocess.check_output([objdump,opt,d/"compute.elf"])
                (folder/(tag+"."+ext)).write_bytes(data)
        for graph in ("dry","nam"):
            spec=folder/(graph+".json")
            names=[] if graph=="dry" else ["NAM-DUAL.llfx"]
            spec.write_text(json.dumps({"dma":16,"usb_attach_ms":2200,
                "modules":[str(MODULES/n) for n in names],"require_execution":names,
                "tail_frames":36000}))
            result={tag:execute(fw,spec,folder/(graph+"-"+tag)) for tag,fw in images.items()}
            row={"profile":profile,"graph":graph,**result}
            rows.append(row)
            print("ASRC BENCHMARK:",json.dumps(row),flush=True)
    (out/"comparison.json").write_text(json.dumps(rows,indent=2))
    if any(row[tag]["exit"] for row in rows for tag in ("base","head")): raise SystemExit(1)
if __name__=="__main__": main()
