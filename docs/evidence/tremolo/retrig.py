# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare v1 and v2 in host C and on both published firmware profiles."""
from argparse import ArgumentParser
from array import array
from binascii import crc32
from concurrent.futures import ThreadPoolExecutor
import ctypes
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile

from probe import FS, MODULE, NAMES, ROOT, SOURCE, pcm
from fixture import lib6_fixture, prepare

ATTACKS = (1779, 5045, 8163)
COUNT = 10560


def native_clock(bpm, division):
    family, shift = divmod(division-1, 6)
    ticks = (384, 256, 576)[family] >> shift
    coefficient, = struct.unpack("<f", struct.pack("<f", 96/(60*ticks)))
    return coefficient*bpm


def host(out, baseline_source):
    def load(name, source):
        so = out / (name + ".so")
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-Wall", "-Wextra",
                        "-Werror", "-shared", "-fPIC", "-ffp-contract=off", "-DLLFX_HEADROOM=1",
                        "-DLLFX_SAMPLE_RATE=48000", "-Isdk/llfx", "-I"+str(SOURCE.parent),
                        source, "-o", so], check=True)
        process = ctypes.CDLL(str(so)).llfx_process
        process.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_void_p, ctypes.c_uint]
        process.restype = None
        return process

    old, new = load("v1", baseline_source), load("v2", SOURCE)
    dc = array("i", [FS-1, -FS] * COUNT)

    def render(process, samples=dc, *, mode, wave, rate=150, depth=100, width=100,
               division=0, retrig=0, attack=False, tap=False, block=8, edits=None):
        state = (ctypes.c_uint32 * 20)()
        buf = (ctypes.c_int32 * len(samples)).from_buffer_copy(samples)
        values = bytearray(44)
        values[:5] = bytes((rate, depth, wave, mode, width))
        values[16] = 1  # reset
        values[22] = 254  # first tap reaches 255 and the second wraps
        for i in range(0, len(samples)//2, block):
            if edits and i in edits:
                rate, depth, wave, mode, width, division, retrig = edits[i]
                values[:5] = bytes((rate, depth, wave, mode, width))
            bpm = 120 if i < 3008 else 250
            values[5] = division | (32 if division else 0) | (retrig << 6)
            values[17] = bpm
            values[23] = 255
            struct.pack_into("<fII", values, 28, native_clock(bpm, division) if division else 0., i, 0)
            for event in ATTACKS:
                if i <= event < i+block:
                    if attack:
                        values[23] = event-i+1
                    if tap:
                        values[22] = (values[22]+1) & 255
                        struct.pack_into("<I", values, 40, event)
            process(state, bytes(values), ctypes.byref(buf, 8*i), min(block, len(samples)//2-i))
            values[16] = 0
        return array("i", buf)

    peak_step = 0
    for mode in range(3):
        for wave in range(5):
            for rate, division, width in ((1, 0, 0), (150, 0, 100), (40, 12, 100)):
                args = dict(mode=mode, wave=wave, rate=rate, division=division, width=width)
                off = render(new, **args, attack=True, tap=True)
                assert off == render(old, **args)
                assert off == render(new, **args, retrig=1, tap=True)
                assert off == render(new, **args, retrig=2, attack=True)
                on = render(new, **args, retrig=1, attack=True)
                assert on == render(new, **args, retrig=2, tap=True)
                assert on == render(new, **args, retrig=1, attack=True, block=16)
                assert on[:2*(ATTACKS[0]+1)] == off[:2*(ATTACKS[0]+1)]
                assert max(on) < FS and min(on) >= -FS
                peak_step = max(peak_step, max(abs(a-b) for a,b in zip(on[384:],on[386:])))
                if rate == 150 and mode != 2:
                    # After the 192-sample gain transition, the restarted
                    # phase and PAN offset match a fresh render at each onset.
                    reference = render(new, dc[:1400], **args)
                    for event in ATTACKS:
                        assert on[2*(event+200):2*(event+700)] == reference[400:1400]
                assert render(new, dc[:4000], **args, depth=0, retrig=1, attack=True) == dc[:4000]
    for division in range(1, 19):
        args = dict(mode=2, wave=2, division=division)
        assert render(new, **args) == render(old, **args)
    edits = {
        1024: (150, 100, 2, 1, 100, 12, 1),
        2560: (1, 60, 4, 2, 0, 0, 2),
        4096: (40, 60, 3, 0, 0, 3, 0),
        6400: (150, 100, 2, 1, 100, 0, 1),
        8704: (40, 0, 1, 2, 100, 18, 2),
    }
    edited = render(new, mode=0, wave=0, attack=True, tap=True, edits=edits)
    assert edited == render(new, mode=0, wave=0, attack=True, tap=True, block=16, edits=edits)
    assert edited[2*9400:] == dc[2*9400:]
    peak_step = max(peak_step, max(abs(a-b) for a,b in zip(edited[384:],edited[386:])))
    assert peak_step < .035*FS, peak_step
    print(f"PASS host v1 OFF parity, all 18 divisions, 15 mode/wave pairs, repeated ON/TAP and "
          f"8/16 partitions; peak step {peak_step/FS:.3%} of full scale", flush=True)


def capture(out, firmware, module, mode, retrig, signal):
    label = "v1" if retrig == -1 else ("off", "on", "tap")[retrig]
    run = out / f"{firmware.parent.name}-{NAMES[mode]}-{label}"
    params = {"RATE":150, "DEPTH":100, "MODE":mode, "WAVE":3, "WIDTH":100, "#5":12, "SYNC":1}
    if retrig >= 0:
        params["RETRIG"] = retrig
    # The synthetic old preset otherwise migrates global TAP to OFF.
    # Seed the same MIDI preference journal as a pedal with factory CCs.
    nor = run.with_suffix(".nor")
    image = lib6_fixture(prepare([module], 8, parameters={"0": params}, llp6=True), llp6=True)
    midi = b"MID2" + bytes((0,16,20,21,22,23,17,24,128,128)) + bytes(6)
    at = 0x9af00-0x54000
    image[at:at+24] = midi + struct.pack("<I", crc32(midi))
    nor.write_bytes(image)
    events = [dict(frame=frame, cc=17, value=value)
              for frame, value in ((3151,127), (3321,0), (7277,127), (7461,0))]
    config = dict(slot0_warmup_frames=80000, events=events,
                  pcm=[dict(start=64, end=COUNT-16, min_rms=25, max_peak=FS-1)])
    spec = run.with_suffix(".json")
    spec.write_text(json.dumps(config))
    with run.with_suffix(".log").open("w") as log:
        subprocess.run(["tools/compumulator.sh", "run", "--mode", "strict", "--firmware", firmware,
                        "--input", signal, "--scenario", spec, "--nor", nor, "--out", run],
                       stdout=log, stderr=subprocess.STDOUT, check=True)
    report = json.loads((run/"report.json").read_text())
    assert not report["diagnostics"]
    assert not any(report[k] for k in ("late_blocks", "overwritten_blocks", "dma_gap_frames", "masked_blocks"))
    assert report["peak_dma_frames"] == report["last_dma_frames"] == 8
    assert report["minimum_slack_us"] > 0 and report["capture_clock_mhz"] == 360
    assert report["before"]["slot0.budget_frames"] == 80000
    assert report["after"]["slot0.budget_frames"] >= 80000+COUNT
    assert report["after"]["fx_live.enabled"] == 1
    assert report["after"]["slot0.latency_frames"] == 0
    assert not any(report["after"][k] for k in ("runtime_deadline_misses", "spl.drops", "spl.misses",
                                              "wet.misses", "fm1_cpu1_fault.count"))
    print(f"{firmware.parent.name},{NAMES[mode]},{label},{report['cpu0_irq_percent']:.4f},"
          f"{report['irq_peak_us']:.4f},{report['minimum_slack_us']:.4f}", flush=True)
    return pcm.read(run/"output.wav")


def strict(out, firmwares, old):
    stimulus = array("i", [8500, 7000] * COUNT)
    for index, event in enumerate(ATTACKS):
        stimulus[2*event+(index%2)] = 1600000
    signal = out / "pilot.wav"
    pcm.wav(signal, stimulus)
    print("profile,mode,retrig,cpu0_irq_pct,irq_peak_us,min_slack_us", flush=True)
    with ThreadPoolExecutor(max_workers=4) as pool:
        jobs = {(fw, mode, retrig): pool.submit(capture, out, fw, old if retrig == -1 else MODULE,
                                               mode, retrig, signal)
                for fw in firmwares for mode in range(3) for retrig in (-1, 0, 1, 2)}
        for fw in firmwares:
            for mode in range(3):
                v1, off, on, tap = (jobs[fw,mode,retrig].result() for retrig in (-1,0,1,2))
                assert v1 == off
                event = ATTACKS[0]+16
                assert on[:2*(event+1)] == off[:2*(event+1)]
                assert on[2*(event+1):2*(event+128)] != off[2*(event+1):2*(event+128)]
                assert tap[:2*3151] == off[:2*3151]
                assert tap[2*3200:2*4050] != off[2*3200:2*4050]
    print("PASS strict DMA8: paired v1/v2 PCM parity and native RAW INPUT/CC17 retrigger", flush=True)


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", required=True, help="Git ref with the published v1 source and image")
    parser.add_argument("firmwares", nargs="*", type=Path, help="local published-equivalent FWSCs")
    args = parser.parse_args()
    ROOT.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(dir=ROOT)).resolve()
    print(f"Captures in {work}", flush=True)
    v1_source = work/"v1.c"
    v1_module = work/"tremolo-v1.llfx"
    for file, path in ((v1_source, SOURCE), (v1_module, MODULE.relative_to(Path.cwd()))):
        file.write_bytes(subprocess.check_output(["git", "show", f"{args.baseline}:{path}"]))
    host(work, v1_source)
    if args.firmwares:
        strict(work, args.firmwares, v1_module)
