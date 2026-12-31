// SPDX-License-Identifier: GPL-3.0-only
// Run from the checkout root with the pinned JieLi toolchain.
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {copyFileSync,mkdirSync,mkdtempSync,readFileSync,writeFileSync,rmSync,symlinkSync} from "node:fs";
import {resolve} from "node:path";
import {tmpdir} from "node:os";
import {checkModule,moduleDeveloper,moduleCatalog,isCommunityId,downloadModule,moduleMemory} from "../web/module-library.js";
import {describeModule} from "../web/llfx-description.js";
import {createHash} from "node:crypto";

const dir=mkdtempSync(tmpdir()+"/developer-"), prefix="modules/pedal-effects/volume";
const spec=JSON.parse(readFileSync(prefix+".json"));
function build(extra) {
  writeFileSync(dir+"/module.json",JSON.stringify({...spec,...extra}));
  writeFileSync(dir+"/module.ui.json",readFileSync(prefix+".ui.json"));
  execFileSync("python3",["sdk/llfx/build.py",dir+"/module.json",prefix+".c",dir+"/module.llfx"],{stdio:"pipe"});
  return readFileSync(dir+"/module.llfx");
}
try {
  const legacy=build({});
  assert.deepEqual(legacy,readFileSync("web/modules/pedal-effects-v1/VOLUME.llfx"));
  assert.equal(moduleDeveloper(legacy),undefined);
  assert(!("developer" in describeModule(legacy)));
  for (const developer of ["", " ", "a\0b", "a\nb", "ü".repeat(32)+"!", null, 0, {}])
    assert.throws(()=>build({developer}),/developer/);
  const developer="Я".repeat(32), image=build({developer});
  assert.equal(moduleDeveloper(image),developer);
  assert.equal(describeModule(image).developer,developer);
  assert.deepEqual(checkModule(image),checkModule(legacy));
  assert.deepEqual(describeModule(image).params,describeModule(legacy).params);
  assert.equal(describeModule(image).schema,describeModule(legacy).schema);
  for (const [a,b] of [[0,8],[12,28],[30,legacy.length-4]])
    assert.deepEqual(image.subarray(a,b),legacy.subarray(a,b));
  const corrupted=Buffer.from(image);
  corrupted[image.length-14]=255;
  assert.throws(()=>checkModule(corrupted),/CRC/);
  assert.throws(()=>moduleDeveloper(corrupted));
  const data=build({developer,id:"0x60000000"});
  // Exercise the official catalog writer in a disposable distribution.
  mkdirSync(dir+"/tools");
  mkdirSync(dir+"/web/modules",{recursive:true});
  copyFileSync("tools/catalog-module.mjs",dir+"/tools/catalog-module.mjs");
  for (const input of ["tools/llfx-prebuilt.mjs","web/module-library.js"])
    symlinkSync(resolve(input),dir+"/"+input);
  const catalog=dir+"/web/modules/catalog.json", file=dir+"/web/modules/test.llfx";
  writeFileSync(catalog,JSON.stringify({format:1,modules:[]}));
  function publish(bytes) {
    writeFileSync(file,bytes);
    execFileSync(process.execPath,[dir+"/tools/catalog-module.mjs",file,"FX"],{stdio:"pipe"});
    return JSON.parse(readFileSync(catalog)).modules[0];
  }
  assert.equal(publish(image).developer,developer);
  assert(!("developer" in publish(build({version:checkModule(image).version+1}))));
  assert.throws(()=>publish(data),/Reserved Community ID/);
  const row={...checkModule(data),...moduleMemory(data),developer,abi:data[5]+"."+data[6],origin:"Community",file:"fx.llfx",
    name:"Volume",category:"FX",project:"https://example.org/",description:"Level",
    sha256:createHash("sha256").update(data).digest("hex")};
  assert(isCommunityId(row.id) && isCommunityId(0x6fffffff) && !isCommunityId(0x70000000));
  const read=(rows,official=[])=>{
    globalThis.fetch=async()=>Response.json({format:1,modules:rows});
    return moduleCatalog("https://example.org/catalog.json",false,official);
  };
  assert.deepEqual(await read([]),[]);
  await assert.rejects(read([{...row,abi:"1.7"}]));
  await assert.rejects(read([row],null));
  await assert.rejects(read([row],[row]));
  await assert.rejects(read([row,row]));
  await assert.rejects(read([{...row,project:"javascript:void(0)"}]));
  await assert.rejects(read([{...row,id:1}]));
  const [entry]=await read([row]);
  globalThis.fetch=async()=>new Response(data);
  assert.deepEqual(Buffer.from(await downloadModule(entry)),data);
  await assert.rejects(downloadModule({...entry,abi:entry.abi==="1.5" ? "1.6" : "1.5"}));
  await assert.rejects(downloadModule({...entry,developer:"Another"}));
  await assert.rejects(downloadModule({...entry,sha256:"0".repeat(64)},{reinstall:true}));
  console.log("PASS SDK binary compatibility, UTF-8 attribution, catalog isolation and package checks");
} finally {
  rmSync(dir,{recursive:true,force:true});
}
