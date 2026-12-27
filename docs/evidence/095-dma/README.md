# COMPUTE 0.9.5 · Adaptive DMA replay

Legacy and Modern packages were rebuilt from application inputs `e15353f4ad16` (0.9.4) and `5f28e779b9f4` (0.9.5). The 0.9.4 inputs are an ancestor of main. Both baseline packages matched the published SHA-256. The DSP algorithms and ABI are unchanged. Managed MIDI voices defer reading a 2–16 event USB batch interrupted by an audio IRQ until delivery completes. This avoids intermediate pitch-bend resets during chord replacement. The 16-event ring retains its overflow protection. These are strict COMPUMULATOR measurements at 48 kHz, 360 MHz and MINIMAL DMA8. Physical pedal timing and listening remain open.

| After power cycle, Legacy | 0.9.4 | 0.9.5 |
|---|---:|---:|
| P → Q signal / fade interval / profiling, ms | 106.71 / 104.22 / 95.95 | 10.71 / 8.38 / 0.023 |
| Q → P first signal after learning P → Q, ms | 92.15 | 11.33 |
| P → Q across two banks, ms | 106.71 | 10.54 |
| P → Q → P peak IRQ / minimum slack, µs | 128.23 / 38.43 | 130.25 / 36.40 |
| Masked time over light / rig / 40-slot walks, ms | 68 / 39.33 / 706.50 | 5.67 / 13 / 38.83 |
| Panel add HARD GATE / replace with RED LLAMA / remove, ms | 9.71 / 29.15 / 3.34 | 4.32 / 4.76 / 3.40 |
| Editor add HARD GATE / add RED LLAMA / replace TS9 / remove, ms | 9.68 / 29.40 / 31.37 / 3.54 | 4.36 / 4.50 / 4.71 / 3.46 |

Each boot starts a fresh process with only the physical NOR image carried over. Signal is the first sample above −60 dBFS after resumption, timed from PC. Fade interval runs from fade-out start to fade-in start. Panel timings cover the chain functions invoked via buttons and encoder. Editor timings cover firmware command handling. With the cache sector alone blanked, P → Q returned to 106.71 ms. Cold P → Q → P wrote one page, the cold 40-slot walk wrote four. Neither erased the cache. The warm walks wrote no cache pages. The cold 40-slot walk masked 4,246 blocks vs 4,238 previously. On steady Q, 20,000 aligned frames matched exactly. CPU0 IRQ was 60.915 → 60.973% and CPU1 scheduled was 2.312 → 2.308%. The spill and scene run peaked at 143.65 µs with 23.01 µs remaining. Duplex passed 791 packets each way with no losses or underruns. The application shrank by 8 B and LLFX executable space grew by 1,440 B. The DSP pool stayed at 248 KiB.

The FIFO holds the latest 60 cold probe costs. Live peaks still update the running budget only. Pitch and dedicated worker paths keep their existing handling. A separate preset cache could save at most 0.023 ms of P → Q profiling on a hit. BNK7 already uses 96 + 3 × 1,248 = 3,840 bytes before the loader guard. LLP6 reserved and opaque fields must round-trip. No preset or bank growth is needed.

The cache batches page programs while parked and can also flush after a 30 s interval plus 3 s of observed silence. A short session can end before a pending batch reaches NOR. The Q → P → Q quiet replay on the cache implementation `ee4b38d7ee10` saved seven additional entries, reducing the next Q → P from 91.60 to 11.33 ms. The final image uses the same idle path.

## Reproduce

Run from the 0.9.5 tree. Export `P` and `Q` as absolute paths to the private PROBLEMATIK and QUADRAMASCHINE originals identified in [suite.py](../087-switching/suite.py). For each revision, set `ROOT` to its absolute checkout path with a fresh observer directory. For an uninstrumented run, omit the observer command and the log arguments to `measure.py`.

```sh
D=docs/evidence/095-dma
O=$(mktemp -d)
(cd "$ROOT" && sh tools/build.sh m12-pair)
python3 docs/evidence/087-switching/observe.py "$ROOT/build/m12-unified" "$ROOT/machine"
python3 "$D/cycle.py" "$ROOT" "$O/pq" unified
python3 "$D/cycle.py" "$ROOT" "$O/qp" unified reverse
python3 "$D/cycle.py" "$ROOT" "$O/modern" modern
python3 "$D/banks.py" "$ROOT" "$O/pq/cold" "$O/banks"
for c in light rig walk; do python3 "$D/lap.py" "$ROOT" "$O/$c" "$c"; done
python3 "$D/edit.py" "$ROOT" "$O/light" "$O/edit" > "$O/edit.log"
python3 "$D/measure.py" "$O/edit/edits" "$O/edit.log"
python3 "$D/edit.py" "$ROOT" "$O/light" "$O/edit" --panel > "$O/panel.log"
python3 "$D/measure.py" "$O/edit/panel" "$O/panel.log"
python3 "$D/measure.py" "$O/walk/restart/walk"
python3 docs/evidence/087-switching/replay.py "$ROOT" unified "$O/steady" --order q --align 72000 --tail 14000 --trace-flash
CC=clang make -f Makefile -f "$D/cache.mk" dma-cache-test
```

For the quiet case use `--order qpq --spacing 12000 --tail 1670000 --signal silence --trace-flash --save-flash` and replay the resulting NOR with `--order qpq --spacing 12000 --tail 2000 --boot-slot 1 --flash-in PATH --trace-flash`. For spill and scenes use `--order rpq --scenes --tail 3000 --spacing 12000` in a fresh replay directory. For duplex use `--order pqp --first 6000 --usb --spacing 14000 --tail 4000 --boot-slot 2 --flash-in "$O/pq/cold/run/physical.nor"`. The raw replay exits 1 on masked completions during parked transitions. The cycle test checks this diagnostic, state, deadlines, DMA8, input hash and signal recovery.
