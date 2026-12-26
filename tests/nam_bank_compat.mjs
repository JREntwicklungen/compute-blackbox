// SPDX-License-Identifier: GPL-3.0-only
// Arguments are the released v1, v2, v3 and v4 LLFX files. See modules/nam/README.md.
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {compileDevPreset} from "../web/dev-preset.js";
import {checkModule} from "../web/module-library.js";
import {packNamBank,readCapture} from "../web/nam.js";

const current=await readFile("web/modules/pedal-effects-v1/NAM-DUAL.llfx");
const reference=readCapture(await readFile("modules/nam/reference.namb"),"Reference.namb");
// Same packed control schema as firmware/core/micro_presets.h.
function schema(b,n,count) {
  let hash=2166136261;
  function feed(bytes) { for (const x of bytes) hash=Math.imul(hash^x,16777619)>>>0; }
  feed([b[6]]);
  for (let p=68;p<68+24*count;p+=24) {
    feed(b.subarray(p,p+16)); feed(b.subarray(p+18,p+22));
    const offset=new DataView(b.buffer,b.byteOffset).getUint16(p+22,true);
    const start=68+24*b[32]+offset-1;
    if (offset) feed(b.subarray(start,start+12*(p===68 ? n : 25)));
  }
  return hash;
}
for (const version of [1,2,3,4]) {
  const prev=await readFile(process.argv[version+1]);
  assert.equal(checkModule(prev).version,version);
  for (const n of [1,2,7]) {
    const models=Array.from({length:n},(_,i)=>({name:"Amp "+i,
      weights:reference.weights.map((x,j)=>j===0 ? x+i : x)}));
    const bank=packNamBank(prev,models), next=packNamBank(current,models);
    const {id}=checkModule(bank);
    assert.equal(checkModule(next).id,id);
    const presetFor=(image,version)=>compileDevPreset({format:1,name:"NAM",
      chain:[{id,version,values:{0:n-1,1:84,2:57},scenes:"BD"}]},new Map([[id,image]]));
    const preset=presetFor(bank,version);
    const presetV5=presetFor(next,5);
    assert.deepEqual(preset.slice(40,47),presetV5.slice(40,47));
    assert.equal(presetV5[60],6);
    const fields=bank[32];
    assert.equal(schema(bank,n,fields),schema(next,n,fields));
  }
}
console.log("PASS NAM v1–v4 bank IDs and preset compatibility with v5");
