# SPDX-License-Identifier: GPL-3.0-only
"""Copy the first BNK7 group from the P/Q/P run to bank 2, select it over USB MIDI."""

from binascii import crc_hqx, crc32
import json
from pathlib import Path
import struct
import sys

sys.path.insert(0, "tools/compumulator")
import cli
import symbols

root, src, out = [Path(p).resolve() for p in sys.argv[1:]]
out.mkdir()
flash = bytearray((src / "run/physical.nor").read_bytes())
page = flash[0xFB000:0xFBF00]
assert page[:4] == b"BNK7" and page[12:14] == bytes([0, 3])
assert flash[0xF8000:0xF9000] == b"\xff" * 4096
struct.pack_into("<I", page, 4, 2)
struct.pack_into("<I", page, 92, crc32(page[:92]))
flash[0xF8000:0xF8F00] = page
for at in [0xBF000, 0xC0000]:
    d = memoryview(flash)[at : at + 3384]
    assert d[:4] == b"LIB6" and not d[2892 + 145]
    d[2892 + 145] = 254
    struct.pack_into("<I", d, 3048, 3)
    struct.pack_into("<IBBBB5s", d, 3100, 2, 1, 5, 0, 2, b"STAGE")
    struct.pack_into("<I", d, 3380, crc_hqx(d[4:3380], 0))
(out / "banks.nor").write_bytes(flash)
spec = json.loads((src / "scenario.json").read_text())
del spec["dsp_limit"]
events = spec["events"] = []
symbols.WATCH.append("bank_active")
for t, bank, slot, mask in [(6000, 1, 1, 15), (18000, 0, 2, 7)]:
    events.extend(
        [
            dict(frame=t - 960, cc=0, value=0),
            dict(frame=t - 480, cc=32, value=bank),
            dict(frame=t, preset=slot),
            dict(
                frame=t + 10000,
                expect={
                    "bank_active": bank,
                    "llp_active": slot,
                    "llp_missing": 0,
                    "fx_live.enabled": mask,
                },
            ),
        ]
    )
(out / "scenario.json").write_text(json.dumps(spec, indent=2))
(fw,) = (root / "build/m12-unified").glob("*.fwsc")
sys.argv = [
    "compumulator",
    "run",
    "--mode",
    "strict",
    "--firmware",
    str(fw),
    "--flash-in",
    str(out / "banks.nor"),
    "--trace-flash",
    "--warmup-ms",
    "1800",
    "--input",
    str(src / "input.wav"),
    "--scenario",
    str(out / "scenario.json"),
    "--out",
    str(out / "run"),
]
cli.main()
r = json.loads((out / "run/report.json").read_text())
assert not r["failure"] and r["after"]["bank_active"] == 0
assert len(r["events"]) == len(events)
for event in r["events"]:
    for k, v in event["event"].get("check", {}).items():
        assert event["state"][k] == v, (k, event["state"][k], v)
print("PASS DEFAULT -> STAGE -> DEFAULT")
