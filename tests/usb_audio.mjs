// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import {usbSnapshot,formatUsbReport} from "../web/usb-audio.js";

const bytes=new Uint8Array(135).subarray(3);
const view=new DataView(bytes.buffer,bytes.byteOffset);
function snapshot(changes) {
  for (const [i,n] of Object.entries(changes)) view.setUint32(4*i,n,true);
  return usbSnapshot(bytes);
}
const a=snapshot({0:2,1:16,2:24,3:0xfffffff0,5:4,6:100,7:9,8:7,12:10,
  17:0xfffffffe,18:3,19:48000,20:1,21:500,23:8,24:1,25:10,26:3,27:44100});
const b=snapshot({3:144000000-16,4:300,5:5,6:105,8:6007,9:60,12:16,14:24576,15:512,
  17:4504,20:2,21:144,23:10,24:4,25:6010});
const report=formatUsbReport(a,b);
assert.match(report,/Aufnahme \(IN\) · 751.0 Pakete\/s/);
assert.match(report,/Wiedergabe \(OUT\) · 1000.0 Pakete\/s · 44100 Hz/);
assert.match(report,/Epoche 1 → 2/);
assert.match(report,/Eingang 500 → 144/);
assert.match(report,/Pakete 4506 · Unterläufe 2 · Überläufe 3/);
assert.match(report,/IN verpasst 6/);
assert.match(report,/IRQ9 6000 · SIE-Timeouts 0 · DMA-Fehler 1/);
assert.match(report,/NAM-Jobs 5 · NAM-Frist verpasst 0/);
assert.match(report,/ALNK 12.50 µs · IRQ9 2.50 µs/);
assert.match(report,/48000.0 Hz über 512 ms/);
assert.match(formatUsbReport(a,snapshot({26:0,25:10})),/Wiedergabe .*0\.0 Pakete\/s.*\n  Status am Ende · inaktiv/);
const idle=snapshot({18:0});
assert.match(formatUsbReport(idle,snapshot({3:b[3]+144000000})),/Kein aktiver Stream/);
assert.throws(()=>formatUsbReport(a,a));
assert.throws(()=>usbSnapshot(bytes.subarray(1)));
assert.throws(()=>snapshot({2:0}));
assert.throws(()=>snapshot({0:1,2:24}));
console.log("PASS USB audio v2 counters, timer wrap, XRUN and rate diagnostics");
