# USB flexible routing experiment

Branch starts at 15379c7 (both native resource comparisons passed).
No deployment or change to the DI/WET qualification branch.

## Existing implementation

USBMASCHINE already provides LOOP, SEND, RETURN modes, gains and a
96-frame fade. Its LLFX AUX owner takes exclusive ownership per direction.
Reuse that block and its existing port validity and recovery rules before
considering a new native insert implementation.

## Target

One active loop at a shared send/return boundary; without an active insert,
select Pre FX or Post FX. Default routing does not automatically enable a
return: recording-only and disconnected USB must preserve local audio.
An active LOOP replaces the dry path only when both transport directions
are usable; preserve valid digital silence. No feedback from output monitor.

Independent capture L/R sources: OFF, DI L/R, SEND L/R, WET L/R.
User-facing mono means physical left slot. Stereo loop consumes both
USB capture and playback channels; mono loop can leave a capture channel
for DI or WET. Return channel mapping and mono duplication require explicit
selection; do not silently downmix or bypass modules.

Capture once per slice, after the last requested tap exists. Snapshot only
when required, because the chain can overwrite in-place buffers. Do not
reuse the transport packet as a tap buffer while playback consumes it.
Legacy RAW/GATE/OUTPUT/DI_WET presets must remain bit-exact and retain the
existing fast path. Do not expand persisted LLP fields until compatibility
and migration are defined. A disabled explicit block restores the selected
fallback for routing, but cannot activate a return by itself.

## First increment

usb_flex_routing.h defines and tests source selection and insertion
precedence only. It is intentionally not called by production firmware.
The config enabled field is reserved for selecting the new vs legacy path.
Next integrate AUX capture + late packing, then return mapping and default
loop semantics, admission costs, preset/protocol/editor, native simulation
and hardware. Check resources for both profiles at every integrated step.

## Return and capture menu contract

Capture values 0..3 remain RAW, GATE, OUTPUT, DI+OUTPUT. Add SEND stereo,
DI+SEND and SEND+OUTPUT. Return channel selection is independent: stereo,
mono L duplicated, mono R duplicated, off. Digital silence remains valid;
missing data or off signals bypass instead of a zero-filled return.
The host tests now check all of these rules. Production integration remains
separate; the gate path is not routed through the late packer.

## Approved global settings contract

Replace the seven-mode menu proposal with two independent two-bit channel
selectors (DI, Send, Output, Post Gate). Equal sources transmit L/R,
different sources transmit L/L. Return mapping has two bits and fallback
Pre/Post has one. Bit 7 is an explicit enable marker, allowing an absent
configuration to use the unchanged legacy preset path. All 128 enabled
settings and 16 capture combinations are covered by the host contract.
No LLP/scene fields change. USBMASCHINE placement and scene activation
remain per preset/scene. This byte is a logical encoding only: persistent
storage, editor and production audio integration are not yet wired.

## Production capture increment

The callback now has an opt-in global capture path, guarded by a committed
LOAD_FLEX_CAPTURE service. Gate snapshot is one stereo slice (128 bytes),
only copied when selected or needed for a Pre fallback. Capture is pushed
once, after output EQ, before output monitoring. Legacy configuration zero
retains legacy routing. Active AUX send is only exposed when selected;
return mapping, fallback replacement, persistence and user-facing setter
remain unimplemented. A provisional 16 us per 16 frames budget is added
for the flexible capture path pending native measurements. Host AUX tests
exercise capture selections via m3_transfer; output exactness, enabled gate,
no-owner fallback and reamp/tuner interactions require further tests.

## AUX return increment

The committed LOAD_FLEX_RETURN service enables stereo, mono L, mono R and
off on the existing AUX playback input. Off still drains the transport,
but does not expose an input pointer. Existing USBMASCHINE validity/fade
logic is reused. Legacy routing, no-owner monitor and reamp remain unchanged.
Tests extend the actual m3_transfer callback matrix to all 16 capture x 4
return combinations on serial and parallel topology. The provisional
8 us/16 frames return budget is not a measurement. Shared Pre/Post fallback
return, transition smoothing, persistence and native qualification remain open.

