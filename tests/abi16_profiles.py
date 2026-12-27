# SPDX-License-Identifier: GPL-3.0-only
"""Internal port tests on native PI32 binaries. Never add to the effect catalog."""
import json
from pathlib import Path
import subprocess
import sys

out = Path("build/host/abi16")
out.mkdir(parents=True, exist_ok=True)
fixtures = Path("tests/fixtures")
effects = Path("modules/pedal-effects")


def build(name, manifest, source):
    spec = json.loads(manifest.read_text())
    spec.update(abi_minor=6, snapshot_bytes=64)
    dest = out / (name+".json")
    if manifest.with_suffix(".ui.json").exists():
        dest.with_suffix(".ui.json").write_bytes(manifest.with_suffix(".ui.json").read_bytes())
    if "split" in spec:
        split = spec["split"]
        tail = manifest.parent / split["tail"]
        if name == "spl2":
            (out/"probe.h").write_bytes((source.parent/"probe.h").read_bytes())
            for path, ref in [(source, "ctx"), (tail, "job")]:
                body = path.read_text().replace(ref+"->parameters[", "llfx_parameter_data("+ref+"->parameters)[")
                (out/path.name).write_text(body)
            source = out/source.name
        else:
            split["tail"] = str(tail.resolve())
    if name in ("aux", "raw"):
        body = source.read_text().replace('#include "dsp.h"', '#include "' + str((effects/"dsp.h").resolve()) + '"')
        body = body.replace("p[", "llfx_parameter_data(p)[").replace("llfx_bits(p,", "llfx_bits(llfx_parameter_data(p),")
        source = dest.with_suffix(".c")
        source.write_text(body)
    dest.write_text(json.dumps(spec))
    subprocess.run([sys.executable, "sdk/llfx/build.py", dest, source, dest.with_suffix(".llfx")], check=True)


for kind in ("source", "sink", "wet", "split"):
    manifest = out/("midi-"+kind+".json")
    subprocess.run([sys.executable, fixtures/"midi/manifest.py", kind, manifest], check=True)
    build("midi-"+kind, manifest, fixtures/"midi/probe.c")
build("raw", fixtures/"raw-input/module.json", fixtures/"raw-input/probe.c")
build("spl2", fixtures/"spl2/module.json", fixtures/"spl2/head.c")
build("aux", effects/"usbmaschine.json", effects/"usbmaschine.c")
build("fft", effects/"spektralmaschine.json", effects/"spektralmaschine.c")
build("sequence", effects/"pitschmaschine/module.json", effects/"pitschmaschine/pitschmaschine.c")

# Optional native FWSC verifies the compact input and output ports in series.
if len(sys.argv) > 1:
    import tempfile
    import wave
    messages = "903c64 904060 803c00 804000 b03634 a03e28 d022 e00040 f27f02 f07d0102f7".split()
    with wave.open(str(out/"input.wav"), "wb") as w:
        w.setparams((2, 2, 48000, 0, "NONE", ""))
        w.writeframes(bytes(4*7200))
    scenario = out/"serial.json"
    scenario.write_text(json.dumps({
        "events": [dict(frame=1000+i*500, midi=m) for i, m in enumerate(messages)],
        "require_execution": ["midi-sink.llfx", "midi-source.llfx"],
    }))
    with tempfile.TemporaryDirectory(dir=out) as directory:
        subprocess.run(["tools/compumulator.sh", "run", "--mode", "strict", "--firmware", sys.argv[1],
                        "--module", out/"midi-sink.llfx", "--module", out/"midi-source.llfx",
                        "--scenario", scenario, "--input", out/"input.wav", "--out", directory,
                        "--dma", "8"], check=True)
        report = json.loads((Path(directory)/"report.json").read_bytes())
    assert [bytes(m).hex() for m in report["usb"]["midi_received"]] == messages
    assert report["last_dma_frames"] == 8 and not report["diagnostics"]
    print("PASS ABI 1.6 USB MIDI through two compact LLFX ports, including SysEx")
