# SPDX-License-Identifier: GPL-3.0-only
"""Run the packaged RAW INPUT against a matched FWSC/ELF and strict stereo reference."""
import json
from pathlib import Path
import random
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/compumulator"))
import pcm
from llfx_fixtures import pedal_fixture

fw, out = (Path(arg).resolve() for arg in sys.argv[1:])
out.mkdir(parents=True, exist_ok=True)
rng = random.Random(37)
# Exact integer gains at the model's Master setting. Independent L and R.
pcm.wav(out/"di.wav", [16*rng.randint(-40000, 40000) for _ in range(24000)])


def render(name, modules, params, dma=8, **options):
    files = [pedal_fixture(m) for m in modules]
    spec = dict(modules=list(map(str, files)), require_execution=[p.name for p in files],
                parameters=params, dma=dma, overclock="off", **options)
    scenario = out/(name+".json")
    scenario.write_text(json.dumps(spec))
    dest = out/name
    subprocess.run([ROOT/"tools/compumulator.sh", "run", "--mode", "strict", "--firmware", fw,
                    "--input", out/"di.wav", "--scenario", scenario, "--out", dest], check=True)
    report = json.loads((dest/"report.json").read_text())
    assert report["peak_dma_frames"] == report["last_dma_frames"] == 8
    assert report["minimum_slack_us"] > 0 and not report["diagnostics"]
    assert not any(report[k] for k in ("late_blocks", "overwritten_blocks", "masked_blocks", "dma_gap_frames"))
    return pcm.read(str(dest/"output.wav"))


raw, drive, amp = "raw-input", "BLUES-DRIVER-v4", "PLATFORM-v1"
ref = render("thru", [raw], {"0": {"RAW INPUT": 0}})
assert list(ref[32:]) == [x//4 for x in pcm.read(str(out/"di.wav"))[:-32]]
assert not any(render("null", [raw], {"0": {"POLARITY": 1}}, dma="minimal", expect_silence=True))
assert list(render("sum", [raw], {})) == [2*x for x in ref]
# Invert only the raw left channel and pass the thru right channel.
split = render("pan", [raw], {"0": {"RAW PAN": 0, "THRU PAN": 100, "POLARITY": 1}})
assert list(split[::2]) == [-x for x in ref[::2]] and split[1::2] == ref[1::2]
# Static 7 + live 5. Switch off oversampling and then bypass the drive.
dry = render("serial", [drive, amp, raw], {"1": {"OVERSAMPLE": 1}, "2": {"THRU": 0}},
             mappings=[[21, 1, 11], [22, 0, 8]], events=[
                 dict(frame=3000, cc=21, value=0), dict(frame=7000, cc=22, value=0),
                 dict(frame=9000, expect={"fx_live.enabled": 6, "slot1.latency_frames": 0})])
for start, stop, delay in [(500, 2800, 12), (5000, 6800, 7), (9500, 11500, 0)]:
    assert dry[start*2:stop*2] == ref[(start-delay)*2:(stop-delay)*2], delay
merged = render("parallel", [drive, amp, raw], {"1": {"OVERSAMPLE": 1}, "2": {"THRU": 0}},
                parallel=[0, 1, 2, 50])
assert merged[1000:] == ref[986:-14]
print("PASS stereo sum, phase null, dynamic latency, bypass and parallel merge")
