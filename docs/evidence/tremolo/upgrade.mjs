// SPDX-License-Identifier: GPL-3.0-or-later
// Pass the v1 and v2 package paths. Exercise the editor's ordinary device API.
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {DemoPedal, describeModule} from "../../../web/demo-pedal.js";
import {edit, editorEdit, editorSlot, editorValues, installedEffects, le32, microList,
        microRequest} from "../../../web/llfx.js";
import {checkModule} from "../../../web/module-library.js";

const [v1, v2] = await Promise.all(process.argv.slice(2).map(file => readFile(file)));
const id = 0x54524d31;
assert.deepEqual(checkModule(v1), {id, version:1});
assert.deepEqual(checkModule(v2), {id, version:2});
const a = describeModule(v1), b = describeModule(v2);
const identity = ({name, offset, bits, min, max, step, stable}) =>
  ({name, offset, bits, min, max, step, stable});
assert.deepEqual(b.params.slice(0, 7).map(identity), a.params.map(identity));
assert.equal(a.snapshotTag, "N");
assert.equal(a.schema, 0x11f57031);
assert.equal(b.migrations.find(row => row.schema === a.schema)?.count, 7);

const pedal = new DemoPedal(), link = pedal.link();
const values = async () => (await editorValues(link, 0, pedal.rev)).values;
const saved = [135, 47, 4, 1, 24, 12, 1];
const send = (op, bytes) => editorEdit(link, pedal.rev, op, bytes);
const param = (index, value) => send(edit.param, [0, index, value, 0]);
const assertValues = async expected => assert.deepEqual((await values()).map(p => p.value), expected);

await link.installModule(v1);
const entry = (await installedEffects(link)).find(row => row.id === id);
await send(edit.add, [...le32(id), ...le32(entry.generation), 0]);
// Both RATE fields are editable in their respective Sync setting.
for (const [index, value] of saved.entries()) if (index !== 5) await param(index, value);
await param(5, saved[5]);
await assertValues(saved);
await send(edit.save, [0]);
const label = Uint8Array.from({length:16}, (_, i) => "v1 controls".charCodeAt(i) || 0);
await microRequest(link, 0, pedal.rev, 3, 0, label);

await link.installModule(v2);
await assertValues([...saved, 0]);
const slot = await editorSlot(link, 0, pedal.rev, true, true, true);
assert.deepEqual(slot.params[7].choices, ["OFF", "ON", "TAP"]);
assert.equal(slot.layout.fields[6].group, 63);
assert.equal(slot.layout.fields[7].group, 62);
for (const mode of [0,1,2]) {
  await param(3, mode);
  for (const sync of [0,1]) {
    await param(6, sync);
    const p = await values();
    assert.deepEqual([p[0].hidden,p[4].hidden,p[5].hidden], [!!sync,mode!==1,!sync]);
  }
}
await param(7, 2);
await send(edit.load, [0]);
await assertValues([...saved, 0]);
const [, record] = (await microList(link, 0, pedal.rev)).find(([name]) => name === "v1 controls");
await param(7, 1);
await microRequest(link, 0, pedal.rev, 2, record);
await assertValues([...saved, 0]);
await param(7, 2);
await link.installModule(v1);
await assertValues(saved);
console.log("PASS TREMOLO wire/stable coordinates, upgrade, saved preset, micro preset, SETUP and downgrade");
