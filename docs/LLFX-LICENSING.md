# LLFX rights review

**Decision.** The [SDK grant](../sdk/llfx/LICENSE.md) is in effect for the
enumerated original files. No permission to distribute a proprietary module
in combination with this firmware has been established by this review.
Keep that release on hold pending rights clearance. The packaging tools do
not decide whether a work is independent.

## Evidence and scope

Review base `d62bd41c33dfdb66c18b0393c698725333771e4e`. Follow each file with
`git log --follow -- sdk/llfx/FILE`, inspect its creation and subsequent
patches with `git show`, and compare the dependencies below with
[NOTICE](../NOTICE.md). Git identifies Alex Knip, alexknip-producer and
Codex. The rights holder expressly confirmed authority over the original
SDK contributions under those names and authorized MIT OR GPL-3.0-only.
A commit identity alone cannot establish title. Keep that confirmation and
any assignments with the rights records. The additional grant lives outside
the headers because [firmware identity](../tools/build.sh) depends on the
last commit touching any SDK header. Existing machine inputs and GPL notices
remain intact.

| File in sdk/llfx | First commit and source trace | Decision |
|---|---|---|
| llfx.h | eb40e0bc, M4 native entry and PCM ABI. Subsequent control, clock, pointer and packing accessors. Only stdint.h. | Dual |
| midi.h | ffa7e5e2, event and routing API over llfx.h, including later tracker service changes. No tracker DSP. | Dual |
| split.h | 65804acb, SPL1 call structs and later SPL2 messages. Only stdint.h, no CAB kernels. | Dual |
| wet.h | 696198f7, FFT service ports and inline dispatch via aux_audio.h. Worker scheduling and the adapted wet lane stay in firmware. | Dual |
| aux_audio.h | ef9d3b60, borrowed audio port over midi.h | Dual |
| calibration.h | 2e741a41, Black Box voltage conversions over llfx.h | Dual |
| levels.h, volume.h | 4a055072 and 0d590f83, native output units, gains and ramps over llfx.h | Dual |
| attack.h | d62527ef extracted the original STUTTER detector from 999bb617. a3f937fe and e6d8cf13 extend the threshold and host event access. No sequencer implementation. | Dual |
| build.py | eb40e0bc, native text extraction and LLFX packing. Python standard library and local categories, external JieLi compiler. Distinct from the inherited firmware packagers. | Dual |
| categories.json, categories.py, categories.h | 14ae0f3e, category rows, generator and generated C table, color update b0650663 and packed C aliases 3fe50b8e. The web output retains its GPL notice. | Dual |
| README.md, CONTROLS.md, GAIN-STAGING.md | eb40e0bc, 8c97947a, 291f30e1. Original package, control and level documentation. | Dual |
| ABI16.md, MIDI.md, MINIMUM-DMA.md, SPL1.md | fdff3aca, ffa7e5e2, abd061bd, 65804acb. Original protocol descriptions. References confer no license to linked implementations. | Dual |
| eq_svf.h, three_band_eq.h | e5fe4a00. SVF realization explicitly credits EttoreBox RBJ responses. The three-band helper includes it, and Master EQ uses this family. | GPL-3.0-or-later |
| multirate_delay.h | d30a5167, QUADRAMASCHINE V3 adaptive line and filters. No direct import established. The Pitschmaschine DIGITAL DELAY port is separate. Keep the explicit DSP license. | GPL-3.0-or-later |
| ir_convolver.h, ir.py | 65804acb CAB convolution kernels and LIR1 importer, FFT change fdb6710a. No third-party provenance established for the kernels. The importer invokes external audio tools. IR recordings require separate permission. | GPL-3.0-only |

