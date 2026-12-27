# SPDX-License-Identifier: GPL-3.0-only
"""Build mixed banks with the stock fixture encoder. Run from repository root."""

import hashlib
import json
import math
from pathlib import Path
import struct
import sys
import wave
from binascii import crc_hqx

sys.path.insert(0, "tools/compumulator")
import cli
import fixture
import symbols

lib = Path("web/modules").resolve()
catalog = {}
for entry in json.loads((lib / "catalog.json").read_bytes())["modules"]:
    path = lib / entry["file"]
    image = path.read_bytes()
    assert hashlib.sha256(image).hexdigest() == entry["sha256"]
    catalog[image[40:60].split(b"\0")[0].decode()] = str(path)

A, C, R, W = "JVM AMP", "CABINET", "REVERSE DELAY", "ANALOG BBD"
G, D, T = "HARD GATE", "RED LLAMA", "TS9"
walk = [
    G,
    "MULTIGATE",
    "SQUASH",
    "STUDIO",
    "ORANGE SQZR",
    "OPTO LA-2",
    "SLOW SWELL",
    D,
    T,
    "KENTAUR",
    "MESH 33",
    "BLUES DRIVER",
    "AMPERE",
    "M77 OD",
    "LOW OCTAVE",
    "DETUNE",
    "TREBLE BOOST",
    "MEGA DISTORTION",
    "JVM DISTORTION",
    "RECTO DIST",
    "X88 DISTORTION",
    "XTC DISTORTION",
    "PV52 DISTORTION",
    "MUFF PRO",
    "SWEDE HM-2",
    "BIAS TREMOLO",
    "CE CHORUS",
    "DIMENSION",
    "MISTRESS",
    "PHASE 90",
    "VIBRATO",
    "ROTARY",
    "SMALL STONE",
    "FLANGER",
    "BITCRUSHER",
    "STEREOTOOL",
    "WAH",
    "PHASER",
    "SLICER",
    "STUTTER",
]
cases = {
    "self": [[A, C]],
    "multi16": [[G] * 16, [G] * 16],
    "room": [["ROOM"], [], ["ROOM"]],
    "model": [[], ["NAM", C], [], ["NAM", C]],
    "light": [[], [], [G], ["MULTIGATE"], [D], [T], [D], [T]],
    "common": [[A, C], [A, C], [A, C, R], [A, C], [C, A], [A, C], [A, C], [A, C]],
    "drive": [[D, A, C], [T, A, C], [D, A, C], [T, A, C]],
    "rig": [[A, C], ["SQUASH", D, A, C], [D, A, C, R, "ROOM"], [A, C]],
    "parallel": [[G, G], [G, G], [G, D], [D, G], [G, G]],
    "cold": [[R, R], [W], [R, R]],
    "tail": [[R], [], [R], [R]],
    "cut": [[R], []],
    "multi": [[R, R], []],
    "wet": [[W], [], [W]],
    "busy": [[W], ["ROOM"], [W]],
    "scene": [[R]],
    "nam": [["NAM", C], ["NAM", C, "PHASE 90"], ["NAM", C]],
    "pitch": [[], ["POLYPITCH"], ["POLY24"], ["POLYPITCH"], ["POLYHARM"], ["POLYHARM"]],
    "split": [[], ["CAB IR"], ["CAB IR", G]],
    "clock": [[G], [G], [G]],
    "dma": [[G], [G], [G]],
    "rapid": [[G], ["MULTIGATE"], [G]],
    "walk": [[x] for x in walk],
}
impulses = {"room", "tail", "cut", "multi", "wet", "scene", "busy"}


