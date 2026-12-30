# USB hardware debugging handoff

Branch: feature/usb-hardware-debug. Base: 7ae591aca75d8fa91a36ca42d31b5bfba760a3b8 (full flexible routing prototype, host checks and both profile builds passed). Do not merge to main or publish Pages before physical qualification. Preserve feature/usb-flex-routing and feature/usb-resource-quick as independent references.

## Hardware blocker

On the installed DI/WET experimental firmware (source pinned at 3d58f0382d03517116b71a3c92a47a4760b15532, last firmware input 15379c727e0aac5333cd1ea542e03b8d80ce298f), connecting USB destabilizes audio: periodic beeps with NAM, very high perceived latency without NAM, intermittent loss of analog stereo output, degraded NAM tone, effect toggles sometimes restore sound. Power cycle with USB disconnected restores analog audio; reconnecting USB reproduces failure. Exact stream activation, DMA setting, sample rate, hardware revision, DAW contribution and NAM tone equivalence after reboot are not yet established. Do not equate these observations with a proven CPU1 or ASRC root cause.

Engineering run 52773022341 passed, NAM admission 52773022496 passed, resource run 52795345262 passed; IRQ phase qualification 52764451205 failed. Pages installer 52795345272 succeeded but the device failed hardware acceptance. Flex branch builds 52794754735, host integration 52794754586 and contract 52794754566 passed; flex path is not yet user-selectable/persistent or physically tested.

## Work order

1. Reproduce/isolate against exact DI/WET revision and original upstream/main; distinguish USB attach vs alternate setting, capture/playback/duplex, NAM off/on, DMA8/16/32, live effect/scene changes, detach/reconnect, analog vs DAW latency. Compare original NAM USB guard, DMA IRQ changes, CPU0 ASRC fallback separately. Do not remove admission guards to force functionality.
2. Develop bounded low-overhead hardware diagnostics: DMA bank/IRQ/slack/fault, CPU1 jobs/deadlines, USB alt settings, ASRC worker path, queue depth/overrun/underrun, clock, recover, mute reason, rearm. Provide user reproducible test and export. Verify clean analog signal and NAM quality, then USB latency/capture/playback/duplex. Preserve PCM exactness and model weights.
3. Stabilize shared audio foundation first, then qualify flex path in this same branch. Retain two capture selectors (DI/Send/Output/Post Gate), same source stereo L/R otherwise L/L, return stereo/L/R/off, USBMASCHINE preset position and scene activation, shared Pre/Post fallback, 128-sample fallback ramp. Global config byte bit7 opt-in, bits0..1 CH1, 2..3 CH2, 4..5 return, 6 fallback. No preset format changes or additional USB channels. Test actual callback and hardware including no-owner fallback, return absence/digital silence, feedback prevention, graph/scene transitions, reamp/tuner, active gate, recovery.
4. Only after stability, finish global persistence (existing MIDI/EQ journal in firmware/usb/update.h; preserve through compaction/reset/other global writes, power cut and older reader), menu/editor/protocol, native resource qualification for Legacy and Modern, and physical acceptance. Budget estimates for flex are provisional, not measured.

## Constraints / tests

Use CC=clang and pinned Jieli toolchain; run host suite make --old-file=web/modules/pedal-effects-v1/NAM-DUAL.llfx m8-test, routing contract, Quick Build m12-pair, resource compare with original baseline. Check CI after each step; no weakened thresholds, no model approximation. Long Engineering/phase checks and real hardware acceptance required before any release. The diagnostic branch runs host/contract and resource workflows, with Quick Build already covering feature/** firmware changes. No Pages permission or workflow added. Work in small commits, do not modify main or existing published installer, ask only for indispensable hardware measurements. Record confirmed causes separately from hypotheses and distinguish modeled vs measured behavior. 
