// SPDX-License-Identifier: GPL-3.0-only
// A release is exactly one executable image and a closed set of public fields.
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {createHash} from "node:crypto";
import {existsSync, lstatSync, readFileSync, readdirSync, realpathSync, mkdtempSync, rmSync, writeFileSync} from "node:fs";
import {basename} from "node:path";
import {tmpdir} from "node:os";
import {fileURLToPath} from "node:url";
import {defaultVersion} from "../web/catalog.js";
import {categories} from "../web/llfx-categories.js";
import {describeModule} from "../web/llfx-description.js";
import {libraryName, moduleMemory, requiresGraph, requiresGraphLabels, requiresWidgetHints} from "../web/module-library.js";

const root=fileURLToPath(new URL("../",import.meta.url));
const json=file=>JSON.parse(readFileSync(root+file));
const directory=root+"web/modules/prebuilt";
const digest=bytes=>createHash("sha256").update(bytes).digest("hex");

export function checkInventory(modules) {
  execFileSync("python3",["tools/llfx_inventory.py","--check"],{
    cwd:root,input:JSON.stringify(modules),stdio:["pipe","ignore","inherit"]
  });
}

// Match stage_firmware.py. Each LLFX minimum is a stable X.Y.Z release.
// A prerelease of that exact version falls below the floor. Build metadata
// has no effect on ordering.
const number="(?:0|[1-9][0-9]*)";
const identifier="(?:"+number+"|[0-9]*[A-Za-z-][0-9A-Za-z-]*)";
const release=new RegExp("^("+number+")[.]("+number+")[.]("+number+")"+
  "(?:-("+identifier+"(?:[.]"+identifier+")*))?(?:[+][0-9A-Za-z-]+(?:[.][0-9A-Za-z-]+)*)?$");
export function meetsFirmwareMinimum(version,minimum) {
  const match=release.exec(version);
  if (!match) return false;
  const floor=minimum.split(".").map(BigInt);
  for (let i=0;i<3;i++) {
    const current=BigInt(match[i+1]);
    if (current!==floor[i]) return current>floor[i];
  }
  return !match[4];
}

function releaseRow(bytes,{license,licenseText,addedAt}) {
  const {id,version,name,category,params,layout,developer}=describeModule(bytes); // includes checkModule and CRC
  assert(id && version,"LLFX ID and version must be positive");
  assert.match(name,/^[ -~]+$/);
  const group=categories.find(c=>c.tag===category);
  assert(group,"Unknown LLFX category tag");
  assert(typeof license==="string" && /^[A-Za-z0-9][A-Za-z0-9.+-]{0,79}$/.test(license),"License ID required");
  assert(typeof licenseText==="string" && licenseText.trim() && licenseText.length<=32768 &&
         !/[\x00-\x08\x0b-\x1f]/.test(licenseText),"Public license terms and notices required");
  assert(typeof addedAt==="string" && Number.isFinite(Date.parse(addedAt)) &&
         new Date(addedAt).toISOString()===addedAt,"Invalid release date");
  const memory=moduleMemory(bytes);
  assert(Math.ceil(memory.stateBytes/16)*16+memory.splitStateBytes<=0x3e000,"Combined LLFX state exceeds SRAM");
  // For older ABIs promise only the tested M12 feature baseline.
  const minFirmware=requiresGraph(bytes) ? "0.9.6" : bytes[6]===6 ? "0.9.0" :
                    requiresWidgetHints(bytes) ? "0.8.9" : "0.8.8";
  const firmware=json("web/firmware/"+defaultVersion+"/manifest.json");
  assert(!(requiresGraphLabels(bytes) && firmware.build==="f6224d7764ba"),
         "Alternate GRAPH labels need the updated 0.9.6 firmware");
  const compare=new Intl.Collator("en",{numeric:true});
  const abi=bytes[5]+"."+bytes[6];
  assert(firmware.version===defaultVersion && meetsFirmwareMinimum(defaultVersion,minFirmware) &&
         /^1\.\d+$/.test(firmware.llfxAbi) && compare.compare(firmware.llfxAbi,abi)>=0,
         "Incompatible Recommended firmware");
  return {id,version,name:libraryName(name),category:group.name,origin:"COMPUTE",panelButton:group.button,
          distribution:"prebuilt",license,licenseText,abi,minFirmware,...(developer ? {developer} : {}),
          uiVersion:layout?.editor ? 4 : layout?.version ?? 0,parameterCount:params.length,
          file:"prebuilt/"+id.toString(16).padStart(8,"0")+".llfx",sha256:digest(bytes),...memory,addedAt};
}

export function checkUpdate(row,old) {
  if (!old) return;
  assert.equal(old.distribution,"prebuilt","ID already in source library");
  assert.equal(row.addedAt,old.addedAt,"Changed first release date");
  assert(row.version>old.version || (row.version===old.version && row.sha256===old.sha256),
         "Prebuilt updates require a newer version");
}

