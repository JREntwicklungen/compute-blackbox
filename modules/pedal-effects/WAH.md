# WAH v1

Mono MOD, 48 kHz, ABI 1.6. Auto insert uses DYNAMICS, after an existing
gate and before drives and amps in a sorted chain. A manual move overrides it.
Learn an expression CC on PEDAL. For a downward envelope start near the toe.
Depth 100 sweeps the full travel from PEDAL 0. Higher PEDAL offsets the sweep
upward and clips it at the toe. The oscillator keeps phase at zero depth.
The linked envelope sees only RAW INPUT. DRY MIX sees the local mono input.

Keep the slot enabled for the local right switch. Like REPEAT, the package
claims the switch with hidden native HOLD. FOOT LATCH defaults on, starts
active and toggles on each press. Off passes the original stereo input
except while held. The local bypass crossfade takes 128 frames. The host
still owns scene bypass, cancellation and tap priority.

## Model references

Values below are measured from the host impulse response at PEDAL 0/50/100.
Q here is peak frequency divided by the full width 3 dB below that peak.
It can differ from pole Q when the numerator mixes in other paths.

| Model | Peak Hz | Q | Peak dB |
|---|---|---|---|
| CRY | 450 / 999 / 2216 | 8.04 / 4.02 / 2.04 | 15.56 / 14.32 / 12.87 |
| VOX | 450 / 749 / 1599 | 12.29 / 7.57 / 3.65 | 19.08 / 18.16 / 17.66 |
| WH10 | 305 / 758 / 2373 | 6.01 / 3.07 / 2.04 | 14.93 / 14.90 / 14.59 |
| BASS | 180 / 569 / 1800 | 1.22 / 2.27 / 3.79 | 5 / 8.5 / 12 |

- CRY uses the GCB-95 pole fit from [Smith, §4.1](https://lac.linuxaudio.org/2008/download/papers/22.pdf)
  with a locally chosen peak curve. [ElectroSmash](https://electrosmash.com/posts/crybaby-gcb-95-analysis/)
  reports a shorter 450–1600 Hz sweep. [Faust](https://faustlibraries.grame.fr/libs/vaeffects/#vecrybaby)
  informed the travel limits. All four models use the SDK trapezoidal SVF.
- VOX uses the [V847 schematic and sweep](https://electrosmash.mas-effects.com/pdf/ElectroSmash%20-%20Vox%20V847%20Analysis.pdf).
  AC assumptions are ideal source, open load, hybrid-pi beta 300, gm 12/9 mS,
  500 mH with 25 ohms series loss. Fit the 240 Hz input high-pass and
  mixed SVF outputs to the circuit. Matching peak frequency at five positions
  gives 0.12–0.15 dB RMS magnitude error over 100–6000 Hz on a log grid.
  Electrical pot fractions were approximately .098/.466/.732/.890/.970.
  This compares shapes at matched centers, without validating pot taper.
- WH10 uses the [v2 schematic](https://schematicsonline.com/wp-content/uploads/2022/11/Ibanez-WH-10-Wah_v2.pdf)
  in [GTR](https://www.hoshinogakki.co.jp/pdf/ibanez/manual/en/electronics/WH10V3.pdf).
  Ideal U1B, two 12 nF capacitors, log interpolation of the ganged resistances.
  The denominator is 1/Ri + 1/R5 + 2sC + s²C²Rf, numerator −sC Rf/Ri.
  Approximate the midpoint DEPTH summer and its 47 pF feedback rolloff.
- BASS uses [105Q](https://www.jimdunlop.com/content/manuals/105Q.pdf)
  center endpoints and the published 7 dB gain rise. Subtracting the full
  20 dB boost is a voicing assumption. The Q law and unity through path
  are approximations. At 41 Hz the gain spans 0 to +0.13 dB.

## Detector and checks

Attack is 2 ms. DECAY is the release time constant, 40–800 ms in 5 ms
steps. Tested eight settings on isolated FreePats CC0 notes, [FSBS direct](https://github.com/freepats/electric-guitar-FSBS-direct/tree/4c1d54601836c3e1a262b0bb0f3dea0c0a881ad3)
bridge A2 normal/soft and B3, [Yamaha RBX](https://github.com/freepats/electric-bass-YR/tree/8dcb7ea9116f417273ef8c030d15e7b3aa654301)
finger E. Set the first 100 ms to −18 dBFS RMS, then mute.
At ENV +50 the 150 ms default leaves 28–40% travel after 250 ms
and 7–12% after 500 ms. At 40 ms the pedal has almost closed by 250 ms.
At 800 ms all four notes still hold over half travel after 500 ms.
These are offline tests. Hardware and listening acceptance remain open.

Run from the root with a matching FWSC and ELF under build/m12-unified.

```sh
make build/modules/pedal-effects/wah.llfx
python3 tests/wah.py build/modules/pedal-effects/wah.llfx
python3 tests/wah_strict.py build/m12-unified/*.fwsc build/modules/pedal-effects/wah.llfx
```
