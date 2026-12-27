// SPDX-License-Identifier: GPL-3.0-only
// Run tests/abi16.py first. Exercise the same export/import path as the editor.
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {DemoPedal} from "../web/demo-pedal.js";
import {readBanks,exportPositions,importPositions,selectBank} from "../web/preset-banks.js";

const pedal=new DemoPedal(), link=pedal.link();
const fx=pedal.install(new Uint8Array(await readFile("build/host/fixtures/UI4.llfx")));
pedal.seed([fx]);
const slot=pedal.presets[0].slots[0];
slot.values=fx.params.map(p=>p.max);
let rows=await readBanks(link);
const positions=await exportPositions(link,rows[0]);
assert.equal(positions[0][54],89);
assert.equal(positions[0][491],255);
positions[0][52]=77; // Preserve a newer schema revision on edits.
await importPositions(link,rows[1],"Roundtrip",positions);
rows=await readBanks(link);
await selectBank(link,rows[1]);
assert.deepEqual(pedal.working.slots[0].values,slot.values);
pedal.presets[0].slots[0].values[63]=0;
const edited=(await exportPositions(link,(await readBanks(link))[1]))[0];
assert.equal(edited[52],77);
assert.equal(edited[491],0);
assert.equal(edited[490],127);
assert.deepEqual(edited.slice(0,490),positions[0].slice(0,490));
console.log("PASS demo stable schema, cross-boundary fields and editing bit 511");
