# SPDX-License-Identifier: GPL-3.0-only
"""Strict signal latency, fade, profiling, DMA safety and NOR traffic."""

from collections import Counter
import json
from pathlib import Path
import sys

sys.path.insert(0, "tools/compumulator")
import pcm


def measure(path, log=None):
    run = path / "run"
    r = json.loads((run / "report.json").read_bytes())
    assert r["mode"] == "strict" and not r["failure"]
    assert not any(
        r[k] for k in ("late_blocks", "overwritten_blocks", "dma_gap_frames")
    )
    assert not r["usb"]["underruns"] and not r["usb"]["out_lost"]
    assert all(d["reason"] == "masked DMA completions" for d in r["diagnostics"])
    assert r["minimum_slack_us"] > 0
    for name in (
        "runtime_deadline_misses",
        "wet.misses",
        "spl.misses",
        "nam_lane.misses",
        "fm1_cpu1_fault.count",
    ):
        assert not r["after"][name], name
    events = json.loads((path / "scenario.json").read_text())["events"]
    requests = [e["frame"] for e in events if "preset" in e or "scene" in e]
    if path.name == "edits":
        requests = [e["frame"] for e in events if "midi" in e][1::2]
    if path.name == "panel":
        actions = [e for e in events if "expect" not in e]
        requests = [actions[i]["frame"] + actions[i]["duration"] for i in (3, 9, 14)]
    hz = r["ticks_per_second"]
    origin = r["capture_start_tick"]
    gains = {}
    calls = {}
    if log:
        for line in log.read_text().split("COMPUMULATOR ")[-1].splitlines():
            if line.startswith("GAIN "):
                _, tick, g, target, left, _ = line.split()
                if left == "128":
                    gains[int(tick)] = int(target)
            elif line.startswith("CALL "):
                _, _, fn, a, b, _, _ = line.split()
                key = (fn, int(b))
                calls[key] = min(int(a), calls.get(key, int(a)))
    samples = pcm.read(run / "output.wav")
    blocks = []
    masked = 0
    for line in (run / "blocks.jsonl").read_text().splitlines():
        b = json.loads(line)
        b["lost"] = b["masked"] - masked
        masked = b["masked"]
        blocks.append(b)
    ops = Counter()
    for line in (run / "flash.jsonl").read_text().splitlines():
        e = json.loads(line)
        if e["op"] != "read":
            ops[e["op"], e["requested"]] += 1
    print(path, ops)
    print(
        {
            k: round(r[k], 4)
            for k in (
                "cpu0_irq_percent",
                "cpu0_firmware_percent",
                "cpu1_scheduled_percent",
                "irq_peak_us",
                "minimum_slack_us",
                "last_dma_frames",
                "peak_dma_frames",
                "masked_blocks",
            )
        }
    )
    rows = []
    for start, end in zip(requests, requests[1:] + [r["frames"]]):
        if path.name == "panel":
            # Stop at the post-command check, before navigating the next menu.
            end = next(
                e["frame"] for e in events if "expect" in e and e["frame"] > start
            )
        row = [b for b in blocks if start < b["end"] <= end and b["frames"]]
        lost = [b for b in row if b["lost"]]
        result = {
            "frame": start,
            "masked_ms": sum(b["frames"] * b["lost"] for b in lost) / 48,
        }
        if log:

            def within(t):
                return start <= (t - origin) * 48000 / hz < end

            probes = (
                ("direct_execute", "chain_add", "chain_replace", "chain_remove")
                if path.name == "panel"
                else ("llp_load", "editor_action", "hint_flush")
            )
            for fn in (*probes, "fx_profile_sync"):
                result[fn] = (
                    sum(b - a for (f, b), a in calls.items() if f == fn and within(a))
                    * 1000
                    / hz
                )
            down, up = sorted(t for t in gains if within(t))
            assert not gains[down] and gains[up]
            result["mute_ms"] = (up - down) * 1000 / hz
            resume = int((up - origin) * 48000 / hz)
        else:
            resume = start
        if lost:
            resume = next(b["end"] for b in row if b["end"] > lost[-1]["end"])
        if lost or log:
            hit = next(
                (
                    i
                    for i in range(resume, end)
                    if max(abs(x) for x in samples[2 * i : 2 * i + 2]) > 8388
                ),
                None,
            )
            if hit is not None:
                result["signal_ms"] = (hit - start) / 48
        rows.append(result)
        print({k: round(v, 4) for k, v in result.items()})
    return rows


if __name__ == "__main__":
    measure(*map(Path, sys.argv[1:]))
