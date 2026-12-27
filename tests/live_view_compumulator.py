# SPDX-License-Identifier: GPL-3.0-only
"""Strict LIVE panel gestures, LCD capture and persistence across a NOR reboot."""
import struct
import sys
from pathlib import Path

from master_eq_compumulator import Panel, MODULES, PREFS, prepare, lib6_fixture, render


def bank(path, heavy=False):
    flash, entries = prepare([MODULES / "KENTAUR.llfx"], "minimal",
                             presets=[{"index": 16}, {"index": 39}], llp6=True,
                             library_modules=[MODULES / "NAM-DUAL.llfx"] if heavy else [])
    for (_, preset), name, color in zip(entries, [b"ORBIT", b"SILVER ECHO", b"QUADRAMASCHINE"], [2, 1, 0]):
        preset[53:416:24] = name.ljust(16, b"\0")
        preset[434] |= color << 3
    if heavy:
        # Valid preset, but sixteen simultaneous NAM instances exceed the pool.
        ident = (MODULES / "NAM-DUAL.llfx").read_bytes()[12:16]
        target = entries[1][1]
        for i in range(16):
            target[32+24*i:36+24*i] = ident
        target[416:424] = b"\xff"*8
    raw = bytearray(lib6_fixture((flash, entries), llp6=True))
    struct.pack_into("<I", raw, PREFS, 0x4c495600)  # LIVE, logo off
    path.write_bytes(raw)
    return path


def main(folder, firmware):
    folder.mkdir(exist_ok=True, parents=True)
    nor = bank(folder / "live.nor")

    def capture(name, panel, transition=None, save=False):
        report, out = render(folder, name, firmware, nor, panel.events, panel.at,
                             transitions=[transition] if transition else [], save=save)
        assert report["after"]["clock_actual_mhz"] == 360
        assert not report["diagnostics"]
        assert report["peak_dma_frames"] == report["last_dma_frames"] == 8
        if not transition:
            assert not report["dma_gap_frames"]
        return report, out

    panel = Panel()
    panel.at += 11000
    panel.check(live_numbers=0, live_mode=1, llp_active=0)
    capture("scenes", panel)
    panel = Panel()
    panel.hold("home", 38000)
    panel.turn(1)
    panel.hold()
    panel.turn(4)
    panel.hold()
    panel.turn(1)
    start = panel.at
    panel.hold()
    panel.at += 9000
    panel.check(live_numbers=1, live_fsw=0)
    _, out = capture("settings", panel, dict(start=start, end=panel.at, allow=["masked", "amp"]), True)
    nor = out / "settings.nor"
    panel = Panel()
    panel.at += 11000
    panel.check(live_numbers=1, live_mode=1, llp_active=0)
    capture("number01", panel)
    panel.turn(1)
    panel.at += 3800
    panel.check(live_target=17, llp_active=0)
    before, preview = capture("preview", panel)
    idle = Panel()
    idle.at = panel.at
    _, control = capture("idle", idle)
    assert (preview / "output.wav").read_bytes() == (control / "output.wav").read_bytes()
    for key in ("preset_epoch", "dma_admission.attempts", "fx_live.enabled"):
        assert before["before"][key] == before["after"][key]
    panel.turn(1)
    start = panel.at
    panel.at += 16000
    panel.check(live_target=0, llp_active=39)
    report, _ = capture("number40", panel, dict(start=start, end=panel.at, allow=["masked", "amp"]))
    assert report["after"]["preset_epoch"] == report["before"]["preset_epoch"] + 1
    panel = Panel()
    panel.hold("home", 38000)
    panel.turn(-1)
    panel.hold()
    panel.at += 15000
    panel.check(page=15)
    capture("about", panel)
    interrupt(folder, firmware, nor)
    reject(folder, firmware)


def interrupt(folder, firmware, nor):
    panel = Panel()
    panel.at += 11000
    panel.turn(2)
    panel.check(live_target=40, llp_active=0)
    panel.turn(-1)
    panel.check(live_target=17, llp_active=0)
    panel.turn(-1)
    panel.check(live_target=0, llp_active=0)
    panel.turn(1)
    panel.events.append(dict(frame=panel.at, midi="b0 10 02"))
    panel.at += 9000
    panel.check(live_target=0, llp_active=0, **{"llp_edit.scene": 2})
    panel.turn(-1)
    panel.hold("up")
    panel.at += 9000
    panel.check(live_target=0, llp_active=0, **{"llp_edit.scene": 3})
    report, _ = render(folder, "interrupt", firmware, nor, panel.events, panel.at)
    assert report["after"]["preset_epoch"] == report["before"]["preset_epoch"]
    assert report["last_dma_frames"] == report["peak_dma_frames"] == 8
    assert not report["dma_gap_frames"] and not report["diagnostics"]


def reject(folder, firmware):
    nor = bank(folder / "heavy.nor", heavy=True)
    panel = Panel()
    panel.at += 11000
    panel.turn(1)
    panel.at += 3500
    panel.check(live_target=17, llp_active=0)
    start = panel.at
    panel.at += 30000
    panel.check(live_target=0, llp_active=0, **{"fx_live.enabled": 1})
    report, _ = render(folder, "reject", firmware, nor, panel.events, panel.at,
                       transitions=[dict(start=start, end=panel.at, allow=["masked", "amp"])])
    assert report["after"]["adaptive_warning"] and not report["diagnostics"]
    assert report["after"]["preset_epoch"] == report["before"]["preset_epoch"]



if __name__ == "__main__":
    main(*(Path(arg).resolve() for arg in sys.argv[1:]))
