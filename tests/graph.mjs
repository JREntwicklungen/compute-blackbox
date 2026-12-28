// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {checkModule,requiresGraphLabels} from "../web/module-library.js";
import {upload,validateResource} from "../web/llfx.js";
import {crc32} from "../web/stock-assets.js";

const graph=await readFile("build/host/graph7.llfx");
const fixed=await readFile("build/host/graph5.llfx");
assert(requiresGraphLabels(graph) && !requiresGraphLabels(fixed));
checkModule(graph);
const at=graph.indexOf("BANDS\0")-1;
assert.equal(graph[at],9);
for (const selector of [0,1,8,10]) {
  const damaged=Buffer.from(graph);
  damaged[at]=selector;
  damaged.writeUInt32LE(crc32(damaged.subarray(0,-4)),damaged.length-4);
  assert.throws(()=>checkModule(damaged),/graph label selector/);
}

let build="f6224d7764ba", writes=0;
const link={exchange:async header=>{
  if (header[0]===9) {
    if (!header[5]) return Uint8Array.of(0,0,0,0,0,0,0,128);
    if (header[5]===1) return Uint8Array.of(0,...new TextEncoder().encode(
      "COMPUTE|0.9.6|Legacy|LIB6|1.6|"+build));
    return Uint8Array.of(0,1,255);
  }
  ++writes;
  return Uint8Array.of(0);
}};
await assert.rejects(upload(link,graph),/alternate GRAPH/);
await assert.rejects(validateResource(link,graph,false),/alternate GRAPH/);
assert.equal(writes,0);
await upload(link,fixed);
assert(writes);
build="abcdef123456";
writes=0;
await upload(link,graph);
assert(writes);
console.log("PASS GRAPH selector bounds and same-version update check");
