// SPDX-License-Identifier: GPL-3.0-only
import {Updater} from "./pxota.js?v=identity-1";
import {usePedal} from "./pedal-session.js?v=editor-081";
import {readFirmwareInfo} from "./firmware-info.js?v=editor-081";
import {storageRequest} from "./llfx.js?v=editor-081";

// SPL_STATS page 2 in firmware/usb/m6_service.h.
export function usbSnapshot(bytes) {
  const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
  if (bytes.length!==132 || view.getUint32(0,true)!==2 || !view.getUint32(8,true))
    throw Error("Diese Messung benötigt die USB-Testfirmware mit Diagnoseformat 2.");
  return Array.from({length:33},(_,i)=>view.getUint32(i*4,true));
}

export function formatUsbReport(a,b) {
  // TIMER4 wraps every ~179 seconds. Use the pedal's own timestamps to
  // exclude browser scheduling and SysEx response latency from the rate.
  const delta=i=>(b[i]-a[i])>>>0;
  const seconds=delta(3)/b[2]/1e6;
  if (a[2]!==b[2] || seconds<5 || seconds>30)
    throw Error("Messdauer unplausibel. Bitte die Messung im Vordergrund wiederholen.");
  const pair=i=>a[i]===b[i] ? b[i] : a[i]+" → "+b[i];
  const lines=["USB-Audio · "+seconds.toFixed(3)+" s"];
  if (!((a[18]|b[18]|a[26]|b[26])&1) && !delta(17) && !delta(25))
    lines.push("Kein aktiver Stream. In der DAW COMPUTE als Audiogerät wählen und erneut messen.");
  for (const [name,i] of [["Aufnahme (IN)",17],["Wiedergabe (OUT)",25]]) {
    const flags=b[i+1], changed=delta(i+3)!==0;
    const state=flags&4 ? "Recovery" : flags&2 ? "läuft" : flags&1 ? "wartet" : "inaktiv";
    lines.push("",name+" · "+(delta(i)/seconds).toFixed(1)+" Pakete/s · "+pair(i+2)+" Hz",
      "  Status am Ende · "+state+" · Epoche "+pair(i+3)+(changed ? " (Stream neu gestartet)" : ""),
      "  Puffer in Frames · Eingang "+pair(i+4)+" · konvertiert "+pair(i+5),
      "  Pakete "+delta(i)+" · Unterläufe "+delta(i+6)+" · Überläufe "+delta(i+7));
  }
  const us=i=>(b[i]/b[2]).toFixed(2)+" µs";
  lines.push("","Zähleränderungen im Messfenster",
    "  IN-Stillstände "+delta(11)+" · IN verpasst "+delta(12)+" · OUT fehlerhaft "+delta(13),
    "  IRQ9 "+delta(8)+" · SIE-Timeouts "+delta(10)+" · DMA-Fehler "+delta(5),
    "  NAM-Jobs "+delta(6)+" · NAM-Frist verpasst "+delta(7),
    "","Gerätestand am Ende",
    "  DMA "+pair(1)+" Frames · Amp-Status "+pair(16),
    "  Gespeicherte Spitzen · ALNK "+us(4)+" · IRQ9 "+us(9),
    "  Letzte ALNK-Messung "+(b[15] ? (1000*b[14]/b[15]).toFixed(1)+" Hz über "+b[15]+" ms" : "ausstehend"));
  return lines.join("\n");
}

async function measure(access,status) {
  const dev=await new Updater(access).find(id=>/^BlackBox_97[67]$/.test(id.text));
  if (!dev) throw Error("Kein COMPUTE-Pedal gefunden. Prüfe USB-Verbindung und MIDI-Zugriff.");
  const {link}=dev;
  let lost=false;
  const disconnect=({port})=>{
    if ((port===link.input || port===link.output) && port.state==="disconnected") lost=true;
  };
  access.addEventListener("statechange",disconnect);
  try {
    const info=await readFirmwareInfo(link);
    const label=info ? "COMPUTE "+info.version+" · "+info.profile+" · "+info.build : dev.id.text;
    const read=async()=>usbSnapshot(await storageRequest(link,13,2,[],1));
    const start=performance.now(), a=await read();
    status.textContent="Messung läuft … DAW noch sechs Sekunden laufen lassen.";
    await new Promise(resolve=>setTimeout(resolve,6000));
    const b=await read();
    if (lost || link.lost || performance.now()-start>30000)
      throw Error("Messung unterbrochen. Bitte das Pedal verbunden lassen und erneut messen.");
    return label+"\n"+formatUsbReport(a,b);
  } catch (error) {
    if (error.pedalStatus || /MIDI|acknowledgement/.test(error.message))
      throw Error("Keine USB-Diagnose empfangen. Prüfe die Testfirmware und die USB-Verbindung.");
    throw error;
  } finally {
    access.removeEventListener("statechange",disconnect);
    link.close();
  }
}

if (typeof document!=="undefined") {
  const $=id=>document.getElementById(id);
  const run=$("measure"), copy=$("copy"), report=$("report"), status=$("status");
  run.onclick=async()=>{
    run.disabled=copy.hidden=report.hidden=true;
    status.className="msg";
    status.textContent="Suche COMPUTE über USB-MIDI …";
    try {
      if (!navigator.requestMIDIAccess) throw Error("Bitte den lokalen Testlink in Chrome öffnen.");
      const access=await navigator.requestMIDIAccess({sysex:true});
      const result=await usePedal(()=>measure(access,status),true);
      if (!result) throw Error("USB-MIDI ist belegt. Bitte nach dem laufenden Vorgang erneut messen.");
      report.textContent=result;
      report.hidden=copy.hidden=false;
      status.textContent="Messung beendet.";
    } catch (error) {
      status.className="msg err";
      status.textContent=error instanceof DOMException ? "Bitte MIDI-Zugriff mit SysEx erlauben." : error.message;
    } finally { run.disabled=false; }
  };
  copy.onclick=async()=>{
    try {
      await navigator.clipboard.writeText(report.textContent);
      status.textContent="Bericht kopiert.";
    } catch {
      window.getSelection().selectAllChildren(report);
      status.textContent="Bericht markiert. Bitte mit ⌘C oder Strg+C kopieren.";
    }
  };
}
