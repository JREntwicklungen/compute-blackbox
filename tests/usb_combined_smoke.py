# SPDX-License-Identifier: GPL-3.0-only
"""Short strict real-firmware emulator checks, not hardware qualification."""
import json
from pathlib import Path
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[1]
out=Path(sys.argv[1]).resolve()
out.mkdir(parents=True,exist_ok=True)
module=ROOT/"web/modules/pedal-effects-v1/NAM-DUAL.llfx"
for profile in ("m12-unified","m12-modern"):
    fw=subprocess.check_output([sys.executable,ROOT/"tools/build_artifacts.py",ROOT/"build"/profile],text=True).strip()
    for graph,dma,duplex in (("dry",8,False),("nam",8,False),("nam",8,True),("nam",16,True)):
        label=f"{profile}-{graph}-{dma}-{duplex}"
        spec=out/(label+".json")
        names=[module.name] if graph=="nam" else []
        spec.write_text(json.dumps({"dma":dma,"overclock":"off","modules":[str(module)] if names else [],
          "usb_send":0,"usb_return":0,"usb_attach_ms":2200,"tail_frames":12000,
          "require_execution":names,"require_cpu1_jobs":bool(names),
          "events":[{"frame":128,"expect":{"fx_live.enabled":int(bool(names)),"llp_missing":0}}]}))
        dest=out/label
        cmd=[ROOT/"tools/compumulator.sh","run","--mode","strict","--firmware",fw,"--scenario",spec,
             "--out",dest,"--warmup-ms","3200","--usb-rate","48000","--usb-capture"]
        if duplex: cmd.append("--usb-playback")
        subprocess.run(cmd,check=True)
        r=json.loads((dest/"report.json").read_text())
        a,b=r["after"],r["before"]
        assert not r["failure"] and not r["diagnostics"]
        assert r["last_dma_frames"]==r["peak_dma_frames"]==dma
        assert r["minimum_slack_us"]>0
        assert r["usb"]["packets"]>0 and not r["usb"]["underruns"]
        if duplex: assert r["usb"]["out_packets"] and not r["usb"]["out_lost"]
        for k in ("nam_lane.misses","runtime_deadline_misses","usb_audio.capture.underruns",
                  "usb_audio.capture.overruns","usb_audio.playback.underruns","usb_audio.playback.overruns"):
            assert a[k]==b[k],(label,k)
        if names: assert a["nam_lane.jobs"]>b["nam_lane.jobs"]
        print("PASS COMBINED",label,r["usb"]["packets"],r["cpu0_irq_percent"],r["irq_peak_us"],flush=True)