export function checkPrebuilt(modules) {
  const images=modules.filter(m=>m.distribution==="prebuilt");
  const paths=[];
  if (existsSync(directory)) {
    assert(lstatSync(directory).isDirectory(),"Invalid prebuilt directory");
    for (const entry of readdirSync(directory,{withFileTypes:true})) {
      assert(entry.isFile() && /^[a-f0-9]{8}\.llfx$/.test(entry.name),"Unexpected prebuilt artifact");
      paths.push("prebuilt/"+entry.name);
    }
  }
  assert.deepEqual(paths.sort(),images.map(m=>m.file).sort(),"Prebuilt inventory mismatch");
  for (const row of images) {
    const bytes=readFileSync(root+"web/modules/"+row.file);
    const expected=releaseRow(bytes,row);
    assert.deepEqual(Object.keys(row).sort(),Object.keys(expected).sort(),"Unexpected prebuilt fields");
    for (const key of Object.keys(expected)) assert.equal(row[key],expected[key],row.file+": invalid "+key);
  }
}

export function prepareRelease(path,metadata,modules) {
  for (const file of [path,metadata])
    assert(lstatSync(file).isFile() && !realpathSync(file).startsWith(root),"Use regular release files outside the public tree");
  assert(path.endsWith(".llfx") && lstatSync(path).size<=65534,"Expected a release .llfx");
  const bytes=readFileSync(path);
  const approval=JSON.parse(readFileSync(metadata));
  assert(Object.keys(approval).length===6 &&
         ["build","id","license","licenseText","sha256","version"].every(k=>Object.hasOwn(approval,k)),
         "Unexpected release metadata fields");
  assert(approval.build==="release","Only approved release builds may be imported");
  assert(digest(bytes)===approval.sha256,"Release SHA-256 mismatch");
  const old=modules.find(m=>m.id===approval.id);
  const row=releaseRow(bytes,{...approval,addedAt:old?.addedAt ?? new Date().toISOString()});
  assert.equal(row.id,approval.id);
  assert.equal(row.version,approval.version);
  checkUpdate(row,old);
  assert(!old || row.version>old.version,"Already published");
  for (const file of ["archive/llfx/legacy/catalog.json","web/compat/abi14/catalog.json"])
    assert(!json(file).modules.some(m=>m.id===row.id),"Reserved LLFX ID");
  checkInventory([...modules.filter(m=>m.id!==row.id),row]);
  return {bytes,row};
}

// Private handoff guard. Verify the actual index before committing one release.
export function checkStaged(path,metadata) {
  const git=(...args)=>execFileSync("git",args,{cwd:root,maxBuffer:16*1024*1024});
  const catalog="web/modules/catalog.json";
  const prior=JSON.parse(git("show","HEAD:"+catalog));
  const {row,bytes}=prepareRelease(path,metadata,prior.modules);
  const target="web/modules/"+row.file;
  const files=git("diff","--cached","--no-renames","--name-only","-z").toString().split("\0").filter(Boolean);
  assert(files.includes(target) && files.includes(catalog) &&
         files.every(f=>[target,catalog,"web/modules/controls.json"].includes(f)),"Unexpected staged release files");
  assert(git("show",":"+target).equals(bytes),"Staged LLFX differs from approval");
  const content=git("show",":"+catalog);
  const staged=JSON.parse(content);
  const entry=staged.modules.find(m=>m.id===row.id);
  if (!prior.modules.some(m=>m.id===row.id)) row.addedAt=entry.addedAt;
  prior.modules=prior.modules.filter(m=>m.id!==row.id);
  prior.modules.push(row);
  // Check exact bytes so duplicate JSON fields cannot hide unapproved material.
  assert(content.equals(Buffer.from(JSON.stringify(prior,null,2)+"\n")),"Unexpected staged catalog changes");
  execFileSync("git",["diff","--exit-code","--quiet","--","web"],{cwd:root});
  execFileSync(process.execPath,["tools/llfx-distribution.mjs"],{cwd:root,stdio:"inherit"});
}

// Use the public Recommended image even while the next firmware is in development.
// Keep emulator inputs and captures out of the evidence upload.
export function runStrict(path) {
  const dir=root+"web/firmware/"+defaultVersion+"/";
  const {packages}=JSON.parse(readFileSync(dir+"manifest.json"));
  const fw=packages.find(p=>p.profile==="Legacy");
  assert.equal(digest(readFileSync(dir+fw.file)),fw.sha256);
  const tmp=mkdtempSync(tmpdir()+"/llfx-strict-");
  try {
    const scenario=tmp+"/probe.json";
    writeFileSync(scenario,JSON.stringify({require_execution:[basename(path)],expect_silence:true}));
    execFileSync(root+"tools/compumulator.sh",["run","--mode","strict","--firmware",dir+fw.file,
      "--module",path,"--scenario",scenario,"--out",tmp+"/capture"],{stdio:"inherit"});
  } finally {
    rmSync(tmp,{recursive:true,force:true});
  }
}
