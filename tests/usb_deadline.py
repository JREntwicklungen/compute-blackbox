# SPDX-License-Identifier: GPL-3.0-only
"""Strict EP4 duplex regression across 1.33 and 2.67 ms ALNK periods."""

import argparse
import json
from pathlib import Path
import subprocess
import tempfile
import wave


ROOT = Path(__file__).resolve().parents[1]
NAM = ROOT / "web/modules/pedal-effects-v1/NAM-DUAL.llfx"
FRAMES = 12000


def run(firmware, directory, dma):
    out = directory / f"dma{dma}"
    scenario = out.with_suffix(".json")
    scenario.write_text(json.dumps({
        "dma": dma, "modules": [str(NAM)], "usb_attach_ms": 2200,
        "require_execution": [NAM.name], "require_cpu1_jobs": True,
        # Default DI probe has a sustained pluck after its initial impulse.
        "pcm": [{"start": 1200, "end": FRAMES, "window": 1200, "min_rms": 64}],
    }))
    result = subprocess.run([
        ROOT / "tools/compumulator.sh", "run", "--firmware", firmware,
        "--mode", "strict", "--mhz", "360", "--scenario", scenario, "--out", out,
        "--warmup-ms", "4200", "--usb-rate", "48000", "--usb-capture", "--usb-playback",
    ])
    r = json.loads((out / "report.json").read_bytes())
    before, after, usb = r["before"], r["after"], r["usb"]
    jobs = after["nam_lane.jobs"] - before["nam_lane.jobs"]
    errors = {key: after[key] - before[key] for key in (
        "runtime_deadline_misses", "fm1_cpu1_fault.count", "fm1_cpu1_mb.rejected",
        "nam_lane.misses", "usb_audio.capture.underruns", "usb_audio.capture.overruns",
        "usb_audio.playback.underruns", "usb_audio.playback.overruns",
        *(f"dma{i}.faults" for i in range(8)),
    ) if after[key] != before[key]}
    print(f"DMA{dma} NAM jobs {jobs}, IN {usb['packets']}, OUT {usb['out_packets']}, "
          f"empty IN {usb['underruns']}, lost OUT {usb['out_lost']}, faults {errors}", flush=True)
    assert not result.returncode and not r["failure"] and not r["diagnostics"], (
        r["failure"], [d["reason"] for d in r["diagnostics"]])
    assert r["mode"] == "strict" and r["capture_clock_mhz"] == r["clock_mhz"] == 360
    assert r["last_dma_frames"] == r["peak_dma_frames"] == dma and r["frames"] == FRAMES
    assert r["minimum_slack_us"] > 0 and not errors
    assert not any(r[k] for k in ("late_blocks", "masked_blocks", "overwritten_blocks", "dma_gap_frames"))
    for state in (before, after):
        assert state["fx_live.enabled"] == 1 and not state["llp_missing"]
        for stream in ("usb_audio.capture", "usb_audio.playback"):
            assert state[stream + ".enabled"] and state[stream + ".rate"] == 48000
    # Capture completes on a whole bank, covering 12032 frames in either mode.
    assert jobs * 8 == r["blocks"] * dma == ((FRAMES + dma - 1) // dma) * dma
    assert usb["rate"] == 48000 and not usb["underruns"] and not usb["out_lost"]
    assert usb["packets"] == usb["out_packets"] and usb["packets"] in (250, 251)
    with wave.open(str(out / "usb.wav"), "rb") as capture:
        assert capture.getparams()[:4] == (2, 2, 48000, 48 * usb["packets"])
        capture.setpos(1200)
        for start in range(1200, FRAMES, 1200):
            assert any(capture.readframes(1200)), ("silent USB capture", start)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profile", type=Path, help="build/m12-unified or build/m12-modern")
    profile = parser.parse_args().profile.resolve()
    package, = json.loads((profile / "manifest.json").read_bytes())["packages"]
    directory = Path(tempfile.mkdtemp(prefix="usb-deadline-", dir=ROOT / "build"))
    for dma in (64, 128):
        run(profile / package["file"], directory, dma)


if __name__ == "__main__":
    main()
