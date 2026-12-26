# SPDX-License-Identifier: GPL-3.0-only
"""Run the 084-dma input and command sequence using an observed or stock interpreter."""

import os
from pathlib import Path
import runpy
import sys

sys.path.insert(0, "tools/compumulator")
import cli

here = Path(__file__).resolve().parent
root = Path(sys.argv.pop(1)).resolve()
profile = sys.argv.pop(1)
(fw,) = (root / "build" / ("m12-" + profile)).glob("*.fwsc")
machine = root / ("machine" if profile == "unified" else "machine-modern")
if machine.exists():
    cli.binary = lambda modern: machine / "target/release/compumulator"
sys.argv[1:1] = [str(fw), os.environ["Q"], os.environ["P"]]
# Keep the fixture, USB host, and interpreter identical while opening only
# one endpoint, or swapping the pinned historical catalog into a scratch cwd.
if "--in" in sys.argv or "--out" in sys.argv:
    flag = "--in" if "--in" in sys.argv else "--out"
    sys.argv.remove(flag)
    sys.argv.append("--usb")
    main = cli.main

    def single():
        sys.argv.remove("--usb-playback" if flag == "--in" else "--usb-capture")
        return main()

    cli.main = single
if "--v4" in sys.argv:
    import subprocess
    import tempfile

    sys.argv.remove("--v4")
    scratch = tempfile.TemporaryDirectory()
    tree = Path(scratch.name)
    for name in ("tools", "tests", "docs"):
        (tree / name).symlink_to(Path(name).resolve())
    data = subprocess.check_output(["git", "archive", "b14fb8d4db90", "web/modules"])
    subprocess.run(["tar", "-xf", "-", "-C", tree], input=data, check=True)
    os.chdir(tree)
runpy.run_path(str(here.parent / "084-dma/replay.py"), run_name="__main__")
