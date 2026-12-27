// SPDX-License-Identifier: GPL-3.0-only
// Run tests/abi16.py first. Exercise the same export/import path as the editor.
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {checkModule} from "../web/module-library.js";
import {upload} from "../web/llfx.js";
import {crc32} from "../web/stock-assets.js";
import {DemoPedal} from "../web/demo-pedal.js";
import {readBanks,exportPositions,importPositions,selectBank} from "../web/preset-banks.js";

const pedal=new DemoPedal(), link=pedal.link();
const image=await readFile("build/host/fixtures/UI4.llfx");
const old={exchange:async header=>{
  assert.equal(header[0],9);
  return header[5]===1 ? Uint8Array.of(0,...Buffer.from("COMPUTE|0.8.9|Legacy|LIB6|1.5|4af861b4c835")) :
    Uint8Array.of(0,16,255,1,255,255,255,128);
}};
await assert.rejects(upload(old,image),/1.6/);
for(const corrupt of [
  b=>b.write("#36c9G6",b.indexOf("#36c9D6")),
  b=>b.write("var(-x)",b.indexOf("#36c9D6")),
  b=>b.write("<script>",b.indexOf("Controls")),
  b=>b.write('"onload"',b.indexOf('"accent"')),
  b=>b[68+33*24+21]&=31,
  b=>b[6]=5
]) {
  const b=Buffer.from(image);
  corrupt(b);
  b.writeUInt32LE(crc32(b.subarray(0,-4)),b.length-4);
  assert.throws(()=>checkModule(b));
}
const fx=pedal.install(Uint8Array.from(image));
assert.equal(fx.layout.editor.blocks[0].accent,"#36c9D6");
assert.equal(fx.layout.editor.blocks[1].accent,5);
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
