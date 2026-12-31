# USB hardware debugging handoff

Branch: feature/usb-hardware-debug. Base: 7ae591aca75d8fa91a36ca42d31b5bfba760a3b8 (full flexible routing prototype, host checks and both profile builds passed). Do not merge to main or publish Pages before physical qualification. Preserve feature/usb-flex-routing and feature/usb-resource-quick as independent references.

## Hardware blocker

On the installed DI/WET experimental firmware (source pinned at 3d58f0382d03517116b71a3c92a47a4760b15532, last firmware input 15379c727e0aac5333cd1ea542e03b8d80ce298f), with an audio application open the user reports extreme NAM stuttering and delayed device response, very high perceived latency without NAM, intermittent loss of analog stereo output, degraded NAM tone, effect toggles sometimes restore sound. Power cycle with USB disconnected restores analog audio; reconnecting USB reproduces failure. Exact stream activation, DMA setting, sample rate, hardware revision, DAW contribution and NAM tone equivalence after reboot are not yet established. Do not equate these observations with a proven CPU1 or ASRC root cause.

Engineering run 52773022341 passed, NAM admission 52773022496 passed, resource run 52795345262 passed; IRQ phase qualification 52764451205 failed. Pages installer 52795345272 succeeded but the device failed hardware acceptance. Flex branch builds 52794754735, host integration 52794754586 and contract 52794754566 passed; flex path is not yet user-selectable/persistent or physically tested.

## Work order

1. Reproduce/isolate against exact DI/WET revision and original upstream/main; distinguish USB attach vs alternate setting, capture/playback/duplex, NAM off/on, DMA8/16/32, live effect/scene changes, detach/reconnect, analog vs DAW latency. Compare original NAM USB guard, DMA IRQ changes, CPU0 ASRC fallback separately. Do not remove admission guards to force functionality.
2. Develop bounded low-overhead hardware diagnostics: DMA bank/IRQ/slack/fault, CPU1 jobs/deadlines, USB alt settings, ASRC worker path, queue depth/overrun/underrun, clock, recover, mute reason, rearm. Provide user reproducible test and export. Verify clean analog signal and NAM quality, then USB latency/capture/playback/duplex. Preserve PCM exactness and model weights.
3. Stabilize shared audio foundation first, then qualify flex path in this same branch. Retain two capture selectors (DI/Send/Output/Post Gate), same source stereo L/R otherwise L/L, return stereo/L/R/off, USBMASCHINE preset position and scene activation, shared Pre/Post fallback, 128-sample fallback ramp. Global config byte bit7 opt-in, bits0..1 CH1, 2..3 CH2, 4..5 return, 6 fallback. No preset format changes or additional USB channels. Test actual callback and hardware including no-owner fallback, return absence/digital silence, feedback prevention, graph/scene transitions, reamp/tuner, active gate, recovery.
4. Only after stability, finish global persistence (existing MIDI/EQ journal in firmware/usb/update.h; preserve through compaction/reset/other global writes, power cut and older reader), menu/editor/protocol, native resource qualification for Legacy and Modern, and physical acceptance. Budget estimates for flex are provisional, not measured.

## Constraints / tests

