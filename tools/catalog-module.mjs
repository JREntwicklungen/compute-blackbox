// SPDX-License-Identifier: GPL-3.0-only
// node tools/catalog-module.mjs web/modules/release/My.llfx category [variant [catalog-name]]
// node tools/catalog-module.mjs --prebuilt /release/My.llfx /release/approval.json
import {checkPrebuilt,checkStaged,prepareRelease} from "./llfx-prebuilt.mjs";
import {mkdir,readFile,writeFile,rename} from "node:fs/promises";
import {relative,resolve,sep} from "node:path";
import {fileURLToPath} from "node:url";
import {createHash} from "node:crypto";
import {checkModule,isCommunityId,moduleDeveloper,panelButton,moduleMemory} from "../web/module-library.js";
const [path,category,variant,catalogName]=process.argv.slice(2);
if (path==="--check-staged") {
  if (process.argv.length!==5) throw Error("Supply one LLFX and its release approval JSON");
  checkStaged(category,variant);
  process.exit(0);
}
if (!path || !category) throw new Error("Supply an LLFX file under web/modules and a category.");
const root=fileURLToPath(new URL("../web/modules/",import.meta.url));
const dest=resolve(root,"catalog.json");
const catalog=JSON.parse(await readFile(dest,"utf8"));
let row;
if (path==="--prebuilt") {
  if (!variant || process.argv.length!==5) throw Error("Supply one LLFX and its release approval JSON");
  checkPrebuilt(catalog.modules);
  const release=prepareRelease(category,variant,catalog.modules);
  row=release.row;
  const target=resolve(root,row.file);
  await mkdir(resolve(root,"prebuilt"),{recursive:true});
  const tmp=target+"."+process.pid;
  await writeFile(tmp,release.bytes,{flag:"wx"});
  await rename(tmp,target);
} else {
  const file=relative(root,resolve(path)).split(sep).join("/");
  if (!/^[\w./-]+\.llfx$/i.test(file) || file.includes("..")) throw new Error("Invalid catalog path");
  const bytes=await readFile(path);
  const {id,version}=checkModule(bytes);
  if (isCommunityId(id)) throw Error("Reserved Community ID");
  const [name,tag]=bytes.toString("ascii",40,60).split("\0");
  const sha256=createHash("sha256").update(bytes).digest("hex");
  const previous=catalog.modules.find(m=>m.id===id);
  if (previous?.distribution==="prebuilt" || file.startsWith("prebuilt/")) throw Error("Reserved prebuilt ID or path");
  const addedAt=previous?.addedAt ?? new Date().toISOString();
  row={...previous,id,version,origin:"COMPUTE",addedAt,name:(catalogName || name).toUpperCase(),category,panelButton:panelButton(tag),file,sha256,...moduleMemory(bytes),developer:moduleDeveloper(bytes)};
  if (variant) row.variant=variant;
  if (previous?.version>version)
    throw new Error("A newer version of this module is already published.");
}
catalog.modules=catalog.modules.filter(m=>m.id!==row.id);
catalog.modules.push(row);
if (path!=="--prebuilt") catalog.modules.sort((a,b)=>a.category.localeCompare(b.category) || a.name.localeCompare(b.name) || b.version-a.version);
const tmp=dest+"."+process.pid;
await writeFile(tmp,JSON.stringify(catalog,null,2)+"\n");
await rename(tmp,dest);
