# DARK GLASS

Mono Drive (FX), 48 kHz, ID `0x44474c31`. Synchronous CPU0, existing
ABI 1.6, 16-byte snapshot. Bytes 0–11 follow the manifest in order.
UI 4 supplies the four main dials, centered EQ dials and MORE switches.
The [v4 package](../../../web/modules/pedal-effects-v1/dark-glass.llfx) has SHA-256
`b1efa05d22d4a60ca5bf3dcf92ba09964f2e4167c247a447221f8f5e86968edd`.

## v4 output level

The final trim changes from 0.452 to 0.322 (−2.946 dB) after limiting.
It scales the whole output, including BLEND 0. DRIVE, the CMOS feedback
loop, wet LEVEL, EQ and VOLUME taper are unchanged. Existing snapshots
keep their values. VOLUME 70 approximates the old output at 50.

Factory settings on the full [SDK stimulus](../../../tests/gain_staging.py)
(−18 dBFS RMS, 24576 frames, 48 kHz). Host values precede device Master.
The [regression](verify.py) targets the midpoint in dB of the two pedals.

| LLFX | RMS dBFS | Peak dBFS |
|---|---:|---:|
| HEAVY METAL v5, LEVEL 63 | −21.67 | −18.31 |
| BLUES DRIVER v4, Level 50 | −22.47 | −16.35 |
| DARK GLASS v3, VOLUME 50 | −19.12 | −9.93 |
| DARK GLASS v4, VOLUME 50 | −22.07 | −12.87 |

COMPUMULATOR strict on COMPUTE 0.9.6 at 360 MHz, FIXED DMA8, measured
−3.67, −4.47, −1.12 and −4.07 dB respectively relative to the empty
chain. Peaks vary with dynamics and BLEND. The analog output level
cannot be inferred from the uncalibrated NAM files. At the NO CAB
settings, 50 Hz–8 kHz magnitude MAE without normalization changed from
2.30 to 2.08 dB. At the estimated Sol settings it increased from 5.22
to 8.17 dB. Phase and compression thresholds are unchanged.

## v3 preamp gain

