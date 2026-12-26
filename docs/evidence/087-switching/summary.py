# SPDX-License-Identifier: GPL-3.0-only
"""Summarize collected observations. Keep absent signals out of quantiles."""

from pathlib import Path
import math
import csv
import json
import statistics
import sys
import hashlib

here = Path(__file__).resolve().parent


def read(name):
    with (here / (name + ".csv")).open() as f:
        return list(csv.DictReader(f))


def write(name, rows):
    with (here / (name + ".csv")).open("w") as f:
        writer = csv.DictWriter(f, rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


def summarize():
    switches = read("switches")
    results = []
    for stage, profile, case in sorted(
        set((r["stage"], r["profile"], r["case"]) for r in switches)
    ):
        rows = [
            r
            for r in switches
            if (r["stage"], r["profile"], r["case"]) == (stage, profile, case)
        ]
        groups = {"all": rows}
        if case == "walk":
            groups = {"first": rows[:39], "return": rows[39:]}
        elif case in ("drive-repeat", "rapid", "cycle"):
            groups = {"cold": rows[:1], "warm": rows[1:]}
            if case == "cycle":
                groups.update(qp=rows[1::2], pq=rows[2::2])
        elif case not in ("self", "common-repeat"):
            groups = {r["index"]: [r] for r in rows}
        for name, group in groups.items():
            item = dict(
                stage=stage, profile=profile, case=case, group=name, n=len(group)
            )
            for field in (
                "signal_ms",
                "gap_ms",
                "masked_ms",
                "resume_ms",
                "full_ms",
                "profile_ms",
                "load_ms",
                "peak_us",
            ):
                v = sorted(float(r[field]) for r in group if r[field])
                item[field + "_n"] = len(v)
                for key, val in zip(
                    ("median", "p95", "p99", "max"),
                    (
                        [
                            statistics.median(v),
                            v[math.ceil(0.95 * len(v)) - 1],
                            v[math.ceil(0.99 * len(v)) - 1],
                            max(v),
                        ]
                        if v
                        else [""] * 4
                    ),
                ):
                    item[field + "_" + key] = round(val, 4) if v else ""
            for k in ("full", "hit", "image_reads", "image_bytes", "validations"):
                item[k] = sum(int(r[k]) for r in group) if group[0][k] else ""
            results.append(item)
    write("statistics", results)
    pairs = []
    for case, group in [
        ("self", "all"),
        ("common-repeat", "all"),
        ("light", "1"),
        ("light", "2"),
        ("light", "3"),
        ("light", "5"),
        ("rapid", "warm"),
        ("drive-repeat", "cold"),
        ("drive-repeat", "warm"),
        ("common", "2"),
        ("common", "4"),
        ("common", "6"),
        ("parallel", "1"),
        ("rig", "1"),
        ("rig", "2"),
        ("rig", "3"),
        ("cold", "1"),
        ("cold", "2"),
        ("qq", "1"),
        ("pq", "1"),
        ("qp", "1"),
        ("cycle", "pq"),
        ("cycle", "qp"),
        ("cycle", "warm"),
        ("walk", "first"),
        ("walk", "return"),
        ("pq-v4", "1"),
        ("qp-v4", "1"),
        ("full", "1"),
        ("panel", "1"),
    ]:
        item = dict(case=case, group=group)
        for stage in ("base", "candidate"):
            (r,) = [
                r
                for r in results
                if (r["stage"], r["profile"], r["case"], r["group"])
                == (stage, "unified", case, group)
            ]
            item["n"] = r["n"]
            for k in (
                "signal_ms_median",
                "signal_ms_p95",
                "signal_ms_p99",
                "signal_ms_max",
                "gap_ms_median",
                "masked_ms_median",
                "full_ms_median",
                "profile_ms_median",
                "full",
                "hit",
            ):
                item[stage + "_" + k] = r[k]
        pairs.append(item)
    write("comparison", pairs)


def policy():
    rows = []
    for name, pattern in (
        ("walk", list(range(40)) * 2),
        ("hot", sum((list(range(10)) + [10 + i] for i in range(70)), [])),
        ("overflow", list(range(65)) * 2),
    ):
        for size in (8, 32, 40, 64):
            for algo in ("FIFO", "LRU"):
                cache = []
                misses = 0
                for key in pattern:
                    if key in cache:
                        if algo == "LRU":
                            cache.remove(key)
                            cache.append(key)
                    else:
                        misses += 1
                        if len(cache) == size:
                            cache.pop(0)
                        cache.append(key)
                rows.append(
                    dict(
                        workload=name,
                        algorithm=algo,
                        capacity=size,
                        hint_bytes=12 * size,
                        requests=len(pattern),
                        misses=misses,
                        hits=len(pattern) - misses,
                    )
                )
    write("policy", rows)


def audit(root):
    packages = []
    for stage in ("base", "h32", "h64", "once", "candidate"):
        for file in sorted((root / stage / "build").glob("m12-*/manifest.json")):
            m = json.loads(file.read_bytes())
            (pack,) = m["packages"]
            assert (
                pack["sha256"]
                == hashlib.sha256((file.parent / pack["file"]).read_bytes()).hexdigest()
            )
            packages.append(
                dict(
                    stage=stage,
                    profile=pack["profile"],
                    build=m["build"],
                    version=m["version"],
                    size=pack["size"],
                    sha256=pack["sha256"],
                )
            )
    write("packages", packages)
    stock = []
    for stage, source in (("base", "reference"), ("candidate", "stock-candidate")):
        for report in sorted((root / source).glob("*/run/report.json")):
            r = json.loads(report.read_bytes())
            assert not r["failure"] and r["mode"] == "strict"
            profile, case = report.parents[1].name.split("-")
            stock.append(
                dict(
                    stage=stage,
                    profile=profile,
                    case=case,
                    dma=r["last_dma_frames"],
                    peak_us=round(r["irq_peak_us"], 5),
                    slack_us=round(r["minimum_slack_us"], 5),
                    cpu0=r["cpu0_irq_percent"],
                    cpu1=r["cpu1_scheduled_percent"],
                    masked=r["masked_blocks"],
                    gaps=r["dma_gap_frames"],
                    late=r["late_blocks"],
                    overwritten=r["overwritten_blocks"],
                    diagnostics=" | ".join(x["reason"] for x in r["diagnostics"]),
                    pcm=r["output_sha256"],
                )
            )
    assert len(stock) == 28
    write("stock", stock)


def ci(folder):
    rows = []
    for name, profile in (
        ("memory-limits", ""),
        ("timing-limits", "m12-unified"),
        ("m12-modern/timing-limits", "m12-modern"),
    ):
        report = json.loads((folder / (name + ".json")).read_bytes())
        for row in report["measurements"]:
            rows.append(
                dict(
                    component=row.get("component", profile),
                    **{
                        k: row[k]
                        for k in (
                            "metric",
                            "base",
                            "head",
                            "increase",
                            "limit",
                            "passed",
                        )
                    }
                )
            )
    write("ci", rows)


if __name__ == "__main__":
    summarize()
    policy()
    if len(sys.argv) > 1:
        audit(Path(sys.argv[1]))
    if len(sys.argv) > 2:
        ci(Path(sys.argv[2]))
