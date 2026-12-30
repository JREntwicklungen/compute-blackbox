# SPDX-License-Identifier: GPL-3.0-only
"""Experimental stability matrix; failures are evidence, not permission to deploy."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess
from dma_admission_compumulator import MODULES, ROOT
from dma_services_compumulator import check

def run(fw, root, case, *, extended=False, flex=None):
    graph, dma, rate, direction, send = case
    live = graph == "nam-cab-live"
    if live: graph = "nam-cab"
    name = f"{graph}-{dma}-{rate}-{direction}-{send}" + ("-live" if live else "")
    names = [] if graph == "dry" else ["NAM-DUAL.llfx"]
    if graph == "nam-cab":
        names.append("CAB-IR.llfx")
    cap = direction in ("capture", "duplex")
    play = direction in ("playback", "duplex")
    expected = {"send_gated": send, "usb_return": 2 if play else 0,
                "fx_live.enabled": (1 << len(names))-1, "llp_missing": 0}
    spec = {"dma": dma, "modules": [str(MODULES / n) for n in names],
            "usb_send": send, "usb_return": 2 if play else 0,
            "usb_attach_ms": 2200, "tail_frames": 36000,
            "require_execution": names, "require_cpu1_jobs": bool(names),
            "events": [{"frame": 128, "expect": expected}]}
    if flex is not None:
        name += f"-flex-{flex:02x}"
        spec["usb_flex"] = flex
        expected["usb_flex_global"] = flex
    if graph == "nam-cab":
        spec.update(ir=str(MODULES / "ir/Atlanta.llir"), parameters={"1": {"Long": 0}})
    if live:
        # USB is established with CAB only, then NAM is enabled by MIDI scene.
        # Do not waive DMA faults, masked blocks or stream loss for this edit.
        spec.update(scenes=[2, 3, 2, 3], events=[
            {"frame": 128, "expect": {**expected, "fx_live.enabled": 2}},
            {"frame": 48000, "scene": 1},
            {"frame": 96000, "expect": expected},
        ])
    if extended and cap:
        # Repeated asymmetric, non-silent input exercises audio throughout.
        import math, struct, wave
        source = root / (name + "-di.wav")
        block = bytearray()
        for i in range(48000):
            x = int(4500*math.sin(2*math.pi*137*i/48000) +
                    1200*math.sin(2*math.pi*431*i/48000))
            y = int(1900*math.sin(2*math.pi*277*i/48000))
            block += struct.pack("<hh", x, y)
        with wave.open(str(source), "wb") as w:
            w.setparams((2,2,48000,0,"NONE",""))
            w.writeframes(block * 10)
        spec["tail_frames"] = 0
    path = root / (name + ".json")
    path.write_text(json.dumps(spec))
    dest = root / name
    cmd = [ROOT / "tools/compumulator.sh", "run", "--mode", "strict",
           "--firmware", fw, "--scenario", path, "--out", dest,
           "--usb-rate", str(rate), "--warmup-ms", "3200"]
    if extended and cap: cmd.extend(["--input", source])
    if cap: cmd.append("--usb-capture")
    if play: cmd.append("--usb-playback")
    proc = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True)
    (root / (name + ".log")).write_text(proc.stdout)
    row = {"case": name, "exit": proc.returncode, "passed": False}
    try:
        r = json.loads((dest / "report.json").read_bytes())
        b, a = r["before"], r["after"]
        keys = ("nam_lane.jobs", "nam_lane.misses", "wet.misses", "spl.misses",
                "spl.drops", "spl.overruns", "usb_audio.capture.underruns",
                "usb_audio.capture.overruns", "usb_audio.playback.underruns",
                "usb_audio.playback.overruns", "runtime_deadline_misses")
        delta = {k:a[k]-b[k] for k in keys if k in a and k in b}
        row.update(cpu0=r["cpu0_irq_percent"],
                   output=r["output_sha256"], usb=r["usb"], slack=r["minimum_slack_us"], irq=r["irq_peak_us"],
                   diagnostics=[d["reason"] for d in r["diagnostics"]],
                   failure=r["failure"], delta=delta,
                   state={k:a.get(k) for k in (*expected,"adaptive_services",
                       "adaptive_reason","adaptive_warning","usb_audio.capture.enabled",
                       "usb_audio.playback.enabled")},
                   cpu1=r["cpu1_scheduled_percent"],
                   cpu1_work=r.get("cpu1_outside_dispatcher_percent"))
        # ALNK can preempt TIMER5. Existing firmware counters exclude
        # nested audio time. T4 is 24 MHz (hardware/bsp/fm1_time.h).
        duration = r["capture_ticks"] / r["ticks_per_second"]
        if duration:
            row["irq_load_pct"] = {k: round(((a[k]-b[k]) & 0xffffffff) / (240000*duration), 3)
                                   for k in ("cpu_audio_ticks", "cpu_timer_ticks") if k in a and k in b}
        row["schedule"] = {k: [b[k], a[k]] for k in (
            "foreground_max_ticks", "nam_lane.split", "usb_fault_hold", "usb_capture_stalls",
            "usb_batch.cpu0_batches", "usb_batch.cpu1_batches", "usb_audio.capture.epoch",
            "usb_audio.capture.step", "usb_audio.capture.phase", "usb_audio.clock.observed_frames",
            "usb_audio.clock.observed_ms") if k in a and k in b}
        check(r)
        assert not a.get("usb_fault_hold", 0), "USB isolated during qualification"
        assert not proc.returncode, "simulator failed"
        assert r["last_dma_frames"] == r["peak_dma_frames"] == dma, "DMA changed"
        assert all(a.get(k)==v for k,v in expected.items()), "routing/graph mismatch"
        assert all(delta.get(k,0)==0 for k in keys if k!="nam_lane.jobs"), "XRUN/DSP fault"
        if names: assert delta.get("nam_lane.jobs",0)>0, "no NAM jobs"
        if graph=="nam-cab": assert a["spl.bound"] and not a["spl.long_on"], "CAB Short not bound"
        u=r["usb"]
        if cap: assert u["rate"]==rate and u["packets"]>0 and not u["underruns"], "capture failed"
        if play: assert u["out_packets"]>0 and not u["out_lost"], "playback failed"
        if extended and cap:
            import wave, array, sys
            with wave.open(str(dest/"usb.wav"),"rb") as w:
                assert (w.getnchannels(),w.getsampwidth(),w.getframerate())==(2,2,rate)
                samples=array.array("h",w.readframes(w.getnframes()))
                if sys.byteorder!="little": samples.byteswap()
            left,right=samples[0::2],samples[1::2]
            assert len(left)>=rate*9, "incomplete capture"
            assert max(map(abs,left))>32 and max(map(abs,right))>32, "silent channel"
            assert left!=right, "unexpected identical stereo channels"
            row["pcm_peaks"]=[max(map(abs,left)),max(map(abs,right))]
            # The input is periodic at exactly one second; fit independent
            # sine/cosine components so latency cannot masquerade as distortion.
            # Ignore startup and the live scene switch. A one-second analysis
            # window detects swaps, leakage, clipping and dropped samples.
            import math
            def amplitude(channel, hz):
                start=rate*3
                data=channel[start:start+rate]
                assert len(data)==rate
                c=sum(x*math.cos(2*math.pi*hz*i/rate) for i,x in enumerate(data))
                s=sum(x*math.sin(2*math.pi*hz*i/rate) for i,x in enumerate(data))
                return 2*math.hypot(c,s)/rate
            a137,a431,a277=(amplitude(left,h) for h in (137,431,277))
            # ASRC clock servo and filter cause small deviations from the
            # raw reference. This is a conservative spectral gate, not a
            # sample-exact comparison; exact packing is checked by m7-test.
            assert abs(a137-4500)<450, ("DI fundamental",a137)
            assert abs(a431-1200)<180, ("DI second tone",a431)
            assert a277<45, ("DI right input leakage",a277)
            row["di_spectral"]={"137Hz":a137,"431Hz":a431,"277Hz":a277}
            row["wet_spectral"]={str(h):amplitude(right,h) for h in (137,431,277)}
            # WET equivalence to the physical signal needs an independently
            # timed pre-monitor/pre-Master reference; do not claim it here.
        row["passed"]=True
    except (AssertionError, KeyError, OSError, ValueError) as e:
        row["error"]=str(e) or "strict assertion failed"
        if not (dest / "report.json").exists(): row["log"]=proc.stdout[-2500:]
    print("USB MATRIX:", json.dumps(row), flush=True)
    return row

def compare_capture(firmware, root, rows):
    # Same firmware and DI, independently booted legacy and persisted
    # Flex routes. No host return enters either reference signal.
    for rate in (44100,48000):
        for graph in ("dry","nam-cab"):
            case=(graph,16,rate,"capture",3)
            reference=run(firmware,root,case)
            flex=run(firmware,root,case,flex=0xb8)
            rows.extend([reference,flex])
            if reference["passed"] and flex["passed"]:
                def pcm(row):
                    return (root/row["case"]/"usb.wav").read_bytes()
                legacy, routed = pcm(reference), pcm(flex)
                # Hold the journal and boot history constant as a second
                # independent gate. The first-boot comparison remains strict.
                control=run(firmware,root,case,flex=0x38)
                rows.append(control)
                if control["passed"]:
                    data=pcm(control)
                    control["comparison"]={
                        "matches_legacy_usb": data==legacy,
                        "matches_flex_usb": data==routed,
                        "matches_legacy_analog": control["output"]==reference["output"],
                        "matches_flex_analog": control["output"]==flex["output"]}
                    print("USB MID2 CONTROL:", control["case"], json.dumps(control["comparison"]), flush=True)
                    if data!=routed or control["output"]!=flex["output"]:
                        control.update(passed=False,error="same-journal DI + WET mismatch")
                if reference["output"]!=flex["output"] or legacy!=routed:
                    flex.update(passed=False,error="DI + Output differs from legacy DI + WET")
                    import wave, io, struct
                    def channels(blob):
                        with wave.open(io.BytesIO(blob), "rb") as wav:
                            assert (wav.getnchannels(), wav.getsampwidth(), wav.getframerate()) == (2, 2, rate)
                            return list(struct.iter_unpack("<hh", wav.readframes(wav.getnframes())))
                    a, b = channels(legacy), channels(routed)
                    diff = {"case": flex["case"], "frames": [len(a), len(b)],
                            "analog_equal": reference["output"] == flex["output"],
                            "wav_equal": legacy == routed}
                    for ch, label in enumerate(("di", "wet")):
                        changes = [(i, x[ch], y[ch]) for i, (x, y) in enumerate(zip(a, b))
                                   if x[ch] != y[ch]]
                        diff[label] = {"first_frame_legacy_flex": changes[0] if changes else None,
                                       "different_common_frames": len(changes),
                                       "peak_delta": max((abs(x-y) for _, x, y in changes), default=0)}
                    flex["comparison"] = diff
                    print("USB PCM DIFFERENCE:", json.dumps(diff), flush=True)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware",type=Path)
    parser.add_argument("out",type=Path)
    args=parser.parse_args()
    root=args.out.resolve()
    root.mkdir(parents=True,exist_ok=True)
    # First pass: both rates and every DMA, plus independent direction controls.
    cases=[]
    for dma in (8,16,32):
        cases.append(("nam",dma,48000,"off",0))
        for rate in (44100,48000):
            cases.extend([("dry",dma,rate,"duplex",2),
                          ("nam",dma,rate,"capture",2),
                          ("nam",dma,rate,"playback",0),
                          ("nam",dma,rate,"duplex",2),
                          ("nam-cab",dma,rate,"duplex",2),
                          ("nam-cab",dma,rate,"duplex",3)])
    # Extended cases use the already qualified DMA16 path at both host rates.
    (root/"extended").mkdir(exist_ok=True)
    extended_cases=[(g,16,r,"duplex",3) for r in (44100,48000)
                    for g in ("nam-cab","nam-cab-live")]
    # Avoid competing for the shared simulator build on first invocation.
    rows=[run(args.firmware.resolve(),root,cases[0])]
    with ThreadPoolExecutor(max_workers=2) as pool:
        rows.extend(pool.map(lambda c:run(args.firmware.resolve(),root,c),cases[1:]))
    with ThreadPoolExecutor(max_workers=2) as pool:
        rows.extend(pool.map(lambda c:run(args.firmware.resolve(),root/"extended",c,extended=True),extended_cases))
    compare_capture(args.firmware.resolve(), root, rows)
    (root/"matrix.json").write_text(json.dumps(rows,indent=2))
    print("USB MATRIX SUMMARY:",sum(r["passed"] for r in rows),"/",len(rows),flush=True)
    if not all(r["passed"] for r in rows): raise SystemExit(1)

if __name__=="__main__":
    main()
