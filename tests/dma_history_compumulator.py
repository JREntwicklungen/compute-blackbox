# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the actual ADD path with stale SRAM and a veto on the exact graph."""
import argparse
import json
import math
from pathlib import Path
import struct
import subprocess
import wave

from dma_admission_compumulator import MODULES, ROOT, RATE, command, status
from midi_compumulator import service_frame


def editor(frame, op, index, payload=b""):
    body = struct.pack("<BIH", op, frame, index) + payload
    return dict(frame=frame, midi=service_frame(0x48, list(body)).hex())


def simulate(fw, out, spec, frames, mhz):
    out.parent.mkdir(parents=True, exist_ok=True)
    source, scenario = out.with_suffix(".wav"), out.with_suffix(".json")
    with wave.open(str(source), "wb") as stream:
        stream.setparams((1, 2, RATE, 0, "NONE", ""))
        period = [round(4500 * math.sin(2 * math.pi * i / 240)) for i in range(240)]
        stream.writeframes(struct.pack("<240h", *period) * (frames // 240))
    scenario.write_text(json.dumps(spec))
    subprocess.run([ROOT/"tools/compumulator.sh", "run", "--mode", "strict", "--mhz", str(mhz),
                    "--firmware", fw.resolve(), "--input", source.resolve(),
                    "--scenario", scenario.resolve(), "--out", out.resolve()], check=True)
    r = json.loads((out/"report.json").read_bytes())
    assert not r["failure"] and not r["diagnostics"]
    assert not r["late_blocks"] and not r["overwritten_blocks"] and not r["after"]["wet.misses"]
    return r


def history(fw, work, effect, mhz, baseline=False, prefix=()):
    files = [*prefix, effect]
    slot = len(prefix)
    spec = dict(dma="minimal", modules=list(map(str, files)), stale_dma_history=True,
                events=[dict(frame=1000, dma_veto=0xf8), command(2200, 10, slot),
                        dict(frame=5500, expect={"fx_live.enabled": (1 << slot) - 1}),
                        command(6800, 7, slot, effect)],
                allow_dma_gap_frames=500, transitions=[dict(start=2000, end=31000, allow=["masked", "amp"])])
    out = work / ("veto-" + str(slot) + "-" + effect.stem)
    r = simulate(fw, out, spec, 34800, mhz)
    before, after = r["before"], r["after"]
    assert before["timings.last_used"] == (165 if baseline else 0)
    assert before["fx_live.enabled"] == (2 << slot) - 1
    assert r["events"][0]["state"]["observing.probe_failed"] == 0xf8
    assert list(map(status, r["usb"]["midi_received"])) == [0, 6 if baseline else 0]
    assert after["dma_admission.attempts"] == before["dma_admission.attempts"] + int(not baseline)
    assert r["last_dma_frames"] == 8
    if baseline:
        assert after["fx_live.enabled"] == (1 << slot) - 1
        # Both release pairs use the same XIP origin in firmware/app.ld.
        pc = after["adaptive_reason"] - 0x02000120
        text = (fw.parent / "text.bin").read_bytes()
        assert 0 <= pc < len(text) and text[pc:].startswith(b"No compatible DMA\0")
        return
    assert after["fx_live.enabled"] == before["fx_live.enabled"]
    assert after[f"slot{slot}.crc"] == before[f"slot{slot}.crc"]
    assert after["dma_admission.result"] == 7 and after["dma_admission.selected"] == 8
    assert after["dma_admission.blocks"] >= 6144 // 8
    assert 0 < after["dma_admission.peak"] <= after["dma_admission.interval"] * .90
    assert after["observing.qualified"] == 1 << 6
    for field in ("fault_mask", "budget", "probe_failed"):
        assert after["observing." + field] == 0xb8
    if before["wet.submitted"]:
        assert after["wet.submitted"] > before["wet.submitted"]
    blocks = list(map(json.loads, (out/"blocks.jsonl").read_text().splitlines()))
    muted = [b for b in blocks if not b["amp"] and b["end"] >= 6800]
    assert muted and blocks[-1]["amp"] and all(b["frames"] == 8 for b in muted)
    duration = muted[-1]["end"] - muted[0]["end"] + 8
    print(effect.stem, "muted ms", round(1000 * duration / RATE, 2), "probe frames",
          12000 + after["dma_admission.blocks"] * 8)


def new_and_add(fw, work, effect, mhz, cycles):
    # Read a real ED_STATE revision, then replay on the same initial NOR.
    spec = dict(dma="minimal", modules=[str(MODULES/"computressor.llfx")],
                library_modules=[str(effect)], events=[editor(1200, 35, 0)])
    probe = simulate(fw, work/"revision", spec, 4800, mhz)
    msg, = probe["usb"]["midi_received"]
    wire = sum(x << (7*i) for i, x in enumerate(msg[1:-1])).to_bytes(256, "little")
    assert wire[6] == 35 and wire[13] == 0
    events = [editor(1200, 38, 24, wire[14:18]), dict(frame=6500, expect={"fx_live.enabled": 0})]
    windows = [dict(start=1200, end=6400, allow=["masked", "amp"])]
    for i in range(cycles):
        frame = 7200 + 9600*i
        events.extend([command(frame, 7, 0, effect), dict(frame=frame+4200, expect={"fx_live.enabled": 1}),
                       command(frame+4800, 10, 0), dict(frame=frame+8800, expect={"fx_live.enabled": 0})])
        windows.extend(dict(start=t, end=t+3900, allow=["masked", "amp"]) for t in (frame, frame+4800))
    spec.update(events=events, allow_dma_gap_frames=500, transitions=windows)
    r = simulate(fw, work/"new-add", spec, 9600 * (cycles+1), mhz)
    assert list(map(status, r["usb"]["midi_received"])) == [0] * (1+2*cycles)
    assert r["last_dma_frames"] == 8 and r["after"]["dma_admission.attempts"] == 0
    print("PASS NEW and", cycles, "ADD/REMOVE cycles")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--module", type=Path, default=MODULES/"HARD-GATE.llfx")
    parser.add_argument("--mhz", type=int, choices=[360,396], default=360)
    parser.add_argument("--baseline", action="store_true")
    parser.add_argument("--cycles", type=int, default=1)
    args = parser.parse_args()
    history(args.firmware, args.output, args.module.resolve(), args.mhz, args.baseline)
    if not args.baseline:
        new_and_add(args.firmware, args.output, args.module.resolve(), args.mhz, args.cycles)
        history(args.firmware, args.output, args.module.resolve(), args.mhz, prefix=[MODULES/"computressor.llfx"])
