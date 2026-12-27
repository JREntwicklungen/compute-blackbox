# SPDX-License-Identifier: GPL-3.0-only
"""Collect strict traces. Never count masked/stopped blocks as completed DSP."""

import csv
from collections import defaultdict
import hashlib
import json
from pathlib import Path
import statistics
import gzip
import sys
import wave

here = Path(__file__).resolve().parent
root = Path(sys.argv[1])
names = {
    m["id"]: (Path("web/modules") / m["file"])
    .read_bytes()[40:60]
    .split(b"\0")[0]
    .decode()
    for m in json.loads(Path("web/modules/catalog.json").read_bytes())["modules"]
}
tables = defaultdict(list)
waves = {}
modes = {6: 8, 5: 16, 4: 32, 3: 64, 7: 128}


def save():
    for table, rows in tables.items():
        with (here / (table + ".csv")).open("w", newline="") as f:
            w = csv.DictWriter(f, fieldnames=rows[0], lineterminator="\n")
            w.writeheader()
            w.writerows(rows)
    f = here / "phases.csv"
    f.with_suffix(".csv.gz").write_bytes(gzip.compress(f.read_bytes(), mtime=0))
    f.unlink()
    (here / "waves.json").write_text(json.dumps(waves, separators=(",", ":")) + "\n")


def audio(path):
    with wave.open(str(path / "run/output.wav")) as w:
        assert (w.getframerate(), w.getnchannels(), w.getsampwidth()) == (48000, 2, 3)
        data = w.readframes(w.getnframes())
    return data, [
        int.from_bytes(data[i : i + 3], "little", signed=True)
        for i in range(0, len(data), 3)
    ]


def trace(path, origin):
    calls = {}
    gain = {}
    for line in path.with_suffix(".log").read_text().splitlines():
        if line.startswith("CALL "):
            _, depth, label, a, b, arg, result = line.split()
            if int(a) < origin:
                continue
            # A preemption at the first instruction may re-enter the same PC.
            # Non-recursive targets, shared return for duplicate observer events.
            item = (int(a), int(b), label, int(arg), int(result))
            key = label, int(b)
            if key not in calls or item[0] < calls[key][0]:
                calls[key] = item
        if line.startswith("GAIN "):
            _, tick, g, t, left, raw = line.split()
            if int(tick) >= origin:
                gain[int(tick)] = (int(g), int(t), int(left), int(raw == "true"))
    events = sorted(calls.values(), key=lambda x: (x[0], -x[1]))
    return events, [(k, *v) for k, v in sorted(gain.items())]


