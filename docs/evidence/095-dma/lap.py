# SPDX-License-Identifier: GPL-3.0-only
"""Walk a LIB6 bank twice with a fresh PI32 process between laps."""

from pathlib import Path
import sys
import subprocess

sys.path.insert(0, "docs/evidence/087-switching")
import matrix

root, out = map(Path, sys.argv[1:3])
case = sys.argv[3]
if len(sys.argv) == 4:
    for stage in ("cold", "restart"):
        subprocess.run([sys.executable, *sys.argv, stage], check=True)
else:
    stage = sys.argv[4]
    work = (out / stage).resolve()
    work.mkdir(parents=True, exist_ok=True)
    (work / "build").symlink_to(root.resolve() / "build")
    restore = out / "cold" / case / "run/physical.nor"
    matrix.bench(
        work, "unified", case, lap=True, restore=restore if stage == "restart" else None
    )
