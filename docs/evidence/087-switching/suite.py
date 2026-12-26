# SPDX-License-Identifier: GPL-3.0-only
"""Replay from a clean scratch path with pinned historical build inputs."""

from pathlib import Path
import hashlib
import json
import os
import subprocess
import sys

here = Path(__file__).resolve().parent
root = Path(sys.argv[1]).resolve()
py = sys.executable
revs = dict(
    base="bcbc9d000844",
    h32="bcbc9d000844",
    h64="dc5174b83589",
    once="ad702da9ffe1",
    candidate="d3ae06b6b235",
)
historical = here.parent / "086-lib6"


def build(stage):
    folder = root / stage
    subprocess.run(
        ["git", "worktree", "add", "--detach", folder, revs[stage]], check=True
    )
    if stage == "h32":
        p = folder / "firmware/core/m5_runtime.h"
        src = p.read_text()
        assert "static Hint hints[8];" in src
        src = src.replace(
            "    static Hint hints[8];",
            """    enum { HINT_COUNT =
#if COMPUTE_LIB6
        32
#else
        8
#endif
     };
    static Hint hints[HINT_COUNT];""",
        )
        p.write_text(
            src.replace(
                "active_mode<0 && i<8;", "active_mode<0 && i<HINT_COUNT;"
            ).replace("hints[cursor++ & 7]", "hints[cursor++ % HINT_COUNT]")
        )
    for profile in (
        ["unified", "modern"] if stage in ("base", "candidate") else ["unified"]
    ):
        subprocess.run(
            ["sh", "tools/build.sh", "m12-" + profile], cwd=folder, check=True
        )
        subprocess.run(
            [
                py,
                here / "observe.py",
                folder / "build" / ("m12-" + profile),
                folder / ("machine" if profile == "unified" else "machine-modern"),
            ],
            check=True,
        )
    return folder


def run(folder, case, cmd):
    print(folder.name, case, flush=True)
    log = folder / (case + ".log")
    with log.open("w") as f:
        r = subprocess.run([py, *cmd], stdout=f, stderr=subprocess.STDOUT)
    assert r.returncode in (0, 1) and "Traceback" not in log.read_text(), log
    report = json.loads((folder / case / "run/report.json").read_bytes())
    assert not report["failure"] and (r.returncode == 0 or report["diagnostics"]), log


def replay(folder, profile, order, case, *opts):
    run(
        folder,
        case,
        [here / "replay.py", folder, profile, folder / case, "--order", order, *opts],
    )


def matrix(folder, profile, labels):
    for name in labels.split():
        name += "-modern" if profile == "modern" else ""
        run(folder, name, [here / "matrix.py", folder, profile, name])


if __name__ == "__main__":
    for key, expected in [
        ("Q", "ca80f6051478a6400392637ee0a3fd44e7f3c55770bd963751fc4f61b6d0fbcd"),
        ("P", "514c351cd78f8f3ee15e702c54f02c99bfd379d68d46dfd0989ef411bdc1c4a2"),
    ]:
        p = Path(os.environ[key]).resolve()
        assert hashlib.sha256(p.read_bytes()).hexdigest() == expected, key
        os.environ[key] = str(p)
    root.mkdir(exist_ok=True)
    for stage in revs:
        f = build(stage)
        if stage in ("h32", "h64"):
            matrix(f, "unified", "walk")
            if stage == "h32":
                continue
        for seq in ("pq", "qp", "qq", "pqpqp"):
            replay(f, "unified", seq, seq)
        if stage in ("once", "h64"):
            continue
        for seq in ("pq", "qp", "qq", "pqpqp"):
            replay(f, "modern", seq, "modern-" + seq)
        replay(
            f,
            "unified",
            "pqpqpqpqpqpqpqpqpqpqp",
            "cycle",
            "--spacing",
            "12000",
            "--tail",
            "3000",
        )
        for seq in ("pq", "qp", "qq"):
            for mode in ("in", "out", "usb", "v4"):
                if mode == "v4" and seq == "qq":
                    continue
                replay(f, "unified", seq, seq + "-" + mode, "--" + mode)
        for key in ("panel", "full"):
            (fw,) = (f / "build/m12-unified").glob("*.fwsc")
            flags = ["--first", "62210"] if key == "panel" else []
            run(
                f,
                key,
                [
                    historical / "placement.py",
                    key,
                    fw,
                    os.environ["Q"],
                    os.environ["P"],
                    f / key,
                    "--order",
                    "pq",
                    *flags,
                ],
            )
        shared = "light common drive cold parallel rapid light-fixed scene tail nam"
        matrix(f, "modern", shared)
        matrix(
            f,
            "unified",
            shared
            + " cut multi wet busy rig split dma clock pitch common-repeat drive-repeat light-low light-clip walk self room model",
        )
        dest = root / ("reference" if stage == "base" else "stock-candidate")
        rc = subprocess.call(
            [py, historical / "matrix.py", f, dest, "1", "--stage", "E"]
        )
        assert rc in (0, 1) and len(list(dest.glob("*/run/report.json"))) == 14
        assert not any("Traceback" in p.read_text() for p in dest.glob("*.log"))
        with (root / (stage + "-stress.log")).open("w") as log:
            subprocess.run(
                [py, here / "stress.py", "600"], cwd=f, stdout=log, check=True
            )

    def select(log, lines):
        return "\n".join(log.read_text().splitlines()[-lines:]) + "\n"

    stress = select(root / "candidate-stress.log", 10)
    assert stress == select(root / "base-stress.log", 10)
    (here / "stress.txt").write_text(stress)
    with (root / "eviction.log").open("w") as log:
        subprocess.run([py, here / "eviction.py"], stdout=log, check=True)
    records = [
        s
        for s in (root / "eviction.log").read_text().splitlines()
        if s.startswith(
            (
                "PASS 64 cold",
                "PASS previous REVERSE",
                "PASS resident identity",
                "PASS new revision",
            )
        )
    ]
    assert len(records) == 4
    (here / "eviction.txt").write_text("\n".join(records) + "\n")
    for script in ("parity", "analyze", "summary", "report"):
        subprocess.run([py, here / (script + ".py"), root], check=True)
