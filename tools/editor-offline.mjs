// SPDX-License-Identifier: GPL-3.0-only
// Run against the exact tree exported for Pages, after llfx-distribution.
import {createHash} from "node:crypto";
import {readFileSync, readdirSync, statSync, writeFileSync} from "node:fs";
import {posix as paths} from "node:path";
import assert from "node:assert/strict";

const {dirname, join}=paths;
const root=process.argv[2] || "web";
const read=file=>readFileSync(join(root,file));
const SHA=bytes=>createHash("sha256").update(bytes).digest("hex");
const write=(name,data)=>{
  const bytes=JSON.stringify(data);
  writeFileSync(join(root,"offline-"+name+".json"),bytes);
  return SHA(bytes);
};

// Follow local static and lazy imports and CSS URLs. The import map only
// revises query strings. Navigation links never pull in the installer.
function application(...roots) {
  const files={};
  function visit(file) {
    if (files[file]) return;
    assert(!file.startsWith("..") && !/\.(bin|fwsc)$/.test(file),file);
    const bytes=read(file);
    files[file]=SHA(bytes);
    const follow=ref=>visit(join(dirname(file),ref.split("?")[0]));
    if (file.endsWith(".webmanifest")) {
      for (const icon of JSON.parse(bytes).icons) follow(icon.src);
    }
    const pattern=file.endsWith(".html") ? /<(?:script|img|link)\b[^>]*?\b(?:src|href)="([^"]+)"/g :
      file.endsWith(".js") ? /\b(?:from\s*|import\s*\(?\s*)["'](\.\.?\/[^"']+)["']/g :
      file.endsWith(".css") ? /url\(["']?([^"')]+)["']?\)/g : null;
    if (pattern) for (const [,ref] of bytes.toString().matchAll(pattern)) follow(ref);
  }
  roots.forEach(visit);
  return files;
}
const library={};
for (const dir of ["modules","compat/abi14","compat/foot-local","basic"]) {
  for (const file of readdirSync(join(root,dir),{recursive:true}).sort()) {
    const path=join(dir,file.replaceAll("\\","/"));
    if (!statSync(join(root,path)).isFile()) continue;
    library[path]=SHA(read(path));
  }
}
for (const path of ["modules/catalog.json","compat/abi14/catalog.json","basic/manifest.json","compat/abi14/manifest.json"]) {
  for (const row of JSON.parse(read(path)).modules) {
    const dir=path.endsWith("catalog.json") && !row.archived ? "modules" : dirname(path);
    assert.equal(library[join(dir,row.file)],row.sha256,path+" "+row.file);
  }
}
const editor=application("editor.html","demo.html","demo.webmanifest");
// Local capture conversion is pinned by nam.js, even if the public NAM
// package is replaced while an earlier editor is still running.
const engine="modules/pedal-effects-v1/NAM-DUAL.llfx";
assert(read("nam.js").toString().includes(library[engine]));
editor[engine]=library[engine];
write("index",{
  editor:write("editor",editor),
  chocolate:write("chocolate",application("chocolate.html")),
  library:write("library",library)
});