The [v3 package](https://github.com/alexknip-volgastimme/compute-blackbox/blob/82aa784b1b8317674cd5171b2de8703427aeb9dd/web/modules/pedal-effects-v1/dark-glass.llfx) has SHA-256
`fea3010632a0f66ecd9602939ad9b93d82e19aca576814fc4dfb83aa39b54e38`.

The previous J201 reduction dropped a loaded-drain zero and cancelled the
bootstrap zero against an assumed C2 pole. Both drawings specify 1 nF.
The new reduction preserves the 144.69 Hz input pole and 14.47 Hz zero.
With frequency in Hz, the remaining closely spaced factors reduce to one
zero at 219.22 × 259.78 / 283.61 = 200.80 Hz. This keeps both asymptotes
and uses the same states. The TL072 still spans 4.16× to 77.74× at low
frequency. The intermediate reverse-log pot taper remains an estimate.

Small-signal gain from input to TL072 output in dB, DRIVE 50, ATTACK FLAT.
Use `rg=21.175k` in [the AC fixture](black-mirror.cir). The host
[regression](verify.py) checks this node before GRUNT, CMOS and mixing.

| Hz | v2 | v3 | Nominal SPICE |
|---:|---:|---:|---:|
| 40 | −7.18 | −1.77 | −1.81 |
| 110 | 5.86 | 9.81 | 9.75 |
| 220 | 14.02 | 16.37 | 16.27 |
| 1000 | 24.37 | 24.59 | 24.55 |

With the NO CAB settings below, 1 dB fundamental compression at 110 Hz
moved from −33 to −37 dBFS peak (capture −39). Sweep −54 to −2 dBFS in
2 dB steps, interpolate against mean gain from −50 to −44 dBFS. The
captures lack calibrated input dBu. Using the five levels below, NO CAB
50 Hz–8 kHz magnitude / phase MAE changed from 3.08 dB / 9.96° to
2.30 dB / 6.93°. Sol at estimated settings changed from 4.12 dB / 12.28°
to 5.22 dB / 8.88°. The 30 Hz NO CAB cancellation at −12 dBFS remains
unmatched. These are capture comparisons, not physical measurements.

Post-limiter trim fell 1.63 dB, including at BLEND 0. Default strict chord
RMS is −31.175 dBFS vs −31.168 in v2. Both 0.9.6 profiles passed all
18 COMPUMULATOR cases at FIXED DMA8 / 360 MHz. Default DSP is 12.85 pp
on each, peak IRQ 31.52 µs. The default comparison allowed 0.04 pp CPU0
and 0.01 µs peak locally for signal-dependent clipping. Scene bypass
peak rose from 41.02 to 52.26 µs. Worst slack across all chains is
66.94 µs. Package, state and delay remain 5362 B, 428 B and three frames.

## v2 CPU optimization

The [v2 package](https://github.com/alexknip-volgastimme/compute-blackbox/blob/0b6271a52b226566bbf6ccd00024cd7832ae9afc/web/modules/pedal-effects-v1/dark-glass.llfx) has SHA-256
`680288bb529b3c0ee7bb79fcc9fee1c07436c4708025c1d81675644438c62d1d`.

The halfband cascades share delay history. The CMOS integrator can use
one region for both quadrature points and the endpoint when both ends
of the interval share that region. Crossings still evaluate each point.
Settled gains skip the ramp ticks and the Baxandall stage caches three
coefficients. The 96 kHz signal path and three-frame delay are unchanged.

[Paired COMPUMULATOR runs](v2.csv) use the v1 strict setup below on
COMPUTE 0.9.6. CPU deltas subtract the same empty-chain duty per profile.
All 18 v2 cases completed at FIXED DMA8 without drops or missed deadlines.

| Default at 360 MHz | v1 | v2 |
|---|---:|---:|
| CPU0 increase in pp, Legacy / Modern | 14.88 / 14.89 | 12.82 / 12.84 |
| Peak IRQ | 35.14 µs | 31.51 µs |
| Image + state before alignment | 5434 + 472 B | 5362 + 428 B |
| Sampled CPU0 IRQ stack | 1036 B | 1040 B |

Minimum slack across all cases rose from 64.73 to 67.53 µs. With NAM-DUAL
and archived CAB2, the firmware moved the NAM split from 8 to 9. Legacy
CPU0 rose from 53.25% to 54.48% and peak IRQ from 96.39 to 98.70 µs.
CPU1 fell from 58.42% to 55.31%. With NAM-DUAL alone, sampled IRQ stack
rose from 1208 to 1332 B. Standalone CPU1 scheduled time rose by 0.011 pp,
all in the dispatcher. The exact-PCM comparison used a local 0.02 pp
allowance for this counter only. Repository budgets are unchanged.

Identical control blocks produced identical PCM over 196608 PI32 and
3145728 host frames at 2×, including eight- and sixteen-frame blocks
and repeated parameter edits. Sixteen of 18 full firmware captures matched
bit for bit. In both MIDI runs, CC74 value 0 at frame 4700 took effect
48 frames earlier in v2. Delaying only that event to frame 4748 restored
the v1 PCM hash on both profiles. No MIDI timing compensation is in the
module. These measurements cover the emulator and host only.

## v1 reference

The [v1 package](https://github.com/alexknip-volgastimme/compute-blackbox/blob/f6d315de059d00a65d29a304e0ac44b0b2ecca19/web/modules/pedal-effects-v1/dark-glass.llfx) has SHA-256
`7c0701fa93d7445ebd6816891cc3d99e8e20b72a4771ff4ba0e623ddc34bf380`.

## Circuit and approximations

[Black Mirror VII, p. 9](https://pcbguitarmania.com/wp-content/uploads/2022/07/Black-Mirror-VII-1.6v-Building-Docs.pdf#page=9)
provides the component references in [the DSP](../../../modules/pedal-effects/dark-glass.c)
and [ngspice fixture](black-mirror.cir). The related
[Maelstrom, p. 8](https://aionfx.com/app/files/docs/maelstrom_documentation.pdf#page=8)
has a different voicing. Use 330 kΩ / 220 pF for inverter feedback here
instead of its 470 kΩ / 22 pF. The model approximates device spread and
the two clone schematics cannot establish exact factory part values.

Run `ngspice -b black-mirror.cir` in a scratch directory with a copy of the
fixture. It writes nominal complex AC sweeps and a 110 Hz transient. At
8.7 V, ngspice 44.2 gives J201 source 0.383 V, drain 4.727 V and CMOS
balance 3.588 V. The sum of MOS transconductances divided by total drain
conductance gives 19.5 open-loop gain. The LLFX uses these operating points,
asymmetric knees and trapezoidal capacitor updates. The inverter audio uses
RED LLAMA's two-point interval integration. Its feedback uses the instantaneous
endpoint. The shared halfband allpasses surround the TL072 limiter, GRUNT
network (4.7 / 51.7 / 224.7 nF) and CD4049UBE. ATTACK changes C8 loading
before gain. Nonlinear J201 drain swing precedes the first passive bridge.
The post-clip bridge and two loaded Sallen-Key stages retain the phase
rotation that creates cancellations at intermediate BLEND.

The dry signal starts at the slot input and shares C1. A matched allpass
product and fractional delays account for the digital filter and quadrature
delay while retaining the analog branch phase difference. At 2×, the
low-frequency digital delay in frames is 2.31624 + 0.25 + 0.43376.
LEVEL scales only wet. The blended signal feeds a coupled Baxandall solve
and two bridged mid sections with wiper-dependent damping, then output
swing and VOLUME. Gains ramp over 64 frames. Circuit parameters move
along a cubic curve over 128 updates spaced eight frames apart.

The following are effective values in the reduced model.

* The v1 and v2 reduction assumed 10 nF for C2. See the v3 correction above.
* C33 uses the 2.2 nF BOM reading. The 22 nF drawing gives a 339 Hz peak in
  the AC fixture versus 1072 Hz at 2.2 nF. The mid sections preserve the
  10:1 capacitor ratio and retune the centers to the switch labels.
* C21 uses 150 nF, C28/C29 about 5.44 nF. Nominal values are 100 and 10 nF.
  The calibrated end stops measure −11.83/+11.83 dB at 100 Hz,
  −12.24/+11.89 dB at 5 kHz and approximately ±11.96 dB at each of
  250/500/1000 and 1500/3000 Hz. See the [EQ trace](https://www.talkbass.com/attachments/b7keq-png.2309035/)
  and [B7K controls](https://www.darkglass.com/pages/microtubes-b7k-manual).

The [blend plot](https://www.talkbass.com/attachments/b7kblend-png.2309036/)
does not identify every setting or the input level. An illustrative fit
to a wet-heavy trace uses DRIVE/BLEND/LEVEL 0/84/53, THIN/FLAT, neutral EQ
and 0.08 FS peak. Divide by the modeled dry response and restore the
graph's dry baseline. At 24 manually read points from 40 Hz to 15 kHz the
mean absolute deviations are about 1.43 dB and 20° wrapped. The model
reaches +3.6 dB at 2.5 kHz and −16.1 dB at 7 kHz. Phase at 1 kHz is
+62° versus about +41°. This fit only checks the shape of the blend.

## v1 and v2 private reference measurements

Run `python3 docs/evidence/dark-glass/verify.py` from the repository root
with NumPy and a host C compiler. It checks both rates, mono output,
branch isolation, control extremes, EQ, edit discontinuities, settling,
B0 and folded energy. To repeat the optional measurements, add
`--captures DIR --profiler PATH` with the eight local A2-Full 48 kHz
files and the built drive-profiler multicapture reference bridge
(`01054a6e6877d9c0e4460aec2c01668b04f9ad99`, NeuralAmpModelerCore
`98e6836298529c130241c3a54fc990a2c841f3ec`). No weights or recordings
are needed to build, install or run the LLFX.

Sources are the [bass pack](https://www.tone3000.com/tones/darkglass-b7k-bass-pack-5319),
[Ultra](https://www.tone3000.com/tones/darkglass-b7k-ultra--39351) and
[Sol](https://www.tone3000.com/tones/darkglass-b7k-91573). The files lack
calibrated input dBu and complete knob metadata. Only NO CAB has an explicit
setting list. Per the [Ultra manual](https://www.darkglass.com/pages/microtubes-b7k-ultra-manual)
and [panel markings](https://cdn.shopify.com/s/files/1/0735/5065/9813/files/Darkglass-Microtubes-BK7-Ultra-Gal-1.png?v=1746206073),
UP means ATTACK FLAT and GRUNT FAT. Use 70/40/100/50, EQ 60/40/60/50,
250/3000 Hz. Sol positions come from a photo and are approximate. Other
profiles establish a range of responses without inferred knob labels.

At −24 dBFS peak, swing is half the peak-to-peak output at 110 Hz in dBFS.
THD includes H2–H10 relative to H1. IMD compares RSS at 550/630/790/870 Hz
to the 80/710 Hz fundamentals. Onset is RMS dBFS in the first 10 ms of a
decaying 100 Hz burst at the same stimulus origin, including capture delay.

| Capture or model | Swing | THD dB | IMD dB | Onset |
|---|---:|---:|---:|---:|
| Clean | −17.8 | −39.9 | −36.3 | −23.8 |
| Hard Rock | −9.7 | −17.3 | −30.7 | −11.1 |
| Djent | −9.9 | −23.7 | −36.4 | −51.4 |
| Distortion | −9.4 | −23.3 | −31.5 | −13.7 |
| Heavy | −6.8 | −13.6 | −33.1 | −41.5 |
| ULTRA | −8.9 | −25.6 | −53.2 | −15.8 |
| Sol | −7.4 | −19.5 | −37.5 | −11.6 |
| Ultra NO CAB | −14.7 | −24.0 | −41.5 | −19.6 |
| DARK GLASS at NO CAB settings | −10.6 | −26.4 | −52.3 | −16.1 |

At those settings H2/H3 are −46.7/−26.6 dBc versus −50.1/−24.2 dBc.
With BLEND and LEVEL at 100, other defaults and DRIVE 0/25/50/75/100,
110 Hz swing progresses through −20.3/−15.3/−8.5/−4.0/−2.7 dBFS.

The sweep measures the last 100 ms of each 200 ms sine at 23 frequencies
from 30 Hz to 15 kHz. For −52/−36/−24/−12/−6 dBFS peak, 50 Hz–8 kHz
H1 MAE versus NO CAB is 4.09/2.49/3.59/2.89/2.34 dB, mean 3.08 dB,
without gain normalization. Mean wrapped phase error is 9.96° after
removing a fixed fitted capture offset of 33.3 frames. Onset MAE is
2.64 dB. The 1× alternative gives 3.24 dB H1 MAE. With the estimated
Sol settings, 2× gives 4.12 dB H1 MAE and 12.28° phase MAE.

**Low B limitation.** At 30 Hz the five signed H1 errors versus NO CAB
are −2.7/−2.9/−1.4/+23.9/+1.3 dB. A separate one-second steady window
confirms the deep cancellation at −12 dBFS (−26.2 dB capture gain versus
−2.3 dB LLFX). At that input the deepest modeled cancellation over BLEND
is −9.6 dB near 26. The difference depends strongly on level. An output
notch fitted to this capture would compromise the other levels.

## v1 timing, memory and levels

[Strict matrix](strict.csv) on both recommended COMPUTE 0.9.6 images,
build `3e565ae0a852`, rebuilt byte-identically with `sh tools/build.sh m12-pair`.
COMPUMULATOR strict, 360 MHz, FIXED DMA8, 48 kHz, 1500 ms warmup,
13440 frames per case, impulse 2100000 at frame 128, first 12288 frames
of the SDK chord at frame 640. CPU is the increase in CPU0 IRQ duty over
the empty chain. Peak IRQ is absolute. Both profiles passed with zero
late, overwritten or masked blocks, DMA gaps, split drops and diagnostics
in the matrix. Timings are COMPUMULATOR estimates.

| Nonlinear rate | CPU pp Legacy / Modern | Default peak IRQ | Package | State | Digital delay |
|---|---:|---:|---:|---:|---:|
| 48 kHz | 10.70 / 10.71 | 29.48 µs | 5066 B | 328 B | 1 frame, 0.02083 ms |
| 96 kHz | 14.88 / 14.89 | 35.14 µs | 5434 B | 472 B | 3 frames, 0.06250 ms |

The 48 kHz lab build uses DG_OS=1, state 328 (340 for v2) and latency 1
in a temporary manifest. Both builds use interval integration. At DRIVE 100, BLEND and
LEVEL 100 and 0.125 FS peak, non-harmonic/harmonic energy at
997/1999/3001/7001 Hz falls from −40.9/−32.0/−25.2/−13.7 dB at 1× to
−64.2/−45.0/−40.4/−23.2 dB at 2×. This coherent FFT proxy includes
numerical residue. The shipped 2× version trades 4.18 pp for less folding.

One instance uses 5906 B of image plus state before pool alignment.
Sampled CPU0 IRQ stack is 1036 B (empty 684 B). First detected output
is frame 17 versus 16 empty, distinct from low-frequency group delay.
Hot selects full DRIVE, LEVEL and BLEND, FAT and BOOST. MIDI sweeps
CC74–81 through 127/0/64. Peak IRQ reaches 50.02 µs during edits.
Chain cases append archived CAB2 v1, current CABINET v5 or factory NAM-DUAL
in the listed order. Worst slack is 64.73 µs with NAM-DUAL and CABINET.

[Black Box calibration](../../../sdk/llfx/GAIN-STAGING.md) is 1.62 V peak
per FS. The full nominal SDK chord gives −19.14 dBFS RMS, −9.01 peak
before device Master. After Master on the strict excerpt, DARK GLASS and
RED LLAMA read −31.168 and −31.169 dBFS RMS with differing peaks.
Synthetic low B (30.87 Hz with harmonics) at 0.06/0.25/0.90 FS scale gives
−41.18/−29.15/−19.68 dBFS peaks after default device Master. With every
dial and switch at maximum the hottest peak is −6.45 dBFS. The graph
can exceed converter unity at high VOLUME, so preserve output headroom
when increasing device Master or driving a narrow downstream slot.

Panel encoder, USB edits, 916-byte definition, scene bypass and preset
recall passed in COMPUMULATOR. BLEND 73 persisted after saving and booting
the resulting NOR on both profiles. Explicit Flash writes masked two
blocks per save, with zero DMA gap frames. Chromium exercised eight knobs
and all four enum writes via modeled USB and BLE transports. Physical
ADC/DAC, radio behavior, IRQ timing and musical acceptance remain unmeasured.
