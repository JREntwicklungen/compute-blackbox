# SPDX-License-Identifier: GPL-3.0-only
"""Strict DI+WET recording and duplex smoke under real NAM + CAB load."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import wave

from dma_admission_compumulator import MODULES, ROOT
from dma_services_compumulator import check

sys.path.insert(0, str(ROOT / "tools/compumulator"))
from fixture import prepare, lib6_fixture


def run(fw, out, rate, dma, send):
    inputs = out / "inputs"
    inputs.mkdir(parents=True, exist_ok=True)
    out = out / "capture"
    names = ["NAM-DUAL.llfx", "CAB-IR.llfx"]
    modules = [MODULES / name for name in names]
    nor = inputs / "preset.nor"
    nor.write_bytes(lib6_fixture(prepare(
        modules, dma, parameters={"1": {"Long": 0}},
        ir=MODULES / "ir/Atlanta.llir", llp6=True,
        usb_send=send, usb_return=2,
    ), llp6=True))
    spec = inputs / "scenario.json"
    # --nor supplies the preset; no scenario layout overrides.
    spec.write_text(json.dumps({
        "usb_attach_ms": 2200,
        "require_cpu1_jobs": True,
        "require_execution": names,
        "events": [{"frame": 128, "expect": {"send_gated": send,
            "usb_return": 2, "fx_live.enabled": 3, "llp_missing": 0}}],
    }))
    subprocess.run([ROOT / "tools/compumulator.sh", "run", "--mode", "strict",
                    "--firmware", fw, "--nor", nor, "--scenario", spec,
                    "--out", out, "--usb-capture", "--usb-playback",
                    "--usb-rate", str(rate), "--warmup-ms", "3200"], check=True, cwd=ROOT)
    report = json.loads((out / "report.json").read_bytes())
    check(report)
    before, after = report["before"], report["after"]
    assert report["last_dma_frames"] == report["peak_dma_frames"] == dma
    assert after["send_gated"] == send and after["usb_return"] == 2
    assert after["nam_lane.jobs"] > before["nam_lane.jobs"]
    for key in ("nam_lane.misses", "wet.misses", "spl.misses", "spl.drops", "spl.overruns",
                "usb_audio.capture.underruns", "usb_audio.capture.overruns",
                "usb_audio.playback.underruns", "usb_audio.playback.overruns"):
        assert after[key] == before[key], key
    usb = report["usb"]
    assert usb["rate"] == rate and usb["packets"] > 0 and usb["out_packets"] > 0
    assert not usb["out_lost"] and not usb["underruns"]
    with wave.open(str(out / "usb.wav"), "rb") as wav:
        assert (wav.getnchannels(), wav.getsampwidth(), wav.getframerate()) == (2, 2, rate)
        pcm = wav.readframes(wav.getnframes())
        assert len(pcm) >= 4 * rate // 10
        assert any(pcm[0::4]) or any(pcm[1::4]), "silent capture left"
        assert any(pcm[2::4]) or any(pcm[3::4]), "silent capture right"
    print("USB NAM DUPLEX:", json.dumps({
        "send": send, "rate": rate, "dma": dma, "usb": usb,
        "cpu1_scheduled_percent": report["cpu1_scheduled_percent"],
        "cpu1_outside_dispatcher_percent_estimate": report.get("cpu1_outside_dispatcher_percent"),
        "nam_jobs": after["nam_lane.jobs"]-before["nam_lane.jobs"],
        "minimum_slack_us": report["minimum_slack_us"],
        "irq_peak_us": report["irq_peak_us"],
    }), flush=True)
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    for rate in (44100, 48000):
        for dma in (16,):
            for send in (2, 3):
                run(args.firmware.resolve(), args.out.resolve() / f"{rate}-{dma}-{send}",
                    rate, dma, send)
