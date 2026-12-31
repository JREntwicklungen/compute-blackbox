// SPDX-License-Identifier: GPL-3.0-only
// Exercise both releases in a disposable distribution. No new library entry.
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {createHash} from "node:crypto";
import {cpSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {crc32} from "node:zlib";
import {defaultVersion} from "../web/catalog.js";
import {controlKey} from "../web/control-cache.js";
import {updateInstalled} from "../web/editor.js";
import {DemoPedal} from "../web/demo-pedal.js";
import {edit,editorEdit,editorSlot,editorValues,installedEffects,le32,upload} from "../web/llfx.js";
import {downloadModule,moduleCatalog} from "../web/module-library.js";
import {checkUpdate,meetsFirmwareMinimum,runStrict} from "../tools/llfx-prebuilt.mjs";

for (const version of ["0.9.9-alpha","0.9.9-alpha.2+test.1","0.9.10","0.9.6","0.9.6+build.1"])
  assert(meetsFirmwareMinimum(version,"0.9.6"),version);
for (const version of ["0.9.6-rc.1","0.9.5","0.9.9alpha","0.9.9-","0.9.9-01","0.09.9","0.9.9+"])
  assert(!meetsFirmwareMinimum(version,"0.9.6"),version);

const tmp=mkdtempSync(join(tmpdir(),"llfx-release-"));
const cwd=join(tmp,"public");
const git=(...args)=>execFileSync("git",["-c","user.name=Test","-c","user.email=test@example.invalid",...args],{cwd,stdio:"pipe"});
const run=(...args)=>execFileSync(process.execPath,args,{cwd,stdio:"pipe"});
const read=file=>readFileSync(join(cwd,file));
const json=file=>JSON.parse(read(file));
const catalog="web/modules/catalog.json";
const id=0x54535439;
const input=join(tmp,"release.llfx"), approval=join(tmp,"approval.json");
const stage=()=>run("tools/catalog-module.mjs","--prebuilt",input,approval);
const originalFetch=globalThis.fetch;
try {
  mkdirSync(cwd);
  for(const path of ["Makefile","modules","sdk/llfx","archive/llfx","web","tests/editor.mjs","tests/dev-preset.mjs","tools/basic-pack.json",
    "tools/llfx_inventory.py","tools/llfx-prebuilt.mjs","tools/catalog-module.mjs","tools/llfx-distribution.mjs",
    "tools/editor-offline.mjs","tests/agent_llfx.mjs"]) {
    cpSync(path,join(cwd,path),{recursive:true,filter:f=>!/^web\/(firmware|audio)$/.test(f)});
  }
  const manifest="web/firmware/"+defaultVersion+"/manifest.json";
  cpSync(manifest,join(cwd,manifest));
  git("init","-q");
  git("add",catalog,"web/modules/controls.json");
  git("commit","-qm","Source baseline");
  const baseline=json(catalog);
  const template=baseline.modules.find(m=>m.name==="COMPUTRESSOR");
  const bytes=read("web/modules/"+template.file);
  bytes.fill(0,40,60);
  bytes.write("TEST FX\0CMP",40);
  const pack=read("web/basic/manifest.json");
  const client=new DemoPedal();
  const editor=client.link();
  const list=()=>moduleCatalog("https://test.invalid/modules/catalog.json");
  globalThis.fetch=async url=>new Response(read("web"+new URL(url).pathname));
  function prepare(version,extra={}) {
    bytes.writeUInt32LE(id,12);
    bytes.writeUInt32LE(version,16);
    bytes.writeUInt32LE(crc32(bytes.subarray(0,-4)),bytes.length-4);
    writeFileSync(input,bytes);
    writeFileSync(approval,JSON.stringify({id,version,sha256:createHash("sha256").update(bytes).digest("hex"),
      build:"release",license:"GPL-3.0-only",licenseText:"Local test only. See LICENSE.",...extra}));
  }
  for(const invalid of [{build:"debug"},{sha256:"0".repeat(64)},{version:2},{license:""},{model:"private"}]) {
    prepare(1,invalid);
    assert.throws(stage);
  }
  for (const [offset,bad] of [[6,7],[68+18,0],[39,4]]) {
    const saved=bytes[offset];
    bytes[offset]=bad;
    prepare(1);
    assert.throws(stage);
    bytes[offset]=saved;
  }
  prepare(0);
  assert.throws(stage);
  prepare(1);
  writeFileSync(input,bytes.subarray(0,-1));
  assert.throws(stage,/SHA-256/);
  assert.deepEqual(json(catalog),baseline);
  let previous, changed;
  for (const version of [1,2]) {
    prepare(version);
    stage();
    assert.throws(stage,/Already published/);
    if (previous) run("tests/agent_llfx.mjs","--pages",join(tmp,"pages"));
    else {
      run("tests/agent_llfx.mjs");
      cpSync(join(cwd,"web/modules"),join(tmp,"pages"),{recursive:true});
    }
    run("tools/llfx-distribution.mjs","--refresh");
    run("tools/llfx-distribution.mjs");
    run("tools/editor-offline.mjs","web");
    assert.deepEqual(read("web/basic/manifest.json"),pack);
    const row=(await list()).find(m=>m.id===id);
    assert.equal(row.distribution,"prebuilt");
    assert.equal(row.version,version);
    git("add",catalog,"web/modules/controls.json","web/modules/"+row.file);
    const guard=()=>run("tools/catalog-module.mjs","--check-staged",input,approval);
    guard();
    const cleanCatalog=read(catalog);
    writeFileSync(join(cwd,catalog),cleanCatalog.toString().replace('{','{"format":"unapproved",'));
    git("add",catalog);
    assert.throws(guard,/Unexpected staged catalog changes/);
    writeFileSync(join(cwd,catalog),cleanCatalog);
    git("add",catalog);
    git("add","web/offline-index.json");
    assert.throws(guard,/Unexpected staged release files/);
    git("restore","--staged","web/offline-index.json");
    run("tests/agent_llfx.mjs","HEAD");
    git("commit","-qm","Test release "+version);
    assert.equal(row.parameterCount,bytes[32]);
    assert.equal(row.license,"GPL-3.0-only");
    assert.equal(json("web/offline-library.json")["modules/"+row.file],row.sha256);
    const key=controlKey(id,bytes.readUInt32LE(bytes.length-4));
    assert.equal(json("web/modules/controls.json")[key][1].params.length,row.parameterCount);
    if (previous) {
      run("tests/editor.mjs");
      assert.match(await updateInstalled(editor,await list(),()=>{},upload,true),/Updated 1 of 1/);
      assert.match(await updateInstalled(editor,await list(),()=>{},upload,true),/up to date/);
    } else await upload(editor,await downloadModule(row),1,false,true);
    const entries=await installedEffects(editor);
    assert.deepEqual(entries.map(m=>[m.id,m.version]),[[id,version]]);
    if(!previous) {
      await editorEdit(editor,client.rev,edit.add,[...le32(id),...le32(entries[0].generation),0]);
      const slot=await editorSlot(editor,0,client.rev,true,true,true);
      assert.equal(slot.params.length,row.parameterCount);
      const p=slot.params[0];
      changed=p.value===p.min?p.max:p.min;
      await editorEdit(editor,client.rev,edit.param,[0,0,changed&255,changed>>8]);
    } else {
      checkUpdate(row,previous);
      assert.throws(()=>checkUpdate(previous,row),/newer version/);
      assert.equal(row.addedAt,previous.addedAt);
    }
    assert.equal((await editorValues(editor,0,client.rev)).values[0].value,changed);
    previous=row;
  }
  const path=join(cwd,"web/modules",previous.file);
  if (process.argv.includes("--strict")) runStrict(path);
  const data=json(catalog), row=data.modules.find(m=>m.id===id);
  for (const patch of [{abi:"2.0"},{parameterCount:99},{packageBytes:1},{stateBytes:1},{splitStateBytes:1},
    {minFirmware:"9.9.9"},{uiVersion:4},{sha256:"0".repeat(64)},{distribution:"unknown"},{distribution:"source"}]) {
    writeFileSync(join(cwd,catalog),JSON.stringify({...data,modules:data.modules.map(m=>m===row?{...row,...patch}:m)}));
    assert.throws(()=>run("tests/agent_llfx.mjs"));
  }
  writeFileSync(join(cwd,catalog),JSON.stringify(data));
  bytes[40]^=1;
  writeFileSync(path,bytes);
  assert.throws(()=>run("tests/agent_llfx.mjs"),/CRC mismatch/);
  writeFileSync(join(cwd,"web/modules/prebuilt/private.map"),"");
  assert.throws(()=>run("tests/agent_llfx.mjs"),/Unexpected prebuilt artifact/);
  console.log("PASS isolated prebuilt import, validation, editor install/update, controls, Basic Pack and offline export");
} finally {
  globalThis.fetch=originalFetch;
  rmSync(tmp,{recursive:true,force:true});
}
