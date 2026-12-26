// SPDX-License-Identifier: GPL-3.0-only
// Run the factory → LIB5 → LIB6 → native stock in COMPUMULATOR with hash-checked factory inputs.
import assert from "node:assert/strict";
import {mkdirSync,readFileSync,writeFileSync} from "node:fs";
import {verifyTransition} from "../web/transition.js";
import {guest} from "./ota_guest.mjs";
import {loadBuild} from "../web/catalog.js";
import {deviceArchive,inspectDevice} from "../web/recovery.js";
import {sha256hex,productOf,crc16,logicalImage,ufwEntries} from "../web/pxpkg.js";
import {currentService,revisionPaths,lib5Factory,up6,down6,stock6,readSnapshot,backupPlan,transitionPlan,checkNativeBackup,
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
const {stage,handoff}=guest(emu,original,dir,true,jedec);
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
    if (phase==="--issue27") {
      // Model the verified residue pattern on top of a real guest handoff.
      // No user backup is required. Extend the valid RF log with a mock record.
      assert.equal(originalID,"BlackBox_020");
      const raw=data("factory-stage"),view=new DataView(raw.buffer);
      const logical=logicalImage(read(stock)),entry=ufwEntries(logical).find(e=>e.type===100);
      assert(entry.crcOk);
      for (const a of [0xb7000,0xb8000]) {
        raw.set(raw.subarray(0xba000,0xba020),a);
        raw.set(logical.subarray(entry.off+32,entry.off+(a===0xb7000 ? 4096 : 8192)),a+32);
        view.setUint32(a+4,a,true);
        view.setUint32(a+8,entry.len,true);
        view.setUint16(a,crc16(raw.subarray(a+2,a+32)),true);
      }
      const len=view.getUint32(0xbcf2c,true),end=0xbd000+len;
      const record=new Uint8Array(300).fill(0x61);
      view.setUint32(end,(record.length<<20)|(321<<8)|(crc16(record)&255),true);
      raw.set(record,end+4);
      view.setUint32(0xbcf2c,len+4+record.length,true);
      view.setUint16(0xbcf00,crc16(raw.subarray(0xbcf02,0xbcf50)),true);
      save("factory-stage",raw);
    }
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
  const partial=data("upstage");
  partial.set(plan.transfer.subarray(0x100420,0x100440),0xe3d00);
  assert((await transitionPlan(source,await archive(partial),writer,six,undefined,true)).resume);
  partial[from+0x200]^=1;
  await assert.rejects(transitionPlan(source,await archive(partial),writer,six,undefined,true),/pin/);
  await write(writerID,job,"migrated",plan.transfer);
  protect(data("clean"),data("migrated"));
  await stage(six.product,{firmware:final,flash_in:dir+"migrated",stock_probe:dir+"boot6"});
  verifyTransition(data("boot6"),plan,"LIB6");
  const backup=await archive(data("boot6"));
  assert.equal(await checkNativeBackup(backup,loadBuild),six.version);
  const snapshot=await readSnapshot(backup,"",[]);
  const restore=await pinned(currentService(down6[+modern]));
  await backupPlan(snapshot,backup,restore);
  const other=data("boot6");other[0xff040]^=1;
  await assert.rejects(backupPlan(snapshot,await archive(other),restore));
  if (six.version==="0.8.8") {
    const prior=data("boot6");
    const old=logicalImage(read("web/firmware/0.8.8/COMPUTE-0.8.8-"+profile+"-BlackBox.fwsc"));
    const app=ufwEntries(old).find(e=>e.type===0);
    prior.set(old.subarray(app.off+from,app.off+app.len),from);
    assert.equal(await checkNativeBackup(await archive(prior),loadBuild),six.version);
    prior[from+0x180]^=1;
    await assert.rejects(checkNativeBackup(await archive(prior),loadBuild));
  }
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