Compared the pinned [upstream notices](https://github.com/alexknip-producer/pitschmaschine/blob/fc2443d3aec6a6c734499fff5af0f26485000a82/NOTICE.md)
and [Pitschmaschine engine](https://github.com/alexknip-producer/pitschmaschine/blob/049b8bbcae5870d5dd74d0b66f0f1b72eda1bdb8/engine/px_dsp.c)
including EQ mappings at 2159–2174 and the delay loop around 4833.

The original EttoreBox link in NOTICE returned 404. The same pinned
[revision and notices](https://raw.githubusercontent.com/alexknip-producer/pitschmaschine/510f765ccc87809f6457d7df11ffeaa6cb87b028/NOTICE.md)
are available through Pitschmaschine. The [DSP source](https://raw.githubusercontent.com/alexknip-producer/pitschmaschine/510f765ccc87809f6457d7df11ffeaa6cb87b028/engine/px_dsp.c)
has SHA-256 `93b11077f2253db2b4feef091e4a99cb18daf2391a7a8fefbfb29a6c04ff3372`.

* Lines 321–344 and 1984–2000 implement RBJ biquads and map bands.
  COMPUTE uses a trapezoidal state-variable realization. Preserve the
  expressed attribution and GPL terms for both EQ headers.
* Lines 4547 onward use a half-rate tick. The SDK line switches between
  full, half and quarter rates with hysteresis and halfband filtering.
* Lines 1770 onward use uniform 64-frame partitions with a real FFT.
  LIR1 uses a direct head, 32- and 128-frame partitions and stereo complex
  transforms. Implementation differences alone do not prove ownership.
* The same revision's [NAM implementation](https://raw.githubusercontent.com/alexknip-producer/pitschmaschine/510f765ccc87809f6457d7df11ffeaa6cb87b028/engine/px_nam.c)
  describes layer hand-off from line 5384. It and the panel sources
  `firmware/ui.h`, `ui_text.h` and `openpocket.c` carry GPL-3.0-only.

No reviewed interface header includes an excluded kernel.
Recheck transitive includes, injected compiler code and constants in each
private build, including any code copied from modules or firmware.

## Firmware and GPLv3

The [license](../LICENSE) distinguishes private use (§2), independent works
in an aggregate (§5), source obligations on conveyance (§§5–6), and additional
permissions (§7). The [GNU plug-in FAQ](https://www.gnu.org/licenses/gpl-faq.html#GPLAndPlugins)
and [exception guidance](https://www.gnu.org/licenses/gpl-faq.html#GPLIncompatibleLibs)
describe the FSF position. Applicable copyright law and the actual integration
determine the result. Separate repositories, downloads or vendors do not
settle it.

LLFX has a documented ABI, separate installation, an independent lifecycle
and relocation-free native code. These support independent development.
The [loader](../firmware/core/m5_runtime.h) directly calls native entries
with firmware privileges and shared memory. The host supplies instance
state, audio pointers, controls, MIDI, worker contexts and callbacks.
There is no process or protection boundary. A combined work finding is a
material risk even for a separately downloaded binary. The current design
suffices technically for binary delivery. It supplies no legal safe harbor.

Before relying on an exception, map the exact shipped application, loader
and libraries to contributors and grants. In particular inspect the following.

* GPL obligations include Pitschmaschine/OpenPocket-derived display, IIS and
  driver glue in `firmware/hardware`, `core/m3_panel.h`, `usb/update.h`,
  wet-lane integration, EttoreBox-derived battery logic, graphical panel
  and input handling (`hardware/m8_ui.h`, `hardware/m8_panel_io.h`,
  `hardware/ettore/ui_text.h` and `px_leds.h`), NAM layer hand-off,
  the Master EQ family and
  [Optimist BLE](../third_party/optimist-ble/README.md) stack/HAL where
  linked. Trace each file and build flag to the original holders. Obtain
  written permissions covering the combination from all necessary GPL
  holders, or replace or separately license the affected material.
* felucca-bsp startup, CPU1, linker and loader, and adapted USB stream code
  carry MPL-2.0 obligations. Check file-level source availability, notices,
  compatibility and secondary-license status. JieLi IIS bitcode, packaging
  inputs and RF calibration include Apache-2.0 material. Keep notices and
  check vendor redistribution rights. Check OFL fonts (Liberation, Inter,
  Silkscreen) and separately clear
  the supplied wordmark. These licenses are not changed by a GPL exception.
* Separately run host tools, web editor and separately shipped effects
  retain their own licenses. Inventory what actually enters the combination.
  Check module dependencies including GPL/AGPL ports, models, tables and
  recordings independently. Preserve MIT notices for included SDK material.
  Provide firmware Corresponding Source and build scripts, and Installation
  Information where §6 requires it. No proprietary terms may restrict the
  recipient's GPL rights to covered code.

## Proposed additional permission under GPLv3 §7 — inactive draft

> Only a holder identified in a signed grant for a specified firmware
> revision and file list grants this permission, and only for that holder's
> copyright interests in that material. An Independent LLFX is a separately
> authored and installable module that communicates solely through the
> documented LLFX ABI, contains no code derived from the covered firmware
> or GPL-only DSP, and has independent permission for all included material.
> You may combine the specified material with an Independent LLFX through
> that ABI and convey the resulting combination while licensing the
> Independent LLFX separately, including in object form without its source.
> GPLv3 continues to apply to all covered firmware, including modifications,
> with its source, notice and installation obligations intact. No rights are
> granted in other parties' material. Recipients may remove this permission
> as provided by GPLv3 §7. Contributors may extend it to their own changes
> only if authorized.

This text grants nothing. No signatories, file list or authorized firmware
revision are designated. A partial permission cannot override GPL demands
on the rest of a combined work. Obtain legal review of the distribution
model and third-party permissions before activation. Record the approved
scope and notices in the affected release and recheck them on updates,
including 0.9.7. Without sufficient clearance, withhold the closed release
or distribute under applicable compatible terms with required source.
