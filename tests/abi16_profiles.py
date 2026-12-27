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
