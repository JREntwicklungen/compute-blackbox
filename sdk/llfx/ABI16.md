# Experimental LLFX 1.6 on COMPUTE 0.9.0

Check the operation 9 firmware identity (index 1, ABI field `1.6`) before
transferring a 1.6 module or requesting an extended definition. Earlier
packed binaries, including 1.4 and 1.5, keep their original headers and ports.

## Snapshots and coordinates

Use `"abi_minor": 6`. Keep the default 16 bytes (24 with factory patterns)
or set `"snapshot_bytes": 32` or `64`. The dedicated dual-core NAM port
keeps its existing layout. Use `llfx_bits(llfx_parameter_data(p), bit, width)`
and the SDK helpers for host services. The maximum is 255 descriptors,
1–16 bits each, at most 512 bits total. Fields may cross byte, word and
bit 255/256 boundaries. For example, width 8 at bit 255 occupies bits 255–262.

Header byte 4 has bits 6 and 5 set for 64 bytes. Descriptors stay 24 bytes.
Decode bytes 20 and 21 as `bit = lo | ((hi & 0xe0) << 3)` and
`width = hi & 31`. Stable coordinates and migration pairs use the same
two bytes. Only coordinates within the declared snapshot are legal.
The positional tag is Z for 64 bytes, X for 32. The stable tag Y uses the
saved schema revision. Preserve earlier coordinates and widths, increase
`metadata.stable_schema` and set `metadata.stable_since` when adding fields.
An older schema reads new fields at their initial values. MIDI mappings use
kind 2 for stable offsets 0–255 and kind 3 for 256–511, with the low eight
bits in the control byte. See [packed controls](CONTROLS.md#32-byte-snapshots).

Wide values start at byte 44. Pointers following the 32-byte values move
by 32 bytes for a 64-byte snapshot. Worker jobs own their control copy
until completion. The contiguous job port is 44, 76 or 108 bytes.
The user micro bank packs records of 56, 64 or 96 bytes into one 3840-byte
payload including its header and CRC. Factory values use the module width.

## Opting into UI 4

Add a matching `*.ui.json`. This example assumes six named descriptors,
a two-state Gate and choices for Mode and Type. The panel shows four
controls. The editor also exposes Depth and Bias.

```json
{
  "version": 4,
  "primary": ["Level", "Mode", "Type", "Gate"],
  "editor_only": ["Depth", "Bias"],
  "controls": {
    "Level": {"widget": "slider"},
    "Mode": {"widget": "segmented"},
    "Type": {"widget": "select"},
    "Gate": {"widget": "toggle"},
    "Depth": {"widget": "knob"},
    "Bias": {"widget": "bipolar"}
  },
  "editor": {
    "columns": 2,
    "blocks": [
      {"title": "Main", "span": 2, "accent": 2,
       "rows": [["Type", "Mode"], ["Gate", "Level"]]},
      {"title": "Detail", "fold": false, "accent": "#36C9D6",
       "table": [["Depth", "Bias"]]}
    ]
  }
}
```

- Cover each descriptor once in the panel tree, setup, editor_only or
  metadata.hidden. The latter hides a field everywhere. Editor-only fields
  still use the descriptor, snapshot, MIDI Learn and micro preset paths.
  LMD1 control byte 8 is 0 for ordinary, 1 for hidden and 2 for editor-only.
- The editor has 1–8 columns and 1–64 blocks. A block spans 1 through the
  declared column count. Optional `accent` accepts a preset palette index
  (integer 0–7) or a string of exactly six hexadecimal digits prefixed by
  `#`, such as `"#36C9D6"`. Both letter cases work. The color applies to
  the browser block and its controls. The pedal palette stays unchanged.
  Editors predating HEX support require numeric accents.
  Use a title of 1–48 characters without angle brackets or control characters.
  Omit fold for a fixed section. True starts collapsed and false starts open.
- Choose rows or a rectangular table, with 1–16 controls per row.
  Each name occurs at most once in the editor grid. Include every
  editor-only field. Other fields can retain their ordinary sections.
  UI 2 and 3 visibility, editability, menu references and alternate scales
  remain available. Segmented and select require choices. Toggle requires
  two steps including the endpoints. Bipolar marks the range midpoint.
- Drag a dial vertically, hold Shift for fine steps or use the keyboard.
  Reset with the label or a double click. Existing widget hints alone do
  not activate this layout.

The packer replaces names with zero-based descriptor indices. The UTF-8
JSON (up to 8192 bytes), little-endian u16 byte count and `UI4\0` marker
precede the panel UI in LMD1. Only the browser interprets the layout.
The schema accepts no script, markup or custom CSS. Captions are text.

On a cache miss the editor requests ED_SLOT (36) with a u32 live revision,
low offset byte, mode 6 and high offset byte. A nonzero little-endian u16
definition length, two IR indices encoded plus one and up to 128 bytes
follow. The definition covers the header, descriptors, shared scales and
metadata. A zero length prefixes an ordinary mode 4 first page. Cache by
module ID and CRC. Refresh current values through mode 3.

Run `python3 tests/abi16.py`, `python3 tests/abi16_profiles.py`,
`node tests/abi16_demo.mjs` and `python3 tests/ui4_browser.py`.
Fixtures remain under build/host and outside the public catalogs.
