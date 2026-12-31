// Compare the checked-out distribution with the catalog, entirely offline.
import {checkInventory,checkPrebuilt,checkUpdate,runStrict} from "../tools/llfx-prebuilt.mjs";
import {sep} from "node:path";
import {fileURLToPath} from "node:url";
import {DemoPedal} from "../web/demo-pedal.js";
import {editorSlot,installedEffects,upload} from "../web/llfx.js";
import {execFileSync} from "node:child_process";
import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {readFile, readdir} from "node:fs/promises";
import {categoryName, checkModule, moduleDeveloper, isCommunityId, moduleMemory, requiresMenuUI, requiresGraph, requiresWidgetHints, requiresReferences, requiresPanelUI, panelButton,
        realFft2048Declared, splitFft256Declared, asyncDuckDeclared, libraryName} from "../web/module-library.js";

const root = new URL("../web/modules/", import.meta.url);
const {format, modules} = JSON.parse(await readFile(new URL("catalog.json", root)));
assert.equal(format, 1);
assert.ok(modules.length, "empty LLFX catalog");
checkInventory(modules);
checkPrebuilt(modules);
// PRs compare against their merge base. The publisher checks the last Pages snapshot.
const [base,pages]=process.argv.slice(2).filter(arg=>arg!=="--strict");
const priorFile=file=>base==="--pages" ? readFile(pages+"/"+file) :
  execFileSync("git",["show",base+":web/modules/"+file],{maxBuffer:16*1024*1024});
const previous=base ? JSON.parse(await priorFile("catalog.json")).modules : [];

async function checkEditor(row,bytes) {
  const old=previous.find(m=>m.id===row.id);
  checkUpdate(row,old);
  const pedal=new DemoPedal(), link=pedal.link();
  if (old && old.version!==row.version) {
    const prior=await priorFile(old.file);
    assert.equal(createHash("sha256").update(prior).digest("hex"),old.sha256);
    pedal.seed([pedal.install(prior)]);
  }
  await upload(link,bytes,1,false,true);
  const installed=await installedEffects(link);
  assert.deepEqual(installed.map(m=>[m.id,m.version]),[[row.id,row.version]]);
  if (!old || old.version===row.version) pedal.seed([pedal.modules.get(row.id)]);
  const slot=await editorSlot(link,0,pedal.rev,true,true,true);
  assert.equal(slot.params.length,row.parameterCount);
  if (process.argv.includes("--strict")) runStrict(fileURLToPath(new URL(row.file,root)));
}

const files = modules.map(row => row.file);
assert.equal(new Set(files).size, files.length, "duplicate catalog path");
assert.equal(new Set(modules.map(row => row.id)).size, modules.length, "duplicate catalog ID");
const published = (await readdir(root, {recursive: true})).filter(path => path.endsWith(".llfx"))
  .map(path => path.split(sep).join("/"));
assert.deepEqual(files.toSorted(), published.sort(), "catalog and distributed LLFX paths differ");

// Archived binaries remain usable as regression fixtures, outside both catalogs.
const archive = new URL("../../archive/llfx/legacy/", root);
const retired = JSON.parse(await readFile(new URL("catalog.json", archive))).modules;
const compat = JSON.parse(await readFile(new URL("../compat/abi14/catalog.json", root))).modules;
const available = new Set([...modules, ...compat].map(row => row.id));
for (const row of retired) {
  assert(!available.has(row.id), row.name);
  const bytes = await readFile(new URL(row.file, archive));
  assert.equal(createHash("sha256").update(bytes).digest("hex"), row.sha256, row.file);
  assert.deepEqual(checkModule(bytes), {id: row.id, version: row.version}, row.file);
}

// A short pedal LCD label may differ from the full name in the editor.
const source = new URL("../modules/", import.meta.url);
const labels = new Map();
for (const file of await readdir(source, {recursive: true})) {
  if (!file.endsWith(".json")) continue;
  const spec = JSON.parse(await readFile(new URL(file.split(sep).join("/"), source)));
  if (spec.id && spec.parameters) {
    assert(!isCommunityId(Number(spec.id)),file+" uses a reserved Community ID");
    labels.set(Number(spec.id), spec);
  }
}

for (const row of modules) {
  const bytes = await readFile(new URL(row.file, root));
  assert.equal(createHash("sha256").update(bytes).digest("hex"), row.sha256, row.file);
  assert.deepEqual(checkModule(bytes), {id: row.id, version: row.version}, row.file);
  assert.equal(row.origin, "COMPUTE", row.file);
  assert.equal(row.developer,moduleDeveloper(bytes),row.file);
  if (labels.has(row.id)) assert.equal(row.developer,labels.get(row.id).developer,row.file);
  assert.ok(Number.isFinite(Date.parse(row.addedAt)), row.file);
  assert.equal(requiresMenuUI(bytes), row.uiVersion>=2, row.file);
  if(row.uiVersion!==4) assert.equal(requiresReferences(bytes), row.uiVersion===3, row.file);
  else assert.equal(bytes[6],6,row.file);
  if (row.distribution==="prebuilt") {
    assert(!labels.has(row.id) && !compat.some(m=>m.id===row.id),"Reserved LLFX ID");
    await checkEditor(row,bytes);
  } else if (requiresGraph(bytes)) assert.equal(row.minFirmware,"0.9.6",row.file);
  else if (bytes[6]===6) assert.equal(row.minFirmware,"0.9.0",row.file);
  else if (requiresWidgetHints(bytes)) assert.equal(row.minFirmware,"0.8.9",row.file);
  else if (bytes[6]===5) assert.equal(row.minFirmware,"0.8.8",row.file);
  else if (requiresReferences(bytes)) assert.equal(row.minFirmware,"0.8.1",row.file);
  else if (bytes[6]===4 && bytes[32]>=2 && bytes.toString("ascii",68+24*(bytes[32]-2),79+24*(bytes[32]-2))==="FOOT SOURCE")
    assert.equal(row.minFirmware,"0.7.0-midi",row.file);
  else if (bytes[33]===7)
    assert.equal(row.minFirmware,"0.5.0-alpha-nam4",row.file);
  else if (splitFft256Declared(bytes))
    assert.equal(row.minFirmware,"0.5.0-alpha-fft3",row.file);
  else if (realFft2048Declared(bytes) || asyncDuckDeclared(bytes))
    assert.equal(row.minFirmware,"0.5.0-alpha-fft",row.file);
  else if (requiresMenuUI(bytes))
    assert.equal(row.minFirmware,requiresPanelUI(bytes)?"0.4.6":"0.4.5",row.file);
  assert.deepEqual(moduleMemory(bytes), {
    packageBytes: row.packageBytes, stateBytes: row.stateBytes, splitStateBytes: row.splitStateBytes,
  }, row.file);
  const [lcd, tag] = bytes.subarray(40, 60).toString("utf8").split("\0");
  const spec = labels.get(row.id);
  assert.equal(row.name, libraryName(row.name), row.file);
  if (spec) assert.equal(row.name, libraryName(spec.name), row.file);
  assert.equal(lcd.toUpperCase(), (spec?.lcd_name ?? row.name).toUpperCase(), row.file);
  assert.equal(row.category, categoryName(tag), row.file);
  assert.equal(row.panelButton, panelButton(tag), row.file);
}
console.log(`PASS ${files.length} published LLFX: exact catalog inventory, identity, CRC, SHA-256 and memory`);
