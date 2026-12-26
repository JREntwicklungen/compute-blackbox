# SPDX-License-Identifier: GPL-3.0-only
"""Build private LMD1 probes and check validation and the shared editor reply."""
import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "sdk/llfx"))
from build import build, module_metadata


def parameter(name, high, *, low=0, step=1, choices=None):
    spec = dict(name=name, min=low, max=high, default=low, step=step)
    if choices is not None:
        spec["choices"] = choices
    return spec


def make_probes(folder):
    folder.mkdir(parents=True, exist_ok=True)
    spec = dict(abi_minor=5, name="WIDGET PROBE", id="0x57444754", version=1,
                state_bytes=16, latency_frames=0, parameters=[
                    parameter("CUTOFF", 100), parameter("DETUNE", 100),
                    parameter("SUB", 9, low=5, step=4, choices=["Quiet", "Octave"]),
                    parameter("WAVE", 19, choices=["Saw", "Pulse", "Tri"] +
                              [f"Wave {i}" for i in range(3, 20)]),
                    parameter("PITCH", 48), parameter("MODE", 2, choices=["A", "B", "C"]),
                    parameter("DRIVE", 30, step=10), parameter("MIX", 100),
                    parameter("SHAPE", 2, choices=["Sine", "Pulse", "Tri"]),
                    parameter("GATE", 1),
                ])
    names = [p["name"] for p in spec["parameters"]]
    widgets = ["knob", "bipolar", "toggle", "segmented", "semitones", "select",
               "knob", "slider", "knob", "toggle"]
    old = ["auto", "auto", "select", "select", "semitones", "select",
           "slider", "slider", "select", "auto"]
    layout = dict(version=2, primary=names[:4]+[
        dict(title="PITCH", fields=names[4:5]),
        dict(title="MODE", fields=names[5:6]),
        dict(title="TIMBRE", fields=names[6:8]),
        dict(title="VOICE", fields=names[8:]),
    ])

    def sidecar(styles):
        return dict(layout, controls={name: dict(widget=style) for name, style in zip(names, styles)})

    manifest, ui, source = (folder / name for name in ("module.json", "module.ui.json", "probe.c"))
    manifest.write_text(json.dumps(spec))
    source.write_text("void llfx_process(void *s, int *b, unsigned n, const unsigned char *p) {}\n")
    for filename, styles in [("widgets", widgets), ("widgets-legacy", old)]:
        ui.write_text(json.dumps(sidecar(styles)))
        build(manifest, source, folder / (filename+".llfx"), [], None)
        if filename == "widgets-legacy":
            (folder / "legacy.ui.json").write_bytes(ui.read_bytes())

    for field, style in [(0, "dial"), (0, "toggle"), (0, "segmented"), (4, "toggle")]:
        invalid = widgets[:]
        invalid[field] = style
        try:
            module_metadata(spec, sidecar(invalid))
        except ValueError:
            pass
        else:
            raise AssertionError(f"SDK accepted {style} on {names[field]}")


def trailer(blob):
    end = 68 + 24*blob[32] + struct.unpack_from("<I", blob, 64)[0] - 2
    size = struct.unpack_from("<H", blob, end-2)[0]
    return end-size, end-2


def check_probes(folder, host):
    current, old = (folder / (name+".llfx") for name in ("widgets", "widgets-legacy"))
    blob = current.read_bytes()
    start, end = trailer(blob)
    assert len(blob) == old.stat().st_size
    field_offset = start+22
    assert blob[field_offset+1:field_offset+20:2] == bytes([4, 5, 6, 7, 3, 2, 4, 1, 4, 6])

    for probe in (current, old):
        subprocess.run([host, "--effect-menu", probe], check=True)

    for field, widget in [(0, 8), (0, 6), (0, 7), (4, 6), (2, 3)]:
        invalid = bytearray(blob)
        invalid[field_offset+2*field+1] = widget
        struct.pack_into("<I", invalid, len(invalid)-4, zlib.crc32(invalid[:-4]))
        bad = folder / "widgets-invalid.llfx"
        bad.write_bytes(invalid)
        assert subprocess.run([host, "--effect-menu", bad], capture_output=True).returncode == 1

    # Mode 5 returns a 4-byte prefix followed by an unmodified 96-byte page.
    # This fixture requires two pages, so the final group spans the boundary.
    requests = b"".join(bytes([13]) + struct.pack("<BIHIBB", 36, 1, 0, 0, page, 5)
                        for page in range((end-start+95)//96))
    assert len(requests) == 28
    result = subprocess.run([host, "--effect-menu", current], input=requests, check=True,
                            stdout=subprocess.PIPE, env={**os.environ, "LLFX_WIRE": "1"}).stdout
    received = bytearray()
    while result:
        size = result[0]
        page, result = result[1:size+1], result[size+1:]
        assert page[:4] == struct.pack("<BBH", 0, 0, end-start)
        assert len(page[4:]) == min(96, end-start-len(received))
        received.extend(page[4:])
    assert received == blob[start:end]
    print(f"PASS LMD1 widgets 0–7, invalid packages and ED_SLOT mode 5 ({len(blob)} bytes in each LLFX)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--host", type=Path)
    args = parser.parse_args()
    make_probes(args.folder)
    if args.host:
        check_probes(args.folder, args.host)
