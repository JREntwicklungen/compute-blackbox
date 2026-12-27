# LLFX MIDI I/O

Packed LLFX ABI 1.4 and 1.5 modules can opt in to MIDI receive and send. Existing process signatures, parameter layouts and LLP records are unchanged. Firmware with this extension advertises bit 6 in capability byte 4 of the slot-count reply. Older firmware rejects the MIDI metadata before loading native code.

## Manifest

```json
{
  "abi_minor": 5,
  "midi_in": {
    "sources": ["usb", "llfx"],
    "channels": 65535,
    "types": ["note", "cc", "bend"],
    "bus": 1
  },
  "midi_out": true
}
```

- Omit `midi_in` to skip input. An empty object receives USB and BLE, all channels and all types. `channels` is a 16-bit mask with bit 0 for channel 1. It applies only to channel messages.
- Input types are `note`, `poly_pressure`, `cc`, `pc`, `channel_pressure`, `bend`, `common`, `realtime` and `sysex`.
- `sources` accepts `usb`, `ble`, `system` and `llfx`. To receive from LLFX, subscribe to `llfx` and select a bus from 1 to 15. Bus 0 disables internal input.
- `midi_out` defaults to false. Send to `LLFX_MIDI_USB`, `LLFX_MIDI_BLE` or `LLFX_MIDI_BUS + bus`. USB uses virtual cable 0. BLE uses the connected MIDI transport.
- SPL1 receives MIDI in the CPU0 head by default. Set `"midi_split_tail": true` to use the CPU1 tail instead. Read the input only on the first phase (`job->begin == 0`). Audio routing and LLFX slot order are independent of MIDI routing.

The packager sets bit 2 in LMD1 byte 9 and writes seven bytes after the stable coordinate tables and before any module migration records. The record contains flags (IN, OUT and SPL1 tail in bits 0–2), source mask, bus, a little-endian 16-bit channel mask and a little-endian 16-bit type mask in the order above. The existing metadata CRC includes the record.

## Processing

```c
#include "midi.h"

static void forward_midi(const uint8_t *parameters)
{
    LlfxMidiBlock *m = llfx_midi(parameters);
    if (!m) return;
    for (unsigned i = 0; i < m->count; ++i) {
        llfx_midi_send(m, LLFX_MIDI_BUS + 1, llfx_midi_event_offset(m, i),
                       llfx_midi_bytes(m, i), m->events[i].length);
    }
}
```

Call `llfx_midi()` only from a module built with MIDI metadata. Its pointer is valid during the call, or for the current SPL1 job across its phases. It can be null during profiling, detached tails and callbacks outside the selected profile. Treat input and timing fields as read-only. Source and port identify the origin. For LLFX events, port identifies the runtime instance for the lifetime of the graph.

`frame` is a wrapping 32-bit timestamp in native 48 kHz audio frames. USB timestamps reflect when the device received the complete message, with USB poll and DMA granularity. `llfx_midi_event_offset()` locates an event within the current DSP block. Late events start at offset zero. A module can apply changes at the returned sample offset. Events forwarded on a bus are queued for a later eligible block. An output offset does not schedule physical USB transmission at that sample. Physical delivery also depends on foreground service and the receiving transport.

ABI 1.5 carries up to 16 events per direction, including one long message per direction. Read `events[i]` and use `llfx_midi_bytes()` for both sizes. Further long input waits at the receive cursor. A real ring overrun sets `reset` and releases managed voices. The original ABI 1.4 block keeps four `input` and four `output` records at the old offsets. Messages are complete MIDI 1.0 status and data bytes, including both delimiters for SysEx. Musical SysEx has a 32-byte total limit. Editor, firmware update and boot traffic stays on the service protocol. A zero return from `llfx_midi_send()` means the output could not be staged. Even when staged, output is committed only for DSP jobs accepted by the host. A physical port may be disconnected or busy.

Each set bit in `reset` indicates which source's held-note and MIDI controller state should be released or reset before processing new events. The host can issue a reset when the graph changes, after an overrun or on transport loss. The module owns its synthesizer state. The router sends All Sound Off on channels that emitted notes when it detects output loss or reconnects after transport loss.

## Transport and Clock

Global Settings selects USB, Internal or BLE for Clock. The preset's MIDI BPM option still controls whether the selected external clock drives tempo. USB preset/scene control and MIDI Learn keep their existing behavior. MIDI Thru defaults to off. With two connected transports it forwards channel voice and musical SysEx between ports. System timing/transport messages forward only from the selected external Clock source. Internal routes suppress revisits to any producer in an event's ancestry. Physical voice/SysEx echoes matching a recent send on the same port within 6 ms are suppressed once.

A transport binds a foreground send callback with `midi_register()`, calls `midi_ingest()` with complete messages and local frame/millisecond timestamps, and signals link loss with `midi_disconnect()`. The router and the DSP job interfaces stay the same. See the [packed test modules](../../tests/fixtures/midi/) for CPU0, wet and SPL1 examples.

Run `make midi-emu-test` with the firmware toolchain and COMPUMULATOR dependencies installed to exercise musical USB MIDI and the editor on DMA8 and DMA16.

## Managed voices in ABI 1.5

Set `"abi_minor": 5`, `"midi_out": true` and `"midi_voices": 6` for six independent voices. The upper nibble of the MIDI flags holds a count from 0 to 12. Bit 3 and the old `midi_voice` request are incompatible. The editor can check the ABI in the firmware identity reply. Enabled instances share 12 voices. The host rejects a graph exceeding that limit before publication.

Read `voice_count` and update `voices[i]` in the current job. Each entry starts with the last accepted target. Set `ports` to USB (1), BLE (2) or both (3), `channel` to 0–15, `note` and `velocity` to 0–127, and `bend` to 0–16383 with centre 8192. Release with zero velocity. Increment `strike` for a new attack, even for the same key. On `voice_reset` clear local tracking. Handle `reset` for lost input as well. Use separate channels for independent bends. Identical keys on the same channel share one physical note. The first active voice on a channel controls bend.

Managed producers must use targets for notes and bends. Raw output is still available for CC and other messages. Foreground sends releases before the next attacks and coalesces intermediate bends. CPU1 jobs publish only on accepted completion. Never retain the block pointer after a job. See the [six-channel example](../../tests/fixtures/midi/poly.c) and its [manifest](../../tests/fixtures/midi/poly.json).

Preset control uses the same receive channel on USB and BLE. Program Change 0–39 selects preset 00–39. New presets use CC16 for scenes A–D with values 0–3. Existing presets use their stored Scene CC. See [LLP MIDI controls](../../docs/LLP.md#midi).

## COMPUTE bank commands in 0.9.0

Send CC0 value 0, CC32 value 0–7, then Program Change 0–39 on one
channel and transport. Bank selection is deferred to that PC. A bare PC
uses the active bank. A partial, invalid or claimed sequence consumes the
next PC without changing sounds. A fresh CC0 restarts selection.
USB and BLE each keep channel-local state even under OMNI. Disconnect or
a receive-channel change resets pending selection.

MIDI Learn, global commands, preset assignments and enabled FOOT CC
bindings take priority over CC0/32. The normal LLFX MIDI stream remains
available. Release both numbers on the selected channel to use Bank Select.
The two additional global commands BANK PREV and BANK NEXT default to OFF.
Send a press (64–127) then release (0–63). They skip missing and empty banks
and recall the last used position, subject to the usual unsaved changes policy.
Chocolate Advanced Custom can insert the complete three-message selection
or a press/release pair for the CC assigned on the pedal.
