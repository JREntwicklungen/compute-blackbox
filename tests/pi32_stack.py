#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""PI32v2 foreground stack review. Direct calls only; compare with COMPUMULATOR.
Usage: python3 tests/pi32_stack.py build/m12-unified/compute.elf
"""
import argparse
import collections
import functools
import os
from pathlib import Path
import re
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("elf", type=Path, nargs="+")
parser.add_argument("--objdump", default=Path(os.environ["JIELI_TOOLCHAIN"]) / "common/bin/objdump")
parser.add_argument("--indirect", action="store_true", help="list unresolved register calls")
args = parser.parse_args()


def report(elf):
    syms = subprocess.run(["nm", "-nS", "--defined-only", elf], check=True,
                          capture_output=True, text=True).stdout
    listing = subprocess.check_output([args.objdump, "-d", elf], text=True)
    names = {}
    by_addr = {}
    for line in syms.splitlines():
        bits = line.split()
        if len(bits) < 3:
            continue
        addr, kind, name = int(bits[0], 16), bits[-2], bits[-1]
        names[name] = addr
        if kind in {"t", "T", "w", "W"} and not name.startswith("."):
            by_addr[addr] = name
    budget = names["_ustack_top"] - names["_ustack_lo"]
    print(f"\n{elf}: CPU0 foreground budget {budget} B")
    graph = collections.defaultdict(set)
    frames = collections.Counter()
    indirect, unlabeled, late = [], [], []
    sym = None
    pc = 0
    ix = 0
    for line in listing.splitlines():
        # PI32v2 prints paired instructions with two tab separators.
        m = re.match(r"\s*([0-9a-fA-F]+):\s", line)
        if m:
            pc = int(m[1], 16)
            if pc in by_addr:
                sym = by_addr[pc]
                ix = 0
            ix += 1
        if sym is None or "\t" not in line:
            continue
        instr = line.split("\t", 1)[1].strip()
        n = 0
        m = re.search(r"\bsp \+= -(\d+)", instr)
        if m:
            n = int(m[1])
        m = re.search(r"\[--sp\] = (\{[^}]*\}|\w+)", instr)
        if m:
            for reg in m[1].strip("{}").split(","):
                pair = re.fullmatch(r"r(\d+)-r(\d+)", reg.strip())
                n += 4 * (1 + abs(int(pair[1])-int(pair[2])) if pair else 1)
        if n:
            frames[sym] += n
            if ix > 20:
                late.append((sym, pc, n))
        m = re.search(r"\b(call|goto) (-?\d+|r\d+)\b", instr)
        if not m:
            continue
        op, dst = m.groups()
        if dst.startswith("r"):
            indirect.append((sym, pc, dst))
            continue
        end = pc + len(line.split("\t", 1)[0].split()) - 1
        target = by_addr.get(end + int(dst))
        if not target:
            if op == "call":
                unlabeled.append((sym, pc, end + int(dst)))
            continue
        if target != sym:
            graph[sym].add((target, op))

    # Firmware invariant: from llp_publish the entire publication is protected
    # by recall_probing = 1. In probe_route this chooses fx_transfer and never
    # probe_private. Direct non-recall paths can still allocate the private copy.
    branch = all(s in names for s in ("llp_publish", "probe_private",
                                     "recall_probing", "probe_with_storage"))
    visited, seen, loops = set(), set(), set()
    @functools.lru_cache(None)
    def depth(sym, recalling, skip, need):
        recalling = recalling or sym == "llp_publish"
        if need and sym == need[0]:
            need = need[1:]
        visited.add(sym)
        seen.add(sym)
        best = (-1, ()) if need else (frames[sym], ((sym, frames[sym]),))
        for target, op in sorted(graph[sym]):
            if target == skip or (branch and recalling and target == "probe_private"):
                continue
            if target in visited:
                loops.add((sym, target))
                continue
            n, path = depth(target, recalling, skip, need)
            if n < 0:
                continue
            # Cross-function gotos are tail calls after frame deallocation.
            own = frames[sym] if op == "call" else 0
            if n + own > best[0]:
                best = (n + own, ((sym, own),) + path)
        visited.remove(sym)
        return best

    if branch:
        print("Applying llp_publish -> recall_probing excludes probe_private")
    for desc, skip, need in [
            ("overall", "", ()),
            ("cold panel trial", "", ("panel_buttons", "llp_recall_cold", "measure_route")),
            ("warm panel trial", "llp_recall_cold", ("panel_buttons", "llp_recall", "measure_route")),
            ("cold USB bank trial", "", ("store_service", "bank_exchange", "llp_recall_cold", "measure_route")),
            ("LLFX profile (add module stack)", "", ("fx_time_call",)),
            ("excluding recall", "llp_recall", ()),
            ("excluding private scratch", "probe_private", ()),
            ("excluding DMA trial", "probe_route", ())]:
        if skip and skip not in names:
            continue
        n, path = depth("fm1_cstart", False, skip, need)
        if n < 0:
            print(f"{desc}: path not found")
            continue
        print(f"{desc}: {n} B, margin {budget-n:+d} B")
        print("  " + " > ".join(f"{name}({size})" for name, size in path))
    print("Limits: static prologue sizes, no control-flow proof, no IRQ or indirect callees.")
    print("Reachable static functions with unresolved register call/jump:", len(set(
        sym for sym, pc, dst in indirect if sym in seen)))
    if args.indirect:
        for sym, pc, dst in indirect:
            if sym in seen:
                print(f"  {sym} @ 0x{pc:x}: {dst}")
    for title, entries in [("late SP adjustments", late), ("unknown destinations", unlabeled),
                           ("recursive direct edges", sorted(loops))]:
        reachable = [row for row in entries if row[0] in seen]
        if reachable:
            print(title, len(reachable), reachable[:15])


for image in args.elf:
    report(image)
