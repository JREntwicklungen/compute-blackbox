# SPDX-License-Identifier: GPL-3.0-only
"""Trigger DI at the same age of a newly built graph, then compare signed PCM."""

import csv
import hashlib
import json
import os
from pathlib import Path
import runpy
import subprocess
import sys
import wave

here = Path(__file__).resolve().parent
sys.path.insert(0, "tools/compumulator")
import cli


def report(path):
    return json.loads((path / "run/report.json").read_bytes())


def run_one(root, stage, profile, key, out, advance):
    (fw,) = (root / stage / "build" / ("m12-" + profile)).glob("*.fwsc")
    main = cli.main

    def delayed():
        if len(key) == 2:
            path = out / "input.wav"
            with wave.open(str(path)) as w:
                fmt = w.getparams()
                buf = w.readframes(w.getnframes())
            assert fmt.nchannels == 1 and fmt.sampwidth == 2
            with wave.open(str(path), "wb") as w:
                w.setparams(fmt)
                w.writeframes((bytes(2 * (18000 - advance)) + buf)[: len(buf)])
        return main()

    cli.main = delayed
    sys.argv = [
        "replay",
        str(fw),
        os.environ["Q"],
        os.environ["P"],
        str(out),
        "--order",
        key,
    ]
    if len(key) == 1:
        sys.argv += ["--align", str(62000)]
    runpy.run_path(str(here.parent / "084-dma/replay.py"), run_name="__main__")


def compare(root):
    rows = []
    for profile in ("unified", "modern"):
        for key in ("q", "p", "pq", "qp"):
            pcm = []
            ages = []
            for stage, source in (
                ("base", "reference"),
                ("candidate", "stock-candidate"),
            ):
                ref = report(root / source / (profile + "-" + key))
                age = ref["after"]["slot0.budget_frames"]
                if stage == "base":
                    target = age
                advance = (age - target) if len(key) == 2 else 0
                out = root / "equal" / (profile + "-" + stage + "-" + key)
                out.parent.mkdir(exist_ok=True)
                if not (out / "run/report.json").exists():
                    with out.with_suffix(".log").open("w") as log:
                        rc = subprocess.call(
                            [
                                sys.executable,
                                __file__,
                                str(root),
                                stage,
                                profile,
                                key,
                                str(out),
                                str(advance),
                            ],
                            stdout=log,
                            stderr=subprocess.STDOUT,
                        )
                        assert (
                            rc in (0, 1)
                            and "Traceback" not in out.with_suffix(".log").read_text()
                        )

                # Silence may shift the phase of a single IRQ vs the DI reference.
                # Calibrate with the silent prefix, then require an exact age match.
                def age_at_onset(out, start):
                    r = report(out)
                    assert (
                        not r["failure"]
                        and r["mode"] == "strict"
                        and r["last_dma_frames"] == 8
                    )
                    assert not r["late_blocks"] and not r["overwritten_blocks"]
                    return r["after"]["slot0.budget_frames"] - (r["frames"] - start)

                start = 18000 - advance if len(key) == 2 else 0
                age = age_at_onset(out, start)
                if len(key) == 2 and ages and age != ages[0]:
                    advance += age - ages[0]
                    start = 18000 - advance
                    out = out.with_name(out.name + "-cal")
                    with out.with_suffix(".log").open("w") as log:
                        rc = subprocess.call(
                            [
                                sys.executable,
                                __file__,
                                str(root),
                                stage,
                                profile,
                                key,
                                str(out),
                                str(advance),
                            ],
                            stdout=log,
                            stderr=subprocess.STDOUT,
                        )
                        assert (
                            rc in (0, 1)
                            and "Traceback" not in out.with_suffix(".log").read_text()
                        )
                    age = age_at_onset(out, start)
                ages.append(age)
                with wave.open(str(out / "run/output.wav")) as w:
                    w.setpos(start)
                    pcm.append(w.readframes(24000))
            assert all(len(s) == 144000 and any(s) for s in pcm)
            row = dict(
                profile=profile,
                case=key,
                age_base=ages[0],
                age_candidate=ages[1],
                frames=24000,
                diff_bytes=sum(x != y for x, y in zip(*pcm)),
                base=hashlib.sha256(pcm[0]).hexdigest(),
                candidate=hashlib.sha256(pcm[1]).hexdigest(),
            )
            print(row, flush=True)
            rows.append(row)
    with (here / "parity.csv").open("w") as f:
        writer = csv.DictWriter(f, rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    assert all(
        not x["diff_bytes"] and x["age_base"] == x["age_candidate"] for x in rows
    )


if __name__ == "__main__":
    if len(sys.argv) == 2:
        compare(Path(sys.argv[1]).resolve())
    else:
        run_one(Path(sys.argv[1]), *sys.argv[2:5], Path(sys.argv[5]), int(sys.argv[6]))
