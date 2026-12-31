# NEBELMASCHINE

NEBELMASCHINE turns a rolling mono recording into a stereo cloud of up to 48 overlapping grains. Every grain has its own duration, read position, direction, glide and pan.

Choose **Reverb → NEBELMASCHINE** in the [editor library](https://alexknip-volgastimme.github.io/compute-blackbox/editor.html#library) or press **REV** on the pedal. The [v19 package](../../../web/modules/pedal-effects-v1/nebelmaschine.llfx) is also in the Basic Pack.

Version 19 reduces the cost of mixing dense clouds. It keeps the same 48-voice limit and DENSITY range as v18. Existing v18 presets, scenes, MIDI assignments and footswitch settings load without conversion. The module retains ID `0x4E45424C`, category REV, ABI 1.5, UI 2 and the same control positions in its 32-byte snapshot.

Version 8 introduced the 32-byte LLFX snapshot and requires COMPUTE `m8-snapshot32-02` or later. Recreate NEBEL slots and settings when migrating from versions before v8.

## Controls

| LCD control | Action |
|---|---|
| GRAIN SIZE, SIZE VAR | Set nominal duration from 10 to 1000 ms and its per-grain variation from 0 to 100%. At 100%, each grain draws a duration from half to twice the nominal size before applying the history limit. |
| DENSITY, SHAPE | In FREE mode, aim for 1–48 simultaneous grains. The launch rate adapts to measured grain duration, including variation and trajectory clipping. Shape runs from a plucked attack through a smooth bell at 50 to a flat top with tapered edges at 100. A full pool skips the next launch. |
| PITCH, SPREAD, SCALE, REVERSE | Transpose by −24 to +24 semitones. Spread scatters each grain around that interval. Free spread reaches ±12 semitones. Octaves, fifths, major, minor and pentatonic choose intervals over up to two octaves each way. Reverse sets the percentage of grains that run backwards. |
| POSITION, SPRAY, SCAN | Position chooses 20–1300 ms of lookback. Spray adds a random 0–1000 ms. The read path stays inside the recorded loop. Frozen Scan moves the read position backward or forward by up to one second per second. STILL parks it. |
| FREEZE, FOOT MODE, HOLD | Freeze stops writes to the history, including feedback. Set it directly, learn it to a MIDI CC, or assign a footswitch. HOLD assigns the right switch. MOMENTARY freezes while held. LATCH toggles on each press. A manually selected FROZEN keeps the loop frozen after foot release. In Presets Mode, the assigned switch controls Freeze and an unassigned short tap navigates presets. On m8-live-feet-01 and later, a short release in Live Mode also navigates scenes. Hold both switches for the tuner. |
| MOTION RATE, MOTION DEP, GLIDE | A 0.02–5 Hz wave moves each new grain's position by up to ±200 ms and pitch by up to ±0.3 semitone. Glide sweeps each grain up or down by as much as an octave over its life. |
| TONE, FEEDBACK, DRY, WET | Tone shapes the wet output from dark through open at 50 to a high-passed cloud. Feedback rises from decay through long regeneration to a growing cloud and self-sustain. Dry and Wet independently scale the direct input and granular output from mute and −60 to +6 dB. Both default to −2 dB. |
| WIDTH | Each grain gets its own equal-power pan. Zero centers all grains. Maximum spreads launches across the stereo field. |
| SYNC, RHYTHM | FREE uses Density. Rhythm moves from irregular cloud spacing to an even pulse. Sync selects a whole, half, quarter, eighth, sixteenth or thirty-second note, including triplet (T) and dotted (D) variants. Each division follows preset or MIDI-derived Master BPM. The launch clock keeps its local phase. |

## Processing and resources

The 48 kHz stereo dry path uses the current sample. The wet path records 24 kHz mono PCM16 and uses linear interpolation for history and the grain window. The mixer walks a contiguous array of sounding grains. When a grain ends, the last grain fills its place, preserving v14's summation order. The envelope phase marks the last sample, which removes the per-sample lifetime update. Smoothed envelope power sets the gain of the stereo cloud with a floor on the power estimate to preserve sparse grain fades.

The launch routine caches the glide ratio and maximum initial read rate when GLIDE changes. A DENSITY-only edit or tempo change updates the launch clock without recalculating the other coefficients. Running grains retain their original pitch trajectory.

Feedback recirculates that normalized cloud before Tone, Dry and Wet. A 66 Hz high-pass blocks DC and low-frequency buildup. The loop gain rises to 2.66 before losses from stereo summing, filtering and the granular reads. A cubic saturator limits the recirculated signal to 75% of PCM16 full scale. Each new grain reads the colored signal from history. Freeze parks the write head. The existing voices continue, seam-crossing grains taper locally, and recording resumes across a 128-sample blend at 24 kHz.

The PI32v2 mixer reads four pairs of words per voice. Position and phase advance together. A constant, recorder-safe trajectory stores the signed Q16 step at launch. A Freeze transition moves all such sounding voices to the guarded path until they finish. GLIDE always uses that path. The extra PCM16 element at the end of the history mirrors sample zero. This keeps interpolation contiguous across wrap. Energy is accumulated on the wet ticks where normalization consumes it, once every eight ticks.

| Resource | v18 | v19 |
|---|---:|---:|
| Maximum voices | 48 | 48 |
| Private state, bytes | 67,596 | 67,584 |
| Mono history, samples | 32,768 | 32,768 + mirror |
| LLFX package, bytes | 7,754 | 7,268 |
| PI32 text, bytes | 5,628 | 5,142 |
| Maximum observed module stack, bytes | 120 | 132 |
| Extra buffered frames | 0 | 0 |

The slot runs synchronously on CPU0. Each wet tick feeds the next recording through the feedback path. The PI32 loop keeps the stereo sums and power in registers and completes all grains before the next write.

At 758 ms, DENSITY 46 and GLIDE 0, the warmed DMA8 entry averaged 11,451 instructions per call in v18 and 8,719 in v19. The steady maximum fell from 12,668 to 9,705. GLIDE +12 saved 11.7% on average. Heavy graphs still missed deadlines in some strict simulations. Run the paired test below to measure the effect on a specific preset.

## Rebuild and verification

From the repository root, run the following commands on x86-64 Linux. The first command installs the pinned JieLi toolchain. The SDK checks the native entry, relocation-free text, packed controls and CRC.

```sh
sh tools/setup-toolchain.sh
make nebelmaschine
cmp build/modules/pedal-effects/nebelmaschine.llfx web/modules/pedal-effects-v1/nebelmaschine.llfx
make nebelmaschine-test nebelmaschine-host-test
python3 tests/nebelmaschine_profile.py > build/nebel-profile.csv
```

The DSP test compares packaged PI32 against host C at DMA8–128, checks that the pool reaches 48 voices, and covers overlap, regeneration, Dry/Wet isolation, Freeze and tempo divisions. The host model covers editing all 24 LCD parameters through UI 2 and SETUP, MIDI learn, micro presets, Flash preset recall and the chain with POLYPITCH, CAB IR and SCHWARZLOCH.

The profile test checks PCM and active voice counts against the [archived v18 package](../../../archive/llfx/nebelmaschine/nebelmaschine-v18.llfx). Use `--quick` to skip the sweep and secondary presets.

For strict simulation, build the matching Legacy ELF locally and run the warmed dense patch. Use `nebelmaschine.json` for the separate control and footswitch stress test.

```sh
sh tools/build.sh m12-unified
make nebelmaschine
COMPUMULATOR_PI32=probe tools/compumulator.sh run --mode strict \
  --firmware build/m12-unified/*-BlackBox.fwsc \
  --scenario tools/compumulator/scenarios/nebel-dense.json --dma 8
```

## Source and license

Derived from NEBULA's granular core by the NEBULA and OpenPocket contributors, distributed under GPL-3.0-only. The November 2026 COMPUTE port changes the sample rates, memory layout, voice cap, window generation, routing and control interface. The amp and reverb are separate COMPUTE modules. [Upstream engine](https://github.com/isod89/pocket-nebula/tree/ae88e19f9cd84d693ef21ba43e204db8e92eef9a/firmware/apps/nebula) · [Upstream notices](https://github.com/isod89/pocket-nebula/blob/ae88e19f9cd84d693ef21ba43e204db8e92eef9a/NOTICE.md) · [GPL v3](../../../LICENSE)
