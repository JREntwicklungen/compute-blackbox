"""Join Make's LLFX build entries with the active distribution catalog."""

import json
from pathlib import Path
import shlex
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
BUILD_GOALS = ("pedal-effects", "streckwerk", "kentaur", "mistress", "tempo-delay", "nam")


def build_commands(cwd=ROOT):
    rows = {}
    commands = subprocess.check_output(["make", "-Bn", *BUILD_GOALS], cwd=cwd, text=True)
    for line in commands.splitlines():
        if line.startswith("python3 sdk/llfx/build.py "):
            command = shlex.split(line)
            manifest = command[2]
            if manifest.startswith("modules/"):
                rows[manifest] = command
    return rows


def inventory(cwd=ROOT):
    return {manifest: tuple(command[3:5]) for manifest, command in build_commands(cwd).items()}


def catalog(cwd=ROOT):
    return json.loads((cwd / "web/modules/catalog.json").read_bytes())["modules"]


def official_id(value):
    ident = int(str(value), 0)
    if 0x60000000 <= ident <= 0x6fffffff:
        raise ValueError(f"official LLFX ID {ident:#x} reserved for Community")
    return ident


def split_inventory(cwd=ROOT, rows=None, modules=None):
    """Only source entries may enter Make. Never infer prebuilt from a missing source."""
    if modules is None:
        modules = catalog(cwd)
    if rows is None:
        rows = inventory(cwd)
    sources = {}
    for manifest in rows:
        module = json.loads((cwd / manifest).read_bytes())
        sources.setdefault(official_id(module["id"]), []).append(manifest)
    active = {}
    binaries = {}
    seen = set()
    for module in modules:
        ident = official_id(module["id"])
        if ident in seen:
            raise ValueError(f"duplicate catalog ID {ident}")
        seen.add(ident)
        candidates = sources.get(ident, [])
        kind = module.get("distribution", "source")
        if kind == "prebuilt":
            if candidates:
                raise ValueError(f"prebuilt ID {ident} already has source: {candidates}")
            binaries[ident] = module["file"]
            continue
        if kind != "source":
            raise ValueError(f"unknown LLFX distribution {kind!r}")
        if len(candidates) != 1:
            raise ValueError(f"{module.get('name', 'unnamed')} ({module['id']}): expected one source, found {candidates}")
        manifest, = candidates
        active[manifest] = rows[manifest]
    return active, binaries


def active_inventory(cwd=ROOT, rows=None):
    return split_inventory(cwd, rows)[0]


def flat_pedal_effect(manifest):
    return Path(manifest).parent == Path("modules/pedal-effects")


if __name__ == "__main__":
    command = sys.argv[1:]
    if command == ["--check"]:
        split_inventory(modules=json.load(sys.stdin))
        raise SystemExit(0)
    if not command:
        raise SystemExit("usage: llfx_inventory.py <command> [arguments]")
    paths = [ROOT / "web/modules" / row["file"] for row in catalog()]
    raise SystemExit(subprocess.run([*command, *paths], cwd=ROOT).returncode)
