"""WAH in the running M12 firmware. Usage: python tests/wah_strict.py FWSC LLFX."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import wave


def key(pedal):
    # Stable CC at offset zero. Verify the firmware's actual admitted snapshot.
    values = bytes([pedal, 150, 0, 50, 0, 150, 0, 0, 0, 100, 1, 1, 4, 0, 0, 0])
    h = 2166136261
    for word in (*struct.unpack("<4I", values), 120):
        h = ((h ^ word) * 16777619) & 0xffffffff
    return h


def audio(dma, case):
    with wave.open(str(root/f"{dma}-{case}"/"output.wav")) as w:
        assert (w.getnchannels(), w.getsampwidth()) == (2, 3)
        return w.readframes(w.getnframes())


def run(dma, case, controls):
    modules = [package] if controls is not None else []
    if case == "chain":
        lib = Path("web/modules/pedal-effects-v1")
        modules = [lib/"HARD-GATE.llfx", package, lib/"tommy-od.llfx", lib/"XTC-AMP.llfx"]
    spec = dict(dma=dma, modules=[str(p.resolve()) for p in modules],
                require_execution=[p.name for p in modules])
    if modules:
        spec["parameters"] = {str(modules.index(package)): controls}
    if case == "expression":
        spec.update(mappings=[[11, 0, 0, "stable"]], events=[
            dict(frame=256, expect={"slot0.budget_key": key(0)}),
            dict(frame=1000, cc=11, value=127),
            dict(frame=4000, expect={"slot0.budget_key": key(100)}),
            dict(frame=6000, cc=11, value=0),
            dict(frame=9800, expect={"slot0.budget_key": key(0)})])
    if case.startswith("foot"):
        spec.update(tail_frames=14000, events=[
            dict(frame=1000, button="up", action="hold", duration=6000),
            dict(frame=4200, expect={"slot0.held": 1, "slot0.press_up": 1}),
            dict(frame=10000, expect={"slot0.held": 0, "slot0.press_up": 1}),
            dict(frame=12000, button="up", action="hold", duration=6000),
            dict(frame=21600, expect={"slot0.held": 0, "slot0.press_up": 2})])
    dest = root/f"{dma}-{case}"
    script = dest.with_suffix(".json")
    script.write_text(json.dumps(spec))
    subprocess.run(["tools/compumulator.sh", "run", "--firmware", firmware, "--mode", "strict",
                    "--mhz", "360", "--scenario", script, "--out", dest], check=True)
    r = json.loads((dest/"report.json").read_text())
    print(dest, {k: r[k] for k in ("cpu0_irq_percent", "irq_peak_us", "minimum_slack_us",
                                   "impulse_latency_frames", "ram", "peak_pcm24")}, flush=True)
    assert not r["failure"] and not r["diagnostics"]
    assert r["after"]["fx_live.enabled"] == (1 << len(modules))-1
    assert r["clock_mhz"] == r["capture_clock_mhz"] == 360
    assert r["last_dma_frames"] == r["peak_dma_frames"] == 8
    assert r["minimum_slack_us"] > 0 and r["peak_pcm24"] > 0
    assert not any(r[k] for k in ("late_blocks", "overwritten_blocks", "dma_gap_frames"))
    if case.startswith("foot"):
        pcm = audio(dma, case)
        for start, end, active in ((0, 900, case=="foot-on"), (3000, 6000, case=="foot-off"),
                                   (9400, 11800, False)):
            ref = audio(dma, "default" if active else "empty")
            assert pcm[6*start:6*end] == ref[6*start:6*end]
    return r


if __name__ == "__main__":
    firmware, package = map(Path, sys.argv[1:])
    root = Path(tempfile.mkdtemp(dir="build", prefix="wah-"))
    mod = {"MODEL": 2, "ENV": 200, "LFO DEPTH": 100, "LFO TYPE": 4,
           "SYNC": 1, "DIVISION": 12, "DRY MIX": 25}
    hashes = {}
    for dma in ("minimal", 8):
        empty = run(dma, "empty", None)
        for case, params in [("default", {}), ("manual", {"ENV": 100, "PEDAL": 50}),
                             ("mod", mod), ("chain", mod), ("expression", {}),
                             ("foot-on", {}), ("foot-off", {"FOOT LATCH": 0})]:
            r = run(dma, case, params)
            if case != "chain":
                assert r["impulse_latency_frames"] == empty["impulse_latency_frames"] is not None
            if dma == "minimal":
                assert r["output_sha256"] not in hashes.values()
                hashes[case] = r["output_sha256"]
            else:
                assert hashes[case] == r["output_sha256"]
