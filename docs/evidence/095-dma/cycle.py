# SPDX-License-Identifier: GPL-3.0-only
"""Each invocation of replay.py starts a new process. Pass only the NOR across boots."""

import hashlib
import json
from pathlib import Path
import subprocess
import sys
from measure import measure

root, out = map(Path, sys.argv[1:3])
profile = sys.argv[3] if len(sys.argv) > 3 else "unified"
reverse = sys.argv[4:] == ["reverse"]
observed = (root / ("machine" if profile == "unified" else "machine-modern")).exists()
out.mkdir(parents=True, exist_ok=True)


def replay(name, nor=None):
    dest = out / name
    log = out / (name + ".log")
    cmd = [
        sys.executable,
        "docs/evidence/087-switching/replay.py",
        root,
        profile,
        dest,
        "--order",
        ("qpq" if nor else "pq") if reverse else "pqp",
        "--first",
        "6000",
        "--spacing",
        "12000",
        "--tail",
        "2000",
        "--trace-flash",
        "--save-flash",
    ]
    if nor:
        cmd += ["--flash-in", nor, "--boot-slot", "1" if reverse else "2"]
    with log.open("w") as f:
        p = subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT)
    r = json.loads((dest / "run/report.json").read_text())
    assert p.returncode == 1 and log.read_text().splitlines()[-1].startswith(
        "{'last_dma_frames'"
    )
    assert [d["reason"] for d in r["diagnostics"]] == ["masked DMA completions"]
    assert (
        r["peak_dma_frames"] == r["last_dma_frames"] == 8 and r["minimum_slack_us"] > 0
    )
    if nor:
        assert (
            r["provenance"]["physical_input_sha256"]
            == hashlib.sha256(nor.read_bytes()).hexdigest()
        )
    rows = measure(dest, log if observed else None)
    if name == "restart" and programs("cold"):
        assert 0 < rows[0]["signal_ms"] < 20
    return r["masked_blocks"]


def programs(name):
    trace = out / name / "run/flash.jsonl"
    return [
        e["address"]
        for e in map(json.loads, trace.read_text().splitlines())
        if e["op"] == "program" and e["requested"] == 256
    ]


cold = replay("cold")
image = out / "cold/run/physical.nor"
restart = replay("restart", image)
assert not programs("restart")
if programs("cold"):
    (a,) = programs("cold")
    flash = bytearray(image.read_bytes())
    assert not a % 4096 and flash[a : a + 4] == b"DMC1"
    flash[a : a + 4096] = b"\xff" * 4096
    erased = out / "no-cache.nor"
    erased.write_bytes(flash)
    assert restart * 5 < min(cold, replay("wiped", erased))
else:
    (fw,) = (root / "build" / ("m12-" + profile)).glob("*.fwsc")
    assert "0.9.4" in fw.name and restart > 500