Use CC=clang and pinned Jieli toolchain; run host suite make --old-file=web/modules/pedal-effects-v1/NAM-DUAL.llfx m8-test, routing contract, Quick Build m12-pair, resource compare with original baseline. Check CI after each step; no weakened thresholds, no model approximation. Long Engineering/phase checks and real hardware acceptance required before any release. The diagnostic branch runs host/contract and resource workflows, with Quick Build already covering feature/** firmware changes. No Pages permission or workflow added. Work in small commits, do not modify main or existing published installer, ask only for indispensable hardware measurements. Record confirmed causes separately from hypotheses and distinguish modeled vs measured behavior. 

## Debug findings from the hardware branch

The owner reports that an audio application must already be open for the
failure. This shifts the first measurement to endpoint negotiation. The
direction and time of SET_INTERFACE, USB rate, DMA profile, host monitoring
and any electrical contribution are still unknown. No physical acceptance
has taken place. See [the German bench procedure](USB-PRAXISTEST.md).

### Findings from the code and deterministic tests

* ALNK runs on CPU0 at priority 3. TIMER5 runs at priority 2 every 500 µs.
  EP0 admits alternate settings before the foreground commits services.
  EP4 and ASRC then run in TIMER5. A cable alone does not start the FIR.
  XIP latency, critical sections and actual CPU1 completion time still need
  measurement. The second bank check in 15379c7 tests the pending partner.
  The current half was already validated against the same snapshot. No
  evidence warrants removing the checks or changing IRQ priorities.
* A full input ring previously dropped new frames without requiring a
  re-prime outside AUX. Overflow now requests a new epoch. TIMER5 disables
  the stream while resetting cursors and invalidates late worker publication.
  Ring sizes and thresholds are unchanged. At 48 kHz, 144 input frames
  represent 3 ms, and a 96-frame ready target represents 2 ms. Neither is
  an end-to-end latency measurement. The 512/256 frame capacities alone
  do not explain an arbitrarily long perceived delay.
* An ASRC job could still own CPU1 on the first slice of a NAM graph.
  The former owner check started too late. CPU1 is now reserved at commit.
  If USB already won the mailbox, NAM leaves the slice untouched until
  the job exits, without starting an unmatched prefix or spinning in ALNK.
  This can expose a short dry transition and must be auditioned. A real
  late suffix still follows the prior failure path. The synchronized FIR
  window, worker barriers, model weights, admission limits and CAB vetoes
  are unchanged. This race does not explain an already running NAM graph
  on its own.
* Flex previously allowed a direct playback echo from Output or Post Send
  during reamp. Input-side capture now precedes reamp. Flex tuner capture
  sends silence. A no-owner callback test feeds valid zero packets through
  the full ramp and verifies dry L/R after both endpoints disconnect twice.
* The host worker completes when the test advances it. The native USB
  matrix normally attaches at 2200 ms and starts measuring after 3200 ms.
  Counter deltas can miss faults during enumeration, and the USB model
  does not measure the analog amplifier, host buffer or DAW monitor.
  A direct host test now holds the mailbox across first NAM processing.
  Native fixtures seed a CRC-valid MID2 and compare independent boots with
  legacy DI+WET and Flex DI/Output at both rates with and without NAM/CAB.
  Both use the same DSP, so a shared DSP error can survive that comparison.

### Native regression evidence

All deltas use the same-profile main merge base. IRQ values in this table
are single-run emulator observations in µs. A successful package check
does not satisfy the zero-growth limits.

| Firmware input | App Δ bytes | BSS Δ bytes | CPU0 IRQ % Legacy / Modern | IRQ peak |
|---|---:|---:|---|---:|
| main | 0 | 0 | 1.88167 / 1.88167 | 7.5205 |
| 25179e5c baseline branch | +52 | +32 | 1.88253 / 1.88185 | 9.9458 / 9.9444 |
| 9f38b95c | +2696 | +32 | 1.99040 / 1.98658 | 10.3198 |
| 1a170456 | +2648 | +32 | 1.91723 / 1.91303 | 9.8990 |
| 80c3d3a1 | +2760 | +16 | 1.96016 / 1.96152 | 11.2434 |
| 6831a8ff | +2904 | +16 | 1.94682 / 1.95325 | 9.8990 |

The prototype's global byte had no writer, allowing native dead-code
elimination. Removing the 128-byte source buffer therefore does not imply
a 128-byte improvement vs main. At 1a170456 scheduled CPU1 changed by
−0.00578 / −0.00579 percentage points. CPU0 firmware rose from 5 to 6%.
These are idle comparisons, not Flex workload budgets.

The phase job uses pinned scripts from 8e5854c2 against HEAD, four identities
and five windows per layout. Worst control peaks were 22.8198 µs at
9f38b95c and 18.6490 µs at 1a170456. The matched original also exceeded
the fixed limit, reaching 12.6163 µs. All three failed. No thresholds
were adjusted. Layout and identity effects prevent attributing a single
peak delta to an instruction change.

### USB isolation in 6831a8ffb7df

With USB pinned, the prior foreground pressure path reported a warning
and left both streams running. At the third strike, a driver fault or a
measured deadline overrun now requests isolation when a USB direction
is actually processed outside reamp. Budget-only excursions do not arm
the latch. The next TIMER5 service disables both stream epochs, keeps
the host cadence with zero capture and discards OUT. The application must
close both directions to clear isolation. Existing DMA and NAM protections
remain for subsequent failures. SPL_STATS page 2 word 15 bit 31 reports
the latch. This is containment, not proof of the hardware root cause.
The host test injects pressure, checks both physical output buffers at
unity, verifies EP4 silence, closes each endpoint and reopens capture.
A host buffer check does not measure the DAC or amplifier.

Local macOS tests used Clang with Linux section attributes removed and
CLOCK_MONOTONIC substituted for CLOCK_MONOTONIC_RAW for the wet host
binary. Linux CI uses unmodified host flags and pinned Jieli tools.
The fault-injected journal harness exercises production CRC and record
logic, including legacy padding, simulated BLE settings and bond records,
MIDI and EQ compaction, failed read, torn append and factory reset.

[Quick Build](https://github.com/JREntwicklungen/compute-blackbox/actions/runs/52806202689),
[host](https://github.com/JREntwicklungen/compute-blackbox/actions/runs/52806202712)
and [contract](https://github.com/JREntwicklungen/compute-blackbox/actions/runs/52806202733)
passed on 6831a8ff. [Resource comparison](https://github.com/JREntwicklungen/compute-blackbox/actions/runs/52806202675)
failed on both profiles. 33,400 bytes of Flash remain. CPU0 firmware is
6% vs 5% and CPU1 scheduled changed by −0.00683 / −0.00681 percentage
points. [Engineering and phase checks](https://github.com/JREntwicklungen/compute-blackbox/actions/runs/52806202662)
run separately and cannot waive this failure. Do not deploy.

The additional AUX test opens capture first and playback first, suspends
with both directions negotiated, verifies raw analog samples in the
callback, resumes, changes rate between 44.1 and 48 kHz and closes one
direction at a time. Both sequences passed locally with Flex Return Off.
The test does not model actual interrupt preemption or DAW buffering.

[Phase ranking for 6831a8ff](https://github.com/JREntwicklungen/compute-blackbox/actions/runs/52806202662/job/163458068807)
failed. All 120 reports were present. The worst control peak was
14.8990 µs, versus 12.6163 µs on the original. The lowest candidate
maximum was 13.6490 µs with 32 bytes of panel padding. No candidate met
the limits. There were no PCM hash differences in those phase windows.
No linker padding was adopted.

Final [engineering job for 6831a8ff](https://github.com/JREntwicklungen/compute-blackbox/actions/runs/52806202662/job/163455968084)
completed with five failures (two timing comparisons, memory, both USB
matrices). Legacy and Modern each passed 49/51. All individual scenarios
passed before the cross-run equality check. All four analog hashes per
profile matched, but two of four USB WAV pairs per profile differed.
The previous log printed rows before comparison, so neither the affected
rates nor the magnitude or cause can be inferred. Subsequent runs report
frame counts and per-channel first difference and peak delta without
waiving byte equality. Do not equate this mismatch with the observed NAM stuttering.

### Diagnostic firmware 4bb13d1a8626 — blocked

The reported symptom is extreme NAM stuttering and delayed controls with
the audio app open. Host tests exercise endpoint reopening under isolation,
one playback read per reamp slice, shared fallback state and distinct
admission history for different Flex selections. Isolation keeps live host
intent for Flash interlocks while shedding DSP work. No NAM model change.

[Early PCM run](https://github.com/JREntwicklungen/compute-blackbox/actions/runs/52863960056)
verified both packages. Across both profiles at DMA16 and 44.1/48 kHz,
dry and NAM + CAB Short, all eight comparisons of persisted 0x38 vs 0xb8
matched USB and analog WAV byte for byte. All eight blank vs 0xb8 USB
comparisons failed. NAM + CAB analog hashes also differed. An empty
journal triggers llp_boot_chain MIDI migration, including an audio park
and resume. With persisted settings the migration does not run. The prior
[controlled run](https://github.com/JREntwicklungen/compute-blackbox/actions/runs/52862479851)
showed one extra capture epoch and different ASRC phases with the empty
journal. This isolates a boot-state dependency. It does not establish a
unique cause for every PCM difference or explain physical overload.
Both equality gates remain strict.

[Idle comparison](https://github.com/JREntwicklungen/compute-blackbox/actions/runs/52863960093)
vs merge base, Legacy / Modern: all SRAM sections and package sizes
unchanged, app +3168 bytes, 33136 bytes Flash free. CPU0 IRQ delta
−0.00383 / −0.00332 percentage points and CPU1 scheduled −0.00385 /
−0.00388 points. PCM identical, latency delta zero frames. Single-window
peak 8.6375 vs 7.5205 µs. [Phase rank](https://github.com/JREntwicklungen/compute-blackbox/actions/runs/52863960121/job/163654361665)
had 120 reports. Control worst 17.3875 vs original 12.6163 µs, alternatives
16.1375 µs. No padding adopted. The preceding d33acb76 build had a better
worst phase (16.1392 µs) but higher single-window peak and 48 more Flash
bytes. Its cold CAB DMA8 post-admission assertion failed on both profiles.

[Full engineering](https://github.com/JREntwicklungen/compute-blackbox/actions/runs/52863960121/job/163652296401)
completed with five failures (two IRQ, Flash, two USB matrices). Cold CAB
passed on both. Both matrices passed 51/55, with failures confined to the
four cross-boot comparisons per profile. No isolation at the sampled
boundaries. On Legacy at 48 kHz DMA16 the firmware CPU0 audio / TIMER5
counter deltas were 50.54 / 0.84% for NAM without USB and 52.36 / 8.53%
for NAM duplex. With CAB Short and DI/WET duplex they were 67.06 / 8.59%,
CPU1 scheduled 39.24%, minimum slack 74.95 µs over one second. TIMER5
excludes nested ALNK time. All 2000 ASRC batches ran on CPU0 in that
window. This does not measure pedal UI latency, DAC output or USB host
buffering. Physical acceptance remains open. See USB-PRAXISTEST.md.

### USBMASCHINE v4 diagnostic (module only)

User report with app open: direct stereo remains clean with no active
insert or Send. Loop and Return stutter even without software monitoring.
PC capture stutters, beeps and lags regardless of insert or 44.1/48 kHz.
The v3 full-output crossfade held local audio on packet availability
edges. Moving stereo with interrupted silent returns reproduces that on
the host. v4 fades the return separately and uses complementary dry gain
for Loop. Matched Loop signals, interrupted ramps and moving dry audio
pass in the host DSP test. Same ID, controls, ABI and 48-byte state.
The native package grew from 1182 to 1344 bytes. No change to device
firmware or public distribution. A valid silent return at 100% Loop
mix is intentionally silent. Physical return stability is unverified.

An isolated capture host model injects a delayed worker completion every
100 ms for ten seconds. Additional delay through 1 ms produced no missing
samples. 1.5 ms produced 99 underruns at each rate, with about 5 ms of
zeros per event. This models a scheduling failure, not a measured cause.
In particular the NAM path normally runs ASRC synchronously on CPU0.

### EP4 replay investigation

Measured on two simultaneous 48 kHz mono 24-bit WAVs in Logic, aggregate
device, 64 samples. USB positions below are zero-based. The analog track
had no corresponding exact repetitions. Audio files are not checked in.

| source | replay | offset | matching frames |
|---:|---:|---:|---:|
|1694|13865|12171|12169|
|261817|273988|12171|12169|
|393040|405211|12171|12121|
|479114|491285|12171|12120|
|682508|694671|12163|5887|

12171 frames span 253.5625 ms, not a latency measurement. The last copy
lasts only 122.65 ms. All low-byte values occur in each matched interval.
745019 distinct samples before end padding exceed the 65536 possible USB
PCM16 values. Host processing is present, but that does not identify
the copy point. Offset 12171 has remainder 27 modulo 48 and 11 modulo 64.

A stereo USB copy of 12171 frames requires 48684 bytes. Each direction
has 512 packed input frames, 256 ready, one 68-frame worker input and
49-frame output. EP4 TX holds 49 frames. Even counting overlapping copies
this is 934 frames for capture. The 48 kHz packet is 48 frames. No single
ring wrap or retained EP4 packet accounts for this contiguous sequence.
A stall can still lead to host-side concealment. Input and ready counters
use unsigned differences and masked indices. Recovery reprimes the rings
and advances the epoch; publication rejects an earlier epoch. No claim
that either CPU or the USB controller is exonerated.

The separate COMPUTE_USB_REPLAY_PROBE=1 m12-pair uses build ID d1a6 plus
eight source commit digits. Only EP4 IN right changes, after capture dequeue.
Each packet starts with six sync bits (0x34 playing or 0x0b priming), 12
serial bits and four status bits, LSB first, each repeated twice at ±256.
The final zero padding follows packet length. Serial wraps at 4096 and
counts submissions, not bus acknowledgements. Serial modulo eight selects
epoch, input fill /32, ready fill /16, underruns, overruns, TX stalls,
discarded capture epochs or missed IN. Fills saturate at 15, counters are
modulo 16. Samples are independent and may miss short events. Disabled
or isolated capture stays silent. The diagnostic adds no endpoint, audio
ring or worker job. It changes timing and is not a production image.

Run python3 tests/usb_replay_test.py for real ASRC, overflow, wrap and
stale publication checks plus injected left-only and stereo replays.
The injected cases verify detection, not a spontaneous device reproduction.
