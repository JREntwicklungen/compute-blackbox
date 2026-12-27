# SPDX-License-Identifier: GPL-3.0-only
"""Sound Editor or physical button + encoder input after the light lap and reboot."""

import json
from pathlib import Path
import struct
import sys
import wave

sys.path[:0] = ["docs/evidence/087-switching", "tests"]
import matrix
from midi_compumulator import service_frame

root, bank, out = map(lambda x: Path(x).resolve(), sys.argv[1:4])
bank = bank / "cold/light"
out.mkdir(parents=True, exist_ok=True)
cli = matrix.cli
(machine,) = (root / "build/m12-unified").glob("*.fwsc")
if (root / "machine").exists():
    cli.binary = lambda modern: root / "machine/target/release/compumulator"
spec = json.loads((bank / "scenario.json").read_text())
del spec["dsp_limit"]
events = spec["events"] = []


def message(t, op, index, payload=b""):
    body = struct.pack("<BIH", op, t, index) + payload
    events.append(dict(frame=t, midi=service_frame(0x48, list(body)).hex()))


def run(name, frames):
    path = out / name
    path.mkdir()
    with wave.open(str(bank / "input.wav"), "rb") as source, wave.open(
        str(path / "input.wav"), "wb"
    ) as target:
        target.setparams(source.getparams())
        raw = source.readframes(source.getnframes())
        size = frames * source.getsampwidth() * source.getnchannels()
        target.writeframes((raw * (1 + size // len(raw)))[:size])
    (path / "scenario.json").write_text(json.dumps(spec, indent=2))
    sys.argv = [
        "compumulator",
        "run",
        "--mode",
        "strict",
        "--firmware",
        str(machine),
        "--flash-in",
        str(bank / "run/physical.nor"),
        "--trace-flash",
        "--input",
        str(path / "input.wav"),
        "--scenario",
        str(path / "scenario.json"),
        "--out",
        str(path / "run"),
    ]
    cli.main()
    r = json.loads((path / "run/report.json").read_bytes())
    assert not r["failure"] and not r["late_blocks"] and not r["overwritten_blocks"]
    for e in r["events"]:
        for k, v in e["event"].get("check", {}).items():
            assert e["state"][k] == v, (k, e["state"][k], v)
    if name == "panel":
        assert r["peak_dma_frames"] == 8 and not r["after"]["fx_live.enabled"]
        return
    replies = [
        sum(x << (7 * i) for i, x in enumerate(m[1:-1])).to_bytes(256, "little")
        for m in r["usb"]["midi_received"]
    ]
    print(
        "Editor replies", [(m[6], m[13], m[14:18].hex()) for m in replies], flush=True
    )
    assert len(replies) == sum("midi" in e for e in events) and all(
        m[13] == 0 for m in replies
    )
    return replies[-1][14:18]


if sys.argv[4:] == ["--panel"]:
    # FX > Add > Comp > HARD GATE. Hold the encoder for Manage.
    # Replace > Drive > RED LLAMA > confirm. Manage > Remove > yes.
    actions = [
        "fx",
        "push",
        "push",
        "push",
        "long",
        "push",
        1,
        "push",
        "push",
        "push",
        "long",
        1,
        "push",
        1,
        "push",
    ]
    t = 1800
    for i, key in enumerate(actions):
        if key == 1:
            events.append(dict(frame=t, encoder=1))
            t += 2850
        else:
            duration = 36000 if key == "long" else 2210
            events.append(
                dict(
                    frame=t,
                    button="push" if key == "long" else key,
                    action="hold",
                    duration=duration,
                )
            )
            t += duration + 3500
        check = {"fx_live.enabled": int(3 <= i < 14)}
        if check["fx_live.enabled"]:
            data = Path(matrix.catalog[matrix.G if i < 9 else matrix.D]).read_bytes()
            check["slot0.crc"] = int.from_bytes(data[-4:], "little")
        events.append(dict(frame=t, expect=check))
        t += 800
    run("panel", t + 800)
    sys.exit(0)

revs = []
if len(sys.argv) > 4:
    revs = json.loads(Path(sys.argv[4]).read_text())
message(1400, 35, 0)
for i, (op, slot, effect) in enumerate(
    [(5, 0, matrix.G), (5, 1, matrix.D), (26, 1, matrix.T), (4, 1, None)]
):
    t = 4000 + 8000 * i
    if i >= len(revs):
        revs.append(run("revision" + str(i), t - 128).hex())
    data = bytes.fromhex(revs[i])
    check = {"fx_live.enabled": (1, 3, 3, 1)[i]}
    if effect:
        image = Path(matrix.catalog[effect]).read_bytes()
        data += image[12:16] + struct.pack("<I", 1)
        check[f"slot{slot}.crc"] = int.from_bytes(image[-4:], "little")
    message(t, 38, op, data + bytes([slot]))
    events.append(dict(frame=t + 5000, expect=check))
    message(t + 5500, 35, 0)
    (out / "revisions.json").write_text(json.dumps(revs))
run("edits", 36000)
