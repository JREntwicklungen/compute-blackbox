// SPDX-License-Identifier: GPL-3.0-only
export function formatUsbReport(bytes) {
  const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
  const word=i=>view.getUint32(i*4,true);
  if (bytes.length!==132 || word(0)!==1 || !word(2)) throw Error("USB diagnostic firmware required");
  const us=i=>(word(i)/word(2)).toFixed(2);
  const queue=(i,max)=>word(i)<=max ? word(i) : "changing";
  const lines=[
    "USB audio v1 · DMA "+word(1)+" frames · amp "+word(14)+" · services 0x"+(word(15)&0x7fffffff).toString(16),
    ...(word(15)>>>31 ? ["USB isolated after DMA faults. Close both audio streams to retry."] : []),
    "IRQ peak "+us(3)+" µs · minimum gap "+us(4)+" µs · faults "+word(5),
    "NAM jobs "+word(6)+" · misses "+word(7),
    "ASRC batches CPU0 "+word(8)+" · CPU1 submitted "+word(9),
    "Core clock "+(word(11) ? (1000*word(10)/word(11)).toFixed(1)+" Hz" : "pending"),
    "Capture stalls "+word(12)+" · missed IN "+word(13)+" · bad packets "+word(16)
  ];
  for (const [name,i] of [["Capture",17],["Playback",25]]) {
    const flags=word(i+1);
    lines.push(name+" · alt "+word(i)+" · "+word(i+2)+" Hz · epoch "+word(i+3),
      "Enabled "+(flags&1)+" · playing "+((flags>>1)&1)+" · recovery "+((flags>>2)&1),
      "Input "+queue(i+4,512)+" · ready "+queue(i+5,256)+" frames · underruns "+word(i+6)+" · overruns "+word(i+7));
  }
  return lines.join("\n");
}
