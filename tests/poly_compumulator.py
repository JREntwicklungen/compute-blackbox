# SPDX-License-Identifier: GPL-3.0-only
"""Load the unpublished six-channel MIDI fixture and time a full chord change."""
import json
from pathlib import Path
import subprocess
import sys
import wave

firmware, folder = map(Path, sys.argv[1:])
folder.mkdir(exist_ok=True, parents=True)
with wave.open(str(folder/"input.wav"),"wb") as w:
    w.setparams((2,2,48000,0,"NONE",""))
    w.writeframes(bytes(4*7200))
events, expected = [], []
for frame, status, key, value in [(1000,0x90,48,80),(2400,0xe0,5,64),(3800,0x80,48,0),
                                  (3800,0x90,60,90),(5500,0x80,60,0)]:
    for i in range(6):
        msg=[status+i,key+i,value]
        events.append(dict(frame=frame,midi=bytes(msg).hex()))
        expected.append(msg)
expected.extend([[0xe0+i,0,64] for i in range(6)])
scenario = folder/"scenario.json"
scenario.write_text(json.dumps({"events":events}))
subprocess.run(["tools/compumulator.sh","run","--mode","strict","--firmware",firmware,
                "--input",folder/"input.wav","--out",folder/"run","--scenario",scenario,
                "--module","build/host/fixtures/midi-poly.llfx","--dma","8"],check=True)
report = json.loads((folder/"run/report.json").read_text())
usb = report["usb"]
assert usb["midi_received"]==expected,usb["midi_received"]
assert report["last_dma_frames"]==8 and not report["late_blocks"] and not report["dma_gap_frames"]
assert not report["overwritten_blocks"] and not report["diagnostics"]
latency = [t-e["frame"] for t,e in zip(usb["midi_frames"],events)]
print("PASS USB MIDI x6 DMA8, latency %.3f..%.3f ms, peak IRQ %.3f us" %
      (min(latency)/48,max(latency)/48,report["irq_peak_us"]))