def phases(items, meta, freq):
    stack = []
    by = defaultdict(lambda: [0, 0, 0, 0])
    spans = []
    module = ""
    sums = defaultdict(int)
    for a, b, name, arg, result in items:
        while stack and stack[-1][0] <= a:
            stack.pop()
        assert not stack or b <= stack[-1][0], (meta, name, stack)
        if name == "llp_module_entry":
            module = names[arg]
        context = next(
            (x for x in reversed(stack) if x[1] in ("llp_stage", "llp_preflight")), None
        )
        owner = module if context else ""
        if name in ("llp_restore_controls", "fx_profile_sync"):
            owner = names[arg]
        label = name
        if name == "fx_time_call":
            label += str(arg)
        if name == "fx_room":
            label += "_state" if arg else "_image"
        if name == "ota_fread":
            sums["reads"] += 1
            sums["bytes"] += arg
            if context:
                sums["image_reads"] += 1
                sums["image_bytes"] += arg
        if name == "fx_profile_sync":
            spans.append((a, b, owner, defaultdict(list)))
        if name == "fx_time_call":
            assert spans and a >= spans[-1][0] and b <= spans[-1][1] and arg in (8, 16)
            spans[-1][3][arg].append((result, b - a))
        key = (owner, label)
        values = by[key]
        values[0] += 1
        values[1] += b - a
        values[2] += b - a
        if name in ("ota_fread", "memset", "memcpy", "memcmp"):
            values[3] += arg
        if stack:
            by[stack[-1][2]][2] -= b - a
        stack.append((b, name, key))
        sums[name] += b - a
        if name == "fx_validate":
            sums["validations"] += 1
        if name in (
            "llp_load",
            "llp_stage",
            "llp_recall_cold",
            "llp_cold_cursor",
            "llp_preflight",
            "park_audio",
            "llp_displace",
            "llp_cache",
            "store_file",
            "fx_profile_sync",
            "llp_write_cursor",
            "plan_graph_for",
            "measure_route",
            "start_audio",
            "preset_clock_set",
            "master_ramp",
            "llp_restore_controls",
        ):
            if meta["case"] in ("pq", "qp", "qq", "cold", "common", "clock", "dma"):
                tables["sequence"].append(
                    dict(
                        **meta,
                        name=name,
                        module=owner,
                        start_us=round((a - items[0][0]) / freq, 3),
                        end_us=round((b - items[0][0]) / freq, 3),
                    )
                )
    for (mod, label), (n, t, own, size) in by.items():
        assert own >= 0
        tables["phases"].append(
            dict(
                **meta,
                module=mod,
                function=label,
                calls=n,
                inclusive_us=round(t / freq, 3),
                self_us=round(own / freq, 3),
                bytes=size,
            )
        )
    for a, b, mod, groups in spans:
        n8, n16 = map(lambda k: len(groups[k]), (8, 16))
        assert (n8, n16) in ((0, 0), (1024, 512), (1536, 768), (16, 0)), (
            meta,
            mod,
            n8,
            n16,
        )
        kind = {
            (0, 0): "hit",
            (1024, 512): "full",
            (1536, 768): "pitch",
            (16, 0): "NAM",
        }[n8, n16]
        sums[kind] += 1
        data = dict(**meta, module=mod, path=kind, ms=round((b - a) / freq / 1000, 4))
        for size in (8, 16):
            samples = groups[size]
            peaks = [p for p, t in samples]
            data[f"calls{size}"] = len(samples)
            data[f"call_us{size}"] = round(sum(t for p, t in samples) / freq, 3)
            for k in (2048, 4096, 8192, 12288):
                data[f"peak{size}_{k}"] = max(peaks[: k // size], default=0)
            data[f"first_max_frame{size}"] = (
                size * (peaks.index(max(peaks)) + 1) if peaks else 0
            )
        tables["profiles"].append(data)
    return sums


def analyze(stage, path, label):
    report = json.loads((path / "run/report.json").read_bytes())
    spec = json.loads((path / "scenario.json").read_bytes())
    assert report["mode"] == "strict" and not report["failure"]
    profile = "modern" if "modern" in label else "unified"
    case = label.replace("modern-", "").replace("-modern", "")
    md = dict(stage=stage, profile=profile, case=case)
    (fw,) = (root / stage / "build" / ("m12-" + profile)).glob("*.fwsc")
    assert (
        hashlib.sha256(fw.read_bytes()).hexdigest()
        == report["provenance"]["firmware_sha256"]
    )
    checks = [e for e in report["events"] if "check" in e["event"]]
    for e in checks:
        assert all(e["state"][k] == v for k, v in e["event"]["check"].items()), (
            path,
            e["frame"],
        )
    origin = report["capture_start_tick"]
    freq = report["ticks_per_second"] / 1e6
    ticks = freq * 1000
    calls, gains = trace(path, origin)
    requests = [e["frame"] for e in spec["events"] if "preset" in e or "scene" in e]
    if case == "panel":
        requests = [62210]
    loads = [x for x in calls if x[2] == "llp_load"]
    if calls and case != "scene":
        assert len(loads) == len(requests), (path, len(loads), len(requests))
    blocks = []
    last = 0
    for line in (path / "run/blocks.jsonl").read_text().splitlines():
        row = json.loads(line)
        row["lost"] = row["masked"] - last
        last = row["masked"]
        blocks.append(row)
    data, pcm = audio(path)
    usb = report["usb"]
    pre, post = report["before"], report["after"]
    tables["runs"].append(
        dict(
            **md,
            commands=len(requests),
            frames=report["frames"],
            irq_peak_us=round(report["irq_peak_us"], 4),
            slack_us=round(report["minimum_slack_us"], 4),
            cpu0=round(report["cpu0_irq_percent"], 5),
            cpu1=round(report["cpu1_scheduled_percent"], 5),
            dma_start=modes[pre["active_mode"]],
            dma_end=report["last_dma_frames"],
            masked=last,
            gaps=report["dma_gap_frames"],
            late=report["late_blocks"],
            overwritten=report["overwritten_blocks"],
            misses=post["runtime_deadline_misses"] - pre["runtime_deadline_misses"],
            wet_misses=post["wet.misses"] - pre["wet.misses"],
            nam_misses=post["nam_lane.misses"] - pre["nam_lane.misses"],
            spl_misses=post["spl.misses"] - pre["spl.misses"],
            probes=post["dma_admission.attempts"] - pre["dma_admission.attempts"],
            usb_out=usb["out_lost"],
            usb_in=usb["underruns"],
            out_packets=usb["out_packets"],
            in_packets=usb["packets"],
            diagnostics=" | ".join(x["reason"] for x in report["diagnostics"]),
            pcm=report["output_sha256"],
        )
    )
    for z, req in enumerate(requests):
        meta = dict(**md, index=z + 1)
        end = requests[z + 1] if z + 1 < len(requests) else len(data) // 6
        current = [b for b in blocks if req < b["end"] <= end and b["frames"]]
        lost = [b for b in current if b["lost"]]
        skipped = sum(b["frames"] * b["lost"] for b in lost)
        first = next(
            (b["end"] for b in current if lost and b["end"] > lost[-1]["end"]), None
        )
        last = lost[0]["end"] - lost[0]["frames"] if lost else req
        resume = first or req
        audible = lambda j: max(abs(pcm[2 * j]), abs(pcm[2 * j + 1])) > 8388
        before = next(
            (j for j in range(last - 1, max(-1, req - 2400), -1) if audible(j)), None
        )
        hit = next((j for j in range(resume, end) if audible(j)), None)
        mute = [b for b in current if not b["amp"]]
        if mute:
            before = next(
                (
                    j
                    for j in range(
                        mute[0]["end"] - mute[0]["frames"] - 1, req - 2400, -1
                    )
                    if audible(j)
                ),
                None,
            )
            hit = next((j for j in range(mute[-1]["end"], end) if audible(j)), None)
        if case in ("scene", "multi", "tail", "cut", "wet", "busy", "room") or not (
            mute or lost
        ):
            hit = None
        irqs = [
            b
            for b in current
            if b["end"] > resume and b["previous_irq_ticks"] and not b["lost"]
        ]

        def offset(f):
            return round((f - req) / 48, 3) if f is not None else ""

        def ms(t):
            return round((t - origin) / ticks - req / 48, 3) if t else ""

        items = []
        if loads:
            a, b, _, _, _ = loads[z]
            items = [q for q in calls if a <= q[0] and q[1] <= b]
        sums = phases(items, meta, freq)
        envelope = [v for v in gains if req <= (v[0] - origin) * 48 / ticks < end]
        down = [v for v in envelope if v[3] == 128 and v[2] == 0 and v[1]]
        up = [v for v in envelope if v[3] == 128 and v[2] > 0 and not v[1]]
        zero = next(
            (v for v in envelope if down and v[0] > down[0][0] and v[1] == v[2] == 0),
            None,
        )
        full = next(
            (v for v in envelope if up and v[0] > up[-1][0] and v[1] == v[2] > 0), None
        )
        state = next((e["state"] for e in checks if req < e["frame"] < end), {})

        def dur(x, y):
            return round((y[0] - x[0]) / ticks, 3) if x and y else ""

        def cost(name):
            return round(sums[name] / ticks, 4) if items else ""

        # First dispatch after start_audio. The cold path can resume twice.
        starts = [x[0] for x in items if x[2] == "start_audio"]
        dispatched = [v for v in envelope if starts and v[0] >= starts[0]]
        opened = [v for v in envelope if up and v[0] >= up[-1][0]]
        graph = next((v for v in dispatched if not v[4]), None)
        if state.get("fx_live.enabled") and up:
            assert all(not v[4] or not v[1] for v in opened), (
                meta,
                "unexpected raw output",
            )
        if items and case != "busy":
            assert len(up) == 1 and full and down and zero, (meta, "ramp")
        stats = dict(
            **meta,
            request=req,
            accepted_ms=ms(items[0][0]) if items else "",
            transfer_ms=ms(dispatched[0][0]) if dispatched else "",
            first_graph_ms=ms(graph[0]) if graph else "",
            raw_after=sum(v[4] and v[1] != 0 for v in opened) if opened else "",
            fade_start_ms=ms(down[0][0]) if down else "",
            fade_ms=dur(down[0] if down else None, zero),
            zero_gain_ms=dur(zero, up[-1] if up else None),
            masked_ms=round(skipped / 48, 3),
            hardware_mute_ms=round(sum(b["frames"] for b in mute) / 48, 3),
            resume_ms=offset(first),
            signal_ms=offset(hit),
            gap_ms=round((hit - before - 1) / 48, 3) if hit and before else "",
            gain_start_ms=ms(up[-1][0]) if up else "",
            full_ms=ms(full[0]) if full else "",
            rise_ms=dur(up[-1] if up else None, full),
            opens=len(up) if gains else "",
            raw_live=sum(v[4] and v[1] != 0 for v in envelope) if gains else "",
            dma="/".join(map(str, dict.fromkeys(b["frames"] for b in current))),
            irq_first_us=round(irqs[0]["previous_irq_ticks"] / freq, 3) if irqs else "",
            peak_us=round(
                max((b["previous_irq_ticks"] for b in irqs), default=0) / freq, 3
            ),
            slack_us=round(
                min((b["previous_irq_slack_ticks"] for b in irqs), default=0) / freq, 3
            ),
            load_ms=cost("llp_load"),
            park_ms=cost("park_audio"),
            stage_ms=cost("llp_stage"),
            profile_ms=cost("fx_profile_sync"),
            validate_ms=cost("fx_validate"),
            cold_ms=cost("llp_recall_cold"),
            clock=state.get("clock_domain", ""),
            active=state.get("llp_active", ""),
            usb_out=usb["out_lost"] if len(requests) == 1 else "",
            usb_in=usb["underruns"] if len(requests) == 1 else "",
        )
        for key in (
            "reads",
            "bytes",
            "image_reads",
            "image_bytes",
            "validations",
            "full",
            "pitch",
            "NAM",
            "hit",
        ):
            stats[key] = sums[key] if items else ""
        tables["switches"].append(stats)
        if envelope and down and up:
            # PCM24, both channels. Distinguish a transition at digital silence
            # from a steep edge inside a distorted or impulsive signal.
            lo, hi = round(ms(down[0][0]) * 48) + req, round(ms(up[-1][0]) * 48) + req

            def metrics(a, b):
                a = max(1, a)
                block = pcm[2 * a : 2 * b]
                if not block:
                    return (0, 0, 0)
                return (
                    max(map(abs, block)),
                    max(abs(pcm[j] - pcm[j - 2]) for j in range(2 * a, 2 * b)),
                    round(max(abs(statistics.fmean(block[c::2])) for c in (0, 1)), 2),
                )

            edge = dict(**meta)
            for part, a, b in (
                ("before", lo - 192, lo),
                ("fade", lo, lo + 144),
                ("muted", lo + 160, hi - 16),
                ("open", hi, hi + 160),
                ("after", hi + 160, min(end, hi + 352)),
            ):
                for key, val in zip(("peak", "step", "dc"), metrics(a, b)):
                    edge[f"{part}_{key}"] = val
            tables["edges"].append(edge)
        if case in ("tail", "cut", "multi", "scene", "busy", "wet", "cold", "room"):
            segment = pcm[2 * (req + 3000) : 2 * (end - 512)]
            tables["tails"].append(
                dict(
                    **meta,
                    active=state["llp_active"],
                    sync=state["sync_tails.ringing"],
                    wet_owner=state["wet.owner"],
                    wet_active=state["wet.active"],
                    recovery=state.get("recall_diagnostic.recovery", ""),
                    post_peak=max(map(abs, segment), default=0),
                    nonzero=sum(v != 0 for v in segment),
                    last_nonzero=max(
                        (i // 2 for i, x in enumerate(segment) if x), default=-1
                    ),
                )
            )
        if (
            stage in ("base", "candidate")
            and profile == "unified"
            and case
            in (
                "qq",
                "pq",
                "qp",
                "drive",
                "common",
                "cold",
                "light-clip",
                "light-low",
                "tail",
                "scene",
                "busy",
                "dma",
                "clock",
                "parallel",
            )
        ):
            if z in (0, 1, 2):
                start = req - 192
                step = 8 if case not in ("tail", "scene") else 48
                stop = min(
                    end,
                    req
                    + (32000 if step == 48 else 6600 if case in ("pq", "qp") else 2400),
                )
                vals = pcm[2 * start : 2 * stop : 2]
                waves[f"{stage}/{case}/{z+1}"] = {
                    "step": step,
                    "pcm": [
                        [min(vals[i : i + step]), max(vals[i : i + step])]
                        for i in range(0, len(vals), step)
                    ],
                    "master": [
                        [ms(v[0]), round(v[1] / 4194304, 4)]
                        for v in envelope
                        if v[3] or not v[1]
                    ],
                }


for stage in ("base", "h32", "h64", "once", "candidate"):
    for path in sorted((root / stage).glob("*/run/report.json")):
        path = path.parents[1]
        # A local rerun may be retained alongside its superseded trace.
        if (
            stage == "base"
            and path.name in ("busy", "pitch")
            and (
                path.parent / ("busy-reject" if path.name == "busy" else "pitch-wide")
            ).exists()
        ):
            continue
        label = {"busy-reject": "busy", "pitch-wide": "pitch"}.get(path.name, path.name)
        analyze(stage, path, label)

for r in tables["runs"]:
    if r["case"] in ("pq", "qp", "pq-usb") and r["stage"] in ("base", "candidate"):
        source = "reference" if r["stage"] == "base" else "stock-candidate"
        case = "usb" if r["case"] == "pq-usb" else r["case"]
        ref = json.loads(
            (
                root / source / (r["profile"] + "-" + case) / "run/report.json"
            ).read_bytes()
        )
        assert (
            r["pcm"] == ref["output_sha256"] and r["masked"] == ref["masked_blocks"]
        ), r
        tables["observer"].append(
            dict(
                stage=r["stage"],
                profile=r["profile"],
                case=r["case"],
                pcm=r["pcm"],
                masked=r["masked"],
            )
        )
save()
