# COMPUTE pack v1

A `.compute-pack` is a ZIP STORE archive for LIB6 / LLFX ABI 1.6.
The browser writes and reads the canonical ZIP subset in `web/sound-pack.js`
(2 MiB maximum, no compression, extras, comments, descriptors or ZIP64).
Repacking with a general-purpose ZIP tool may change the headers and invalidate it.

UTF-8 `manifest.json` contains `format: "COMPUTE"`, `version: 1`, `layout: "LIB6"`,
`abi: "1.6"`, `missing` and ordered `entries`. Each entry specifies file, kind,
name, version, byte size, SHA-256 and, except for banks, ID. Paths use the
zero-based entry index under effects/*.llfx (including NAM), banks/*.llb,
ir/*.lir or micro/*.mpu. LLB preserves all 40 positions, including empty ones.
At most 152 payloads of up to 73728 bytes each are accepted. Import verifies
the directory, CRCs, hashes and payload metadata and recomputes dependencies.
Checksums detect damage and do not authenticate the publisher.

Run `node tests/sound_pack.mjs` and `node tests/storage.mjs --lib6` for round trips.
