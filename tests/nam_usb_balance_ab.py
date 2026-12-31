# SPDX-License-Identifier: GPL-3.0-only
"""Compare original unlock and USB-aware NAM balancing, never waive strict faults."""
import argparse
import json
from pathlib import Path
import subprocess
import wave
import math
import struct
from nam import ROOT

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("baseline",type=Path)
    p.add_argument("candidate",type=Path)
    p.add_argument("out",type=Path)
    a=p.parse_args()
    root=a.out.resolve()
    root.mkdir(parents=True,exist_ok=True)
    source=root/"di.wav"
    with wave.open(str(source),"wb") as w:
        w.setparams((2,2,48000,0,"NONE",""))
        w.writeframes(b"".join(struct.pack("<hh",int(4500*math.sin(2*math.pi*137*i/48000)),
            int(1700*math.sin(2*math.pi*277*i/48000))) for i in range(48000))*2)
    module=ROOT/"web/modules/pedal-effects-v1/NAM-DUAL.llfx"
    rows=[]
    bad=False
    for dma in (8,16):
        for rate in (44100,48000):
            for direction in ("capture","duplex"):
                name=f"{dma}-{rate}-{direction}"
                spec=root/(name+".json")
                spec.write_text(json.dumps({"dma":dma,"overclock":"off","modules":[str(module)],
                    "usb_send":0,"usb_return":0,"usb_attach_ms":2200,
                    "require_execution":[module.name],"require_cpu1_jobs":True,
                    "events":[{"frame":128,"expect":{"fx_live.enabled":1,"llp_missing":0}}]}))
                pair=[]
                for label,fw in (("baseline",a.baseline),("candidate",a.candidate)):
                    out=root/(name+"-"+label)
                    cmd=[ROOT/"tools/compumulator.sh","run","--mode","strict","--firmware",fw.resolve(),
                         "--input",source,"--scenario",spec,"--out",out,"--warmup-ms","3200",
                         "--usb-rate",str(rate),"--usb-capture"]
                    if direction=="duplex": cmd.append("--usb-playback")
                    proc=subprocess.run(cmd,text=True,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
                    (root/(name+"-"+label+".log")).write_text(proc.stdout)
                    row={"case":name,"image":label,"exit":proc.returncode,"pass":False}
                    try:
                        r=json.loads((out/"report.json").read_text())
                        b,c=r["before"],r["after"]
                        delta={k:c[k]-b[k] for k in ("nam_lane.misses","nam_lane.jobs",
                            "usb_audio.capture.underruns","usb_audio.capture.overruns",
                            "usb_audio.playback.underruns","usb_audio.playback.overruns",
                            "runtime_deadline_misses") if k in b and k in c}
                        row.update(cpu0=r["cpu0_irq_percent"],cpu1=r.get("cpu1_outside_dispatcher_percent"),
                            irq=r["irq_peak_us"],slack=r["minimum_slack_us"],usb=r["usb"],delta=delta,
                            split=c.get("nam_lane.split"),failure=r["failure"],output=r["output_sha256"])
                        assert not proc.returncode and not r["failure"] and not r["diagnostics"]
                        assert r["last_dma_frames"]==r["peak_dma_frames"]==dma
                        assert delta.get("nam_lane.jobs",0)>0
                        assert not any(v for k,v in delta.items() if k!="nam_lane.jobs")
                        assert r["minimum_slack_us"]>0
                        assert r["usb"]["packets"]>0 and not r["usb"]["underruns"]
                        if direction=="duplex": assert r["usb"]["out_packets"] and not r["usb"]["out_lost"]
                        row["pass"]=True
                    except (AssertionError,KeyError,OSError,ValueError) as e:
                        row["error"]=str(e) or "strict assertion failed"
                    rows.append(row); pair.append(row)
                    print("NAM USB BALANCE:",json.dumps(row),flush=True)
                old,new=pair
                if old["pass"] and new["pass"]:
                    print("NAM USB DELTA:",json.dumps({"case":name,
                        "cpu0_pp":new["cpu0"]-old["cpu0"],"irq_us":new["irq"]-old["irq"],
                        "pcm_exact":new["output"]==old["output"]}),flush=True)
                    # Compare independently of the USB transport phase. Physical
                    # output must be exact for this static deterministic chain.
                    if new["output"]!=old["output"]: bad=True
                if not new["pass"]: bad=True
    (root/"summary.json").write_text(json.dumps(rows,indent=2))
    if bad: raise SystemExit(1)
if __name__=="__main__": main()
