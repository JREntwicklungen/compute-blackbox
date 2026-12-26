# SPDX-License-Identifier: GPL-3.0-only
"""Standalone Russian report. Source CSV files are authoritative."""

import csv
import json
from pathlib import Path

here = Path(__file__).resolve().parent


def read(name):
    with (here / (name + ".csv")).open() as f:
        return list(csv.DictReader(f))


data = {
    t: read(t)
    for t in (
        "comparison",
        "runs",
        "stock",
        "parity",
        "statistics",
        "tails",
        "policy",
        "packages",
    )
}
data["switches"] = [
    r for r in read("switches") if r["stage"] in ("base", "candidate", "once", "h64")
]
data["profiles"] = [
    r
    for r in read("profiles")
    if r["stage"] == "candidate"
    and r["profile"] == "unified"
    and r["case"] in ("pq", "qp", "pitch", "model", "common", "drive", "rig")
]
data["waves"] = json.loads((here / "waves.json").read_text())
data["ci"] = [r for r in read("ci") if r["passed"] == "False"]
for stage in ("base", "candidate"):
    events = [r for r in data["switches"] if r["stage"] == stage]
    assert len(events) == 344
    edges = [r for r in read("edges") if r["stage"] == stage]
    assert len(edges) == 338 and all(r["muted_peak"] == "0" for r in edges)
    assert all(
        r["opens"] == "1" for r in events if r["case"] not in ("scene", "panel", "full")
    )
    assert not any(
        int(r[k])
        for r in data["runs"]
        if r["stage"] == stage
        for k in (
            "late",
            "overwritten",
            "misses",
            "wet_misses",
            "nam_misses",
            "spl_misses",
        )
    )
assert len(data["ci"]) == 9
assert len(data["parity"]) == 8 and all(
    r["age_base"] == r["age_candidate"] and r["base"] == r["candidate"]
    for r in data["parity"]
)
# Emit tabular data once by field to keep the offline page small.
for name, rows in data.items():
    if name != "waves":
        data[name] = [list(rows[0]), *[list(r.values()) for r in rows]]
payload = json.dumps(data, ensure_ascii=False, separators=(",", ":")).replace(
    "<", "\\u003c"
)
(here / "report.html").write_text(
    (here / "report.in.html").read_text().replace("/*DATA*/", payload)
)
