// SPDX-License-Identifier: GPL-3.0-only
// Run the factory → LIB5 → LIB6 → native stock in COMPUMULATOR with hash-checked factory inputs.
import assert from "node:assert/strict";
import {mkdirSync,readFileSync,writeFileSync} from "node:fs";
import {verifyTransition} from "../web/transition.js";
import {guest} from "./ota_guest.mjs";
import {loadBuild} from "../web/catalog.js";
import {deviceArchive,inspectDevice} from "../web/recovery.js";
import {sha256hex,productOf} from "../web/pxpkg.js";
import {currentService,revisionPaths,lib5Factory,up6,stock6,transitionPlan,checkNativeBackup,
  migrationPlan,officialImage,serviceImage,stockPlan} from "../web/stock-plan.js";
import {factoryBank} from "../web/stock-assets.js";
import {readDirectory} from "../web/unified.js";

const [emu,stock,assets,profile,phase,target="0.8.6-lib6",part="856014",original=stock]=process.argv.slice(2);
const jedec=parseInt(part,16);
assert(["Legacy","Modern"].includes(profile));
const modern=profile==="Modern", version=modern ? 23 : 20, from=modern ? 0x6000 : 0x4000;
const dir="build/lib6-factory-"+profile.toLowerCase()+(part==="856014"?"":"-"+part+"-"+target)+"/";
mkdirSync(dir,{recursive:true});
const read=path=>new Uint8Array(readFileSync(path));
const data=name=>read(dir+name), save=(name,bytes)=>writeFileSync(dir+name,bytes);
const archive=async bytes=>deviceArchive({bytes,jedec,sha256:await sha256hex(bytes)});
globalThis.fetch=async path=>new Response(read("web/"+path));
const build=await loadBuild("0.8.5-lib6-proxy",modern);
const six=await loadBuild(target,modern);
const firmware="web/firmware/"+build.version+"/"+build.file;
const final="web/firmware/"+six.version+"/"+six.file;
const stockID="BlackBox_0"+version;
const {stage,handoff}=guest(emu,stock,dir,true,jedec);
const image=await officialImage(read(stock),version);
const bank=await factoryBank([new Blob([read(assets)])]);
const pinned=id=>serviceImage(read("web/"+revisionPaths[id]),id);
const factoryID=currentService(lib5Factory);
const factory=await pinned(factoryID);
const writerID=currentService(up6[+modern]),restoreID=currentService(stock6[+modern]);
const writer=await pinned(writerID),rollback=await pinned(restoreID);
const originalID=productOf(read(original));

async function enter(app,source,target,product,ufw) {
  await stage(product,{firmware:app,flash_in:dir+source,stock_probe:dir+target},ufw,0xe0000000);
  return {firmware:app,flash_in:dir+target,ram_service:handoff(target,app===original ? 0xbcf00 : 0xe4f00,ufw)};
}
async function write(id,job,target,transfer) {
  await stage(id,{...job,stock_probe:dir+target},transfer,0xf0000000);
}
function protect(a,b) {
  for (const [lo,hi] of [[0,from],[0xbd000,0xbf000],[0xfd000,0x100000]])
    assert.deepEqual(a.slice(lo,hi),b.slice(lo,hi),"protected range "+lo.toString(16));
}
if (phase!=="--stock") {
  if (phase!=="--after-install") {
    if (modern || original!==stock) {
      await stage(originalID,{firmware:original,stock_probe:dir+"factory-boot"});
      const source=data("factory-boot");
      source.set(bank,0xbf000);
      source.fill(0x62,0xff000);
      save("stock",source);
    } else save("stock",read("build/stock-test/out"));

    const install=await enter(original,"stock","factory-stage",originalID,factory);
    const source=await archive(data("factory-stage"));
    const clean=await migrationPlan(source,source,factory,build,true);
    await write(factoryID,install,"clean",clean.transfer);
    protect(data("factory-stage"),data("clean"));
    assert.equal(readDirectory(data("clean"),true,true,true).files.size,0);
  }
  await stage(build.product,{firmware,flash_in:dir+"clean",stock_probe:dir+"boot5"});
  const source=await archive(data("boot5"));
  assert.equal((await inspectDevice(source)).layout,"LIB5");
  assert.equal(await checkNativeBackup(source,loadBuild),build.version);
  await transitionPlan(source,source,writer,six);
  const job=await enter(firmware,"boot5","upstage",build.product,writer);
  const plan=await transitionPlan(source,await archive(data("upstage")),writer,six,undefined,true);
  await write(writerID,job,"migrated",plan.transfer);
  protect(data("clean"),data("migrated"));
  await stage(six.product,{firmware:final,flash_in:dir+"migrated",stock_probe:dir+"boot6"});
  verifyTransition(data("boot6"),plan,"LIB6");
  assert.equal(await checkNativeBackup(await archive(data("boot6")),loadBuild),six.version);
  console.log("PASS",profile,"native factory → LIB5 → LIB6 with reboot and verification");
}
const stockJob=await enter(final,"boot6","stock-stage",six.product,rollback);
const stockTransfer=await stockPlan(await archive(data("stock-stage")),image,bank,rollback,version,true);
await write(restoreID,stockJob,"returned",stockTransfer);
protect(data("clean"),data("returned"));
assert.deepEqual(data("returned").slice(from,image.length),image.slice(from));
assert.deepEqual(data("returned").slice(0xbf000,0xbf000+bank.length),bank);
await stage(stockID,{firmware:stock,verified_spl:true,flash_in:dir+"returned",stock_probe:dir+"stock-verified"});
console.log("PASS",profile,"native Restore Stock, application and factory bank");
