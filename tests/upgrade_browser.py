# SPDX-License-Identifier: GPL-3.0-only
"""After lib6_upgrade.mjs, pass the host lib6-store executable built from 0.8.9.

The old C model lacks direct NOR access. Exercise the temporary service,
browser filesystem, real migration code and exact transfer checked by the
C writer. The USB re-enumerations and raw NOR reads are simulated.
"""
from pathlib import Path
import shutil
import struct
import subprocess
import sys
from playwright.sync_api import sync_playwright
from lib6_connection import CURRENT, Pedal, connect_installer, expect_package
from copilot_browser import ORIGIN


class Models(Pedal):
    def __init__(self, modern, old):
        super().__init__(modern, True, "0.8.9")
        self.process = subprocess.Popen([old, "--storage"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    def close(self):
        self.process.stdin.close()
        assert self.process.wait(timeout=10) == 0

    def request(self, body):
        if body == [0] or body[0] == 9 and body[5] == 1:
            return super().request(body)
        assert body[0] in (9, 35, 67), body
        self.process.stdin.write(struct.pack("<H", len(body)) + bytes(body))
        self.process.stdin.flush()
        length, = struct.unpack("<H", self.process.stdout.read(2))
        return list(self.process.stdout.read(length))


def verify(browser, modern, old):
    pedal = Models(modern, old)
    try:
        page, errors = connect_installer(browser, pedal, "0.8.9")
        expect_package(page, CURRENT, modern)
        profile = "Modern" if modern else "Legacy"
        for name in ("raw", "interrupted", "transfer", "target"):
            path = Path("build/lib6-test") / (profile + "." + name)
            page.route(ORIGIN + "/" + name, lambda route, request, path=path: route.fulfill(path=path))
        page.on("dialog", lambda dialog: dialog.accept())
        page.evaluate("""async ([modern,info]) => {
          const loaded = name => import(performance.getEntriesByType("resource")
            .find(r=>r.name.includes("/"+name+".js")).name);
          const {Updater,pack7,unpack7,UPGRADE,HS_QUERY}=await loaded("pxota");
          const {currentService,down6}=await loaded("stock-plan");
          const {crc32}=await loaded("stock-assets");
          const data=async name=>new Uint8Array(await (await fetch("/"+name)).arrayBuffer());
          const [original,cut,transfer,target]=await Promise.all(
            ["raw","interrupted","transfer","target"].map(data));
          const staged=original.slice();
          staged.set(cut.subarray(0xe0000,0xe5000),0xe0000);
          staged.fill(255,0xe3d00,0xe3d40);
          const folder=await navigator.storage.getDirectory();
          window.showDirectoryPicker=async()=>folder;
          const access=await navigator.requestMIDIAccess({sysex:true});
          const input=access.inputs.get("in"), output=access.outputs.get("out"), old=output.send;
          let live;
          output.send=frame=>{
            if (frame===UPGRADE) return;
            if (!live) return old(frame);
            const ram=live===staged;
            const send=(head,body)=>input.onmidimessage({data:[240,...pack7([...head,...body,
              ~body.reduce((sum,n)=>sum+n,0)&255]),247]});
            const ascii=s=>new TextEncoder().encode(s);
            if (frame===HS_QUERY) {
              const id=ram?currentService(down6[+modern]):"BlackBox_"+(976+Number(modern));
              return send([0,89,17,27,0,0],ascii(id.padEnd(27,"\\0")));
            }
            const header=unpack7(frame.slice(1,-1)).slice(6,13), page=header[5]+256*header[6];
            const reply=(bytes=[])=>{
              const body=[...header,0,...bytes];
              send([0,89,73,body.length&255,body.length>>8,0],body);
            };
            if(header[0]===9) return reply(ram?[16,0,0,0,0,0,64]:
              page===1 ? ascii(info) : [16,255,1,255,255,255,255]);
            if (header[0]!==61) throw Error("Unexpected request");
            if (page===65535) return reply([20,96,133,0,0,0,16,0,...(ram?[4]:[])]);
            if (page===65534) return reply();
            if (ram && page>=2048) {
              const offset=(page-2048)*4096;
              const crc=crc32(live.subarray(offset,offset+4096));
              return reply(new Uint8Array(new Uint32Array([crc]).buffer));
            }
            const count=ram?512:128, at=page%8192*count;
            reply(live.subarray(at,at+count));
          };
          Updater.prototype.serve=async function() {
            live=staged;
            return {finished:true};
          };
          Updater.prototype.write=async function(dev,bytes) {
            let backup;
            for await(const [name,file] of folder.entries())
              if (name.endsWith(".compute-device") && !name.includes(".staged."))
                backup=new Uint8Array(await (await file.getFile()).arrayBuffer());
            if (!backup || !original.every((v,i)=>backup[i+12]===v)) throw Error("Missing verified backup");
            if (bytes.length!==transfer.length || !bytes.every((v,i)=>transfer[i]===v))
              throw Error("Different writer transfer");
            live=target;
            return {finished:true};
          };
        }""", [modern, Pedal(modern, True, CURRENT).info.decode()])
        page.locator("#install").click()
        page.wait_for_function("() => document.querySelector('#install-progress').hidden", timeout=60000)
        msg = page.locator("#msg").inner_text()
        assert "Completed" in msg, (msg, page.locator("#log").text_content()[-950:], errors)
        assert not errors, errors
        print("PASS Chromium 0.8.9 temporary service, verified backup, pinned transfer and readback", profile)
        page.close()
    finally:
        pedal.close()


if __name__ == "__main__":
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        for modern in (False, True):
            verify(browser, modern, sys.argv[1])
        browser.close()