def bench(root, profile, label, *, lap=False, restore=None):
    (fw,) = (root / "build" / ("m12-" + profile)).glob("*.fwsc")
    out = root / label
    out.mkdir()
    case, *flags = label.split("-")
    slots = cases[case]
    paths = [[catalog[name] for name in row] for row in slots]
    dma = 8 if "fixed" in flags else "minimal"
    signal = next((f for f in flags if f in ("low", "clip", "impulse")), "tone")
    if case in impulses:
        signal = "impulse"
    order = list(range(1, len(slots)))
    if case == "self":
        order = [0] * 5
    if lap:
        order.append(0)
    elif case == "walk":
        order += list(range(len(slots)))
    if case == "rapid":
        order = [1, 2] * 15
    if "repeat" in flags:
        order = [1, 0] * 10
    spacing = {
        "rapid": 1600,
        "walk": 6000,
        "pitch": 48000,
        "rig": 22000,
        "nam": 26000,
        "model": 26000,
        "cold": 21000,
    }.get(case, 9000)
    if case in impulses:
        spacing = 32000
    events = []
    first = 6000
    checks = []

    def expect(frame, i, enabled):
        checks.append((frame, i))
        events.append(
            dict(
                frame=frame,
                expect={"llp_active": i, "llp_missing": 0, "fx_live.enabled": enabled},
            )
        )

    def mask(i):
        return 1 if case == "common" and i == 6 else (1 << len(slots[i])) - 1

    expect(128, 0, mask(0))
    t = first
    for i in order:
        events.append(dict(frame=t, preset=i))
        # A conflicting wet lane must retain preset 0 on both builds.
        keep = 0 if case == "busy" and i == 1 else i
        expect(t + spacing - 256, keep, mask(keep))
        t += spacing
    if case == "scene":
        for scene in (1, 0):
            events.append(dict(frame=t, scene=scene))
            expect(t + spacing - 256, 0, 1 - scene)
            t += spacing
    frames = t + 3000

    def prepare(*args, **kw):
        raw = fixture.prepare(*args, **kw)
        wide = kw.get("llp6", False)
        if wide:
            raw, entries = raw[0], []
        else:
            raw.extend(bytes([255]) * (0x61000 - len(raw)))
        for g in range((len(slots) + 7) // 8):
            bank = bytearray(20 + 8 * 736)
            n = min(len(slots) - g * 8, 8)
            struct.pack_into(
                "<4I", bank, 0, (g + 1) << 24 | 0x355842, 2, (1 << n) - 1, 0
            )
            for k in range(n):
                i = 8 * g + k
                params = {}
                if case == "common" and i == 1:
                    params = {0: {"GAIN": 72}}
                if case in impulses:
                    params = {
                        s: {
                            "TIME": 250 if name == R else 35,
                            "TAILS": int(case != "cut"),
                        }
                        for s, name in enumerate(slots[i])
                        if name in (R, W)
                    }
                if case == "room" and slots[i]:
                    params = {0: {"TAILS": 1}}
                if case == "tail" and i == 3:
                    params[0]["WET"] = 44
                mode = (8, 32, 8)[i] if case == "dma" else dma
                src = fixture.prepare(
                    paths[i],
                    mode,
                    scenes=[mask(i), 0, 0, 0],
                    parallel=[0, 1, 2, 50] if case == "parallel" else False,
                    overclock="on" if case == "clock" and i == 1 else "off",
                    parameters=params,
                    dsp_limit=80,
                    llp6=wide,
                )
                if wide:
                    entries.append((i, src[1][0][1]))
                    continue
                magic = int.from_bytes(src[0x50000:0x50004], "little") & 0xFFFFFF
                length = {0x504C4C: 444, 0x335842: 572, 0x345842: 700}[magic]
                body = src[0x50010 : 0x50010 + length]
                if length == 572:
                    body = body[:444] + b"".join(
                        body[j : j + 8] + bytes(8) for j in range(444, 572, 8)
                    )
                bank[16 + k * 736 : 16 + k * 736 + len(body)] = body
            if wide:
                continue
            struct.pack_into("<I", bank, len(bank) - 4, crc_hqx(bank[4:-4], 0))
            off = 0x50000 + 8192 * g
            raw[off : off + 3572] = bank[:3572]
            off = 0x5B000 + 4096 * g
            raw[off : off + len(bank) - 3572] = bank[3572:]
        return (raw, entries) if wide else raw

    cli.prepare = prepare
    machine = root / ("machine" if profile == "unified" else "machine-modern")
    if machine.exists():
        cli.binary = lambda modern: machine / "target/release/compumulator"
    symbols.WATCH.extend(
        "sync_tails.ringing wet.owner wet.active preset_epoch recall_diagnostic.recovery".split()
    )
    usb = [flag for flag in flags if flag in ("in", "out")]
    spec = dict(
        modules=paths[0],
        library_modules=sorted(set(sum(paths, [])) - set(paths[0])),
        dma=8 if case == "dma" else dma,
        events=events,
        dsp_limit=80,
    )
    if usb:
        spec["usb_attach_ms"] = 2200
    if restore:
        del spec["dsp_limit"]
    (out / "scenario.json").write_text(json.dumps(spec, indent=2))
    with wave.open(str(out / "input.wav"), "wb") as w:
        w.setparams((1, 2, 48000, 0, "NONE", ""))
        freq = 41 if signal == "low" else 440

        def sample(t):
            if signal == "impulse":
                return 24000 if t == 2400 else 0
            x = math.sin(2 * math.pi * freq * t / 48000)
            return int(
                max(-32767, min(32767, (60000 if signal == "clip" else 10000) * x))
            )

        w.writeframes(struct.pack(f"<{frames}h", *map(sample, range(frames))))
    sys.argv = [
        "compumulator",
        "run",
        "--mode",
        "strict",
        "--firmware",
        str(fw),
        "--scenario",
        str(out / "scenario.json"),
        "--input",
        str(out / "input.wav"),
        "--out",
        str(out / "run"),
        "--warmup-ms",
        "3200" if usb else "1800",
    ]
    if "in" in usb:
        sys.argv.append("--usb-capture")
    if "out" in usb:
        sys.argv.append("--usb-playback")
    if lap:
        sys.argv += ["--trace-flash", "--save-flash"]
    if restore:
        sys.argv += ["--flash-in", str(restore)]
    rc = cli.main()
    r = json.loads((out / "run/report.json").read_bytes())
    assert r["mode"] == "strict" and not r["failure"]
    observed = [e for e in r["events"] if "check" in e["event"]]
    assert len(observed) == len(checks)
    for e, (_, i) in zip(observed, checks):
        state = e["state"]
        for key, v in e["event"]["check"].items():
            assert state[key] == v, (i, key, state[key], v)
        for s, path in enumerate(paths[i]):
            assert state[f"slot{s}.crc"] == int.from_bytes(
                Path(path).read_bytes()[-4:], "little"
            )
    assert r["after"]["preset_epoch"] - r["before"]["preset_epoch"] == len(order) - (
        case == "busy"
    )
    print("verified", label, flush=True)
    return rc


if __name__ == "__main__":
    sys.exit(bench(Path(sys.argv[1]).resolve(), *sys.argv[2:]))