## Automatic fallback increment

Without an active AUX owner, the explicit global return selects the same
Pre/Post boundary as Send. The fallback replaces local audio only when
Send is selected, capture is playing and not recovering, and a return
packet is ready. Off, absent return, tuner and recording-only bypass.
An active SEND-only block never gains a second return at another boundary.
Post capture is before playback; Pre captures the original send and the
processed returned signal independently. Reamp has its dedicated path.
Host tests cover no-owner Pre/Post, all return modes, missing return,
non-playing capture and no Send selection. This initial fallback switches
at slice boundaries; click-free transition and native budget remain open.

## Fallback transition increment

The automatic loop ramps between dry and valid return over 128 frames
(2.67 ms at 48 kHz), retaining the last return only during fade-out.
128 rather than 96 avoids per-sample division and enables exact fixed-point
endpoints. Existing USBMASCHINE fade is unchanged. An explicit insert,
legacy mode, tuner or reamp cancels fallback state; switching Pre/Post
clears the old boundary rather than mixing two loops. Those topology
transitions still need separate click testing. Host arithmetic checks
ramp endpoints and native signed PCM; callback matrix checks settled routing.
20 us/16 frames return budget is provisional and requires native profiling.

## Debug implementation from 1a1704569420

This section supersedes earlier prototype status. Global Settings contains
USB Flex, USB Capture 1, USB Capture 2, USB Flex Return and USB Fallback.
Finish each panel choice with a push. The editor saves all five fields in
one transaction. Close audio streams before saving. USB MIDI can stay open.
Preset routing remains stored while Flex is enabled.

| Bits | Values in ascending order |
|---|---|
| 0–1, 2–3 | DI, Send, Output, Post Gate |
| 4–5 | Stereo, Mono L, Mono R, Off |
| 6 | Pre FX, Post FX |
| 7 | Preset routing, Flex |

An enabled fallback with Send selected can replace the guitar with valid
digital silence. A missing packet fades back to local audio in 128 samples.
Return Off is appropriate for recording. In Flex reamp the capture taps
stay on the input side. The tuner sends zero samples. The simultaneous
Gate and explicit Send case keeps only left Gate in the packet after
unpacking playback. Other gate snapshots use the unclaimed AUX send bank.
Only live directions and unfinished fades enter the USB graph helpers.

### Wire and storage

* ED_STATE page 14 byte 18 bit 5 advertises page 15. Read page 15 with
  the four revision bytes from page 14. A stale revision yields FX_ORDER.
  ED_EDIT operation 35 takes the usual revision and one byte. On busy
  streams the firmware returns FX_AUDIO_BUSY. During a save the same
  admission guard as working-preset parking blocks new alternate settings.
* MID2 bytes 17–19 are U, F, config. All three are zero for factory
  settings. The existing CRC covers all 20 payload bytes. MID1 migration
  clears the signature. A missing signature selects preset routing. No
  changes to LLP, scene count, module ABI, USB endpoint format or rate.
  Earlier firmware can read the MIDI fields but may discard Flex on save.
* MIDI, panel and Flex saves share one record. EQ and Bluetooth sector
  rewrites preserve the current MID2 through master_eq_program. Factory
  reset clears it. The journal skips a torn append and retains the preceding
  valid record. The original single-sector erase/rewrite is **not atomic**.
  Power loss during compaction can lose global settings. No spare sector
  has been appropriated from the preset or module areas.
* SPL_STATS page 2 is a read-only 132-byte report. Its 33 little-endian
  words are serialized in firmware/usb/m6_service.h and decoded by
  web/usb-report.js. Page 0 and page 1 keep their prior meaning.
  [Hardware test instructions](USB-PRAXISTEST.md) describe interpretation.

The fixed service allowances remain provisional. No inference about
worst-case analog timing follows from the host callback tests.
