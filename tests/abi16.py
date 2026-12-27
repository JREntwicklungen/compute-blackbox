# SPDX-License-Identifier: GPL-3.0-only
"""Internal ABI/UI fixtures. The existing pass-through process has no DSP."""
from pathlib import Path
import json
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from sdk.llfx.build import editor_metadata


def check_accents():
    block = dict(title="Control", rows=[["A"]])
    for accent in ("#abc", "#12345678", "123456", "#12345g", "#123456\n", "red", "5", True, -1, 8):
        try:
            editor_metadata(dict(columns=1, blocks=[dict(block, accent=accent)]), ["A"], [], [])
        except ValueError:
            continue
        raise AssertionError(f"accepted invalid accent {accent!r}")


check_accents()
out = Path("build/host/fixtures")
out.mkdir(parents=True, exist_ok=True)


def fixture(name, widths, layout, size=64):
    names = [f"P{i:03}" for i in range(len(widths))]
    params, stable, offset = [], {}, 0
    for i, width in enumerate(widths):
        top = (1 << width) - 1
        p = dict(name=names[i], min=0, max=top, step=1, default=0, bits=width)
        if layout and i in (0, 1, 3, 4, 5, *range(32, 44)):
            labels = ["A", "B", "C"] if i in (3, 4) else [str(j-50) for j in range(101)]
            p.update(max=len(labels)-1, choices=labels, default=0 if i in (3, 4) else 50)
        if layout and i == 2:
            p.update(max=1)
        stable[names[i]] = (offset, width)
        offset += width
        params.append(p)
    assert offset == 8*size
    spec = dict(name=name, id="0x36344955" if layout or size==32 else "0x36344956", category="SFX",
                abi_minor=6 if size==64 else 5, version=1, snapshot_bytes=size, state_bytes=16, latency_frames=0,
                parameters=params, metadata=dict(stable=stable),
                micro_presets=[dict(name="Maximum", values=[p["max"] for p in params])])
    if size==32:
        del spec["micro_presets"]
    if layout:
        assert stable[names[32]] == (255, 8)
        controls = {names[i]: dict(widget=w) for i, w in enumerate(
            ["knob", "bipolar", "toggle", "segmented", "select", "slider"])}
        controls.update({field: dict(widget="bipolar") for field in names[32:44]})
        blocks = [dict(title="Controls", span=2, accent="#36c9D6", rows=[names[:3],names[3:6]]),
                  dict(title="Matrix", accent=5, table=[names[i:i+3] for i in range(32,44,3)]),
                  dict(title="Boundary", accent=3, rows=[names[30:32],names[62:]]),
                  dict(title="Fields", fold=True, span=2, rows=[names[i:i+2] for i in (*range(6,30,2),*range(44,62,2))])]
        ui = dict(version=4, primary=names[:6], editor_only=names[6:], controls=controls,
                  editor=dict(columns=2, blocks=blocks))
        (out / (name+".ui.json")).write_text(json.dumps(ui))
    path = out / (name+".json")
    path.write_text(json.dumps(spec))
    subprocess.run([sys.executable, "sdk/llfx/build.py", path, "tests/fixtures/minimum-dma/pass.c",
                    path.with_suffix(".llfx")], check=True)


fixture("UI4", [7]+[8]*62+[9], True)
fixture("MAX255", [2]*254+[4], False)
fixture("SHORT", [4]*64, False, 32)


# Identical PC timing and DSP on both firmware generations. No diagnostic filters.
def recall(name, size, top, start, end):
    enabled = {"fx_live.enabled": 0xffff, "llp_missing": 0}
    spec = dict(dma=8, modules=[str((out/(name+".llfx")).resolve())]*16,
                parameters={str(i): dict(P063=top, P032=start) for i in range(16)},
                presets=[dict(index=39, parameters={str(i): dict(P063=i, P032=end) for i in range(16)})],
                events=[dict(frame=128, expect=enabled), dict(frame=1104, preset=39),
                        dict(frame=11520, expect=dict(llp_active=39, **enabled))])
    (out/f"recall{size}.json").write_text(json.dumps(spec))


recall("SHORT", 32, 15, 9, 12)
recall("UI4", 64, 511, 99, 20)
