# SPDX-License-Identifier: GPL-3.0-only
"""Strict EP4 duplex regression for DMA64/128 or the full USB matrix."""

import argparse
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import wave

from dma_admission_compumulator import command


ROOT = Path(__file__).resolve().parents[1]
NAM = ROOT / "web/modules/pedal-effects-v1/NAM-DUAL.llfx"
FRAMES = 12000


def check_stats(out, dma):
    # Exercise read-to-clear EP0 / EP1 handoff while the host exchanges
    # packets on EP4. Drive the same read-only page as web/usb-audio.js.
    replies = json.loads((out / "report.json").read_bytes())["usb"]["midi_received"]
    assert len(replies) == 2
    snapshots = []
    for frame, msg in zip((1344, 9216), replies):
        raw = sum(v << (7*i) for i, v in enumerate(msg[1:-1])).to_bytes(256, "little")
        assert raw[6:14] == bytes([13, frame // 100, 2, 3, 4, 2, 0, 0])
        s = struct.unpack_from("<33I", raw, 14)
        assert s[:3] == (2, dma, 24) and s[9] and s[15]
        for offset in (17, 25):
            assert s[offset+1:offset+3] == (3, 48000)
            assert s[offset+4] <= 512 and s[offset+5] <= 256
        snapshots.append(s)
    a, b = snapshots
    ms = ((b[3] - a[3]) & 0xffffffff) / (b[2] * 1000)
    assert 150 < ms < 180 and b[6] > a[6] and b[8] > a[8]
    assert all(a[k] == b[k] for k in (5, 7, 10, 11, 12, 13, 20, 23, 24, 28, 31, 32))
    assert all(abs((b[k] - a[k]) - ms) < 2 for k in (17, 25))
    print(f"DMA{dma} MIDI stats over {ms:.2f} ms, IRQ9 peak {b[9]/b[2]:.2f} us", flush=True)


def run(firmware, directory, dma, rate=48000, nam=True, matrix=False, diagnostics=False):
    out = directory / (f"dma{dma}-nam{int(nam)}-{rate}" if matrix else f"dma{dma}")
    scenario = out.with_suffix(".json")
    spec = {"dma": dma, "modules": [], "usb_attach_ms": 2200}
    if nam:
        spec.update(modules=[str(NAM)], require_execution=[NAM.name], require_cpu1_jobs=True)
    if matrix:
        spec.update(overclock="off", usb_send=0, usb_return=0)
    else:
        # Default DI probe has a sustained pluck after its initial impulse.
        spec["pcm"] = [{"start": 1200, "end": FRAMES, "window": 1200, "min_rms": 64}]
    if diagnostics:
        spec["events"] = [command(frame, 13, 2) for frame in (1344, 9216)]
    scenario.write_text(json.dumps(spec))
    result = subprocess.run([
        ROOT / "tools/compumulator.sh", "run", "--firmware", firmware,
        "--mode", "strict", "--mhz", "360", "--scenario", scenario, "--out", out,
        "--warmup-ms", "4200", "--usb-rate", str(rate), "--usb-capture", "--usb-playback",
    ])
    check(out, dma, rate, nam, result.returncode)
    if diagnostics:
        check_stats(out, dma)


def check(out, dma, rate, nam, returncode):
    r = json.loads((out / "report.json").read_bytes())
    before, after, usb = r["before"], r["after"], r["usb"]
    jobs = after["nam_lane.jobs"] - before["nam_lane.jobs"]
    errors = {key: after[key] - before[key] for key in (
        "runtime_deadline_misses", "fm1_cpu1_fault.count", "fm1_cpu1_mb.rejected",
        "nam_lane.misses", "usb_audio.capture.underruns", "usb_audio.capture.overruns",
        "usb_audio.playback.underruns", "usb_audio.playback.overruns",
        *(f"dma{i}.faults" for i in range(8)),
    ) if after[key] != before[key]}
    print(f"DMA{dma} {rate} Hz NAM jobs {jobs}, IN {usb['packets']}, OUT {usb['out_packets']}, "
          f"empty IN {usb['underruns']}, lost OUT {usb['out_lost']}, faults {errors}, "
          f"analog output_sha256={r['output_sha256']}", flush=True)
    assert not returncode and not r["failure"] and not r["diagnostics"], (
        r["failure"], [d["reason"] for d in r["diagnostics"]])
    assert r["mode"] == "strict" and r["capture_clock_mhz"] == r["clock_mhz"] == 360
    assert r["last_dma_frames"] == r["peak_dma_frames"] == dma and r["frames"] == FRAMES
    assert r["minimum_slack_us"] > 0 and not errors
    assert not any(r[k] for k in ("late_blocks", "masked_blocks", "overwritten_blocks", "dma_gap_frames"))
    for state in (before, after):
        assert state["fx_live.enabled"] == int(nam) and not state["llp_missing"]
        for stream in ("usb_audio.capture", "usb_audio.playback"):
            assert state[stream + ".enabled"] and state[stream + ".rate"] == rate
    # Capture completes on a whole bank, covering 12032 frames for DMA64/128.
    frames = r["blocks"] * dma
    assert frames == ((FRAMES + dma - 1) // dma) * dma
    assert jobs * 8 == (frames if nam else 0)
    assert usb["rate"] == rate and not usb["underruns"] and not usb["out_lost"]
    assert usb["packets"] == usb["out_packets"] and usb["packets"] in (250, 251)
    with wave.open(str(out / "usb.wav"), "rb") as capture:
        assert capture.getparams()[:3] == (2, 2, rate)
        # A partial 10 ms cadence at 44.1 kHz can round in either direction.
        total = rate * usb["packets"]
        assert total // 1000 <= capture.getnframes() <= (total + 999) // 1000
        if not nam:
            left = [v for v, in struct.iter_unpack("<h2x", capture.readframes(620))]
            peak = max(range(len(left)), key=lambda i: abs(left[i]))
            assert left[peak], "missing USB impulse"
            # The input impulse is at frame 64 on the 48 kHz audio clock.
            latency = peak * 1000 / rate - 64 / 48
            print(f"DMA{dma} {rate} Hz no NAM USB impulse latency {latency:.3f} ms", flush=True)
        for start in range(1200, FRAMES, 1200):
            first = start * rate // 48000
            capture.setpos(first)
            assert any(capture.readframes((start + 1200) * rate // 48000 - first)), (
                "silent USB capture", first)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profile", type=Path, help="build/m12-unified or build/m12-modern")
    options = parser.add_mutually_exclusive_group()
    options.add_argument("--diagnostics", action="store_true", help="read two MIDI snapshots during duplex")
    options.add_argument("--matrix", action="store_true",
                        help="test DMA8/16/32/64/128 at 44.1 and 48 kHz with and without NAM")
    args = parser.parse_args()
    profile = args.profile.resolve()
    package, = json.loads((profile / "manifest.json").read_bytes())["packages"]
    directory = Path(tempfile.mkdtemp(prefix="usb-deadline-", dir=ROOT / "build"))
    firmware = profile / package["file"]
    if args.matrix:
        for dma in (8, 16, 32, 64, 128):
            for nam in (False, True):
                for rate in (44100, 48000):
                    run(firmware, directory, dma, rate, nam, matrix=True)
    else:
        for dma in (64, 128):
            run(firmware, directory, dma, diagnostics=args.diagnostics)


if __name__ == "__main__":
    main()
