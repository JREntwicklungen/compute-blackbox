# SPDX-License-Identifier: GPL-3.0-only
"""Run python tests/editor_profile.py [path/to/baseline/web] [--lib6].
Use --lib6 for a two-bank BLE peer with LLP6. The default retains the
original LIB5 measurement for historical comparisons. connectMs excludes
navigation, Playwright click scheduling and opening the mobile inspector.
Idle and edit columns: renderer task %, paints, commands, bidirectional
SysEx or MTU-23 characteristic bytes, DOM mutations, layouts. No physical I/O.
"""
import shutil, struct
from pathlib import Path
import copilot_browser, editor_events_browser
from playwright.sync_api import sync_playwright
from editor_events_browser import connect, EventPedal
from copilot_browser import ORIGIN, serve, MIDI_SETTINGS
from lib6_connection import Pedal

class Model(EventPedal):
    wire=0
    commands=0
    def usb(self, frame):
        initial=self.wire
        reply=super().usb(frame)
        self.wire=initial+len(frame)+len(reply)
        return reply

    def request(self, body):
        self.commands+=1
        before=self.reply_bytes
        reply=self.answer(body)
        self.reply_bytes=before+len(reply)
        for size in (len(body),len(reply)):
            self.wire+=size+6*((size+13)//14)
        return reply

    def answer(self, body):
        if len(body)>7 and body[0]==5 and body[7]==2:
            return [*body[:7],0,*struct.pack('<IBBB',1,140,140,0)]
        reply=super().request(body)
        if body[0]==35 and len(reply)==140:
            reply[20:24]=struct.pack("<I",140*3840)
        return reply


class BankModel(Model):
    """Reuse the LIB6 bank fixture with extended state, MIDI and slot pages."""
    def __init__(self):
        super().__init__()
        self.banks=Pedal(True,True,"0.9.5")

    def answer(self,body):
        if body[0] in (0,9,67) or (body[0]==5 and body[7:]==[2]):
            self.banks.rev=self.rev
            result=self.banks.request(body)
            if body[0]==67:
                result[21]|=128
                result.insert(22,0)
            return result
        if body[0]==35 and body[5]==13:
            return [*body[:7],0,*MIDI_SETTINGS,128,128]
        if body[0]==36 and body[12]==6:
            # Fallback to the legacy control record within ED_SLOT mode 6.
            data=super().answer([*body[:12],4])
            return [*data[:8],0,0,*data[8:]]
        reply=super().answer(body)
        if body[0]==35 and body[5]==12 and len(reply)>8:
            reply[20:24]=[144,100,100,100]
            reply[26]=128|64|2
            reply[60]=100
        return reply


init = """window.mutations=0;
document.addEventListener('click',e=>{
  if(e.target.id!=='connect')return;
  const start=performance.now(),controls=document.getElementById('live-controls');
  const ready=new MutationObserver(()=>{
    if(controls.disabled||!controls.querySelector('#block input[type=range]'))return;
    window.connectMs=Math.round(performance.now()-start);
    ready.disconnect();
  });
  ready.observe(controls,{subtree:true,attributes:true,attributeFilter:['disabled'],childList:true});
},true);
new MutationObserver(m=>mutations+=m.length).observe(document,{subtree:true,attributes:true,childList:true});
window.longTasks=[];new PerformanceObserver(l=>longTasks.push(...l.getEntries().map(e=>e.duration))).observe({type:'longtask'})"""
def renderer_memory(browser):
    """Sum renderer PSS, including native allocations, on Linux."""
    session=browser.new_browser_cdp_session()
    try:
        info=session.send('SystemInfo.getProcessInfo')['processInfo']
        sizes=[]
        for process in info:
            if process['type']=='renderer':
                lines=Path(f"/proc/{process['id']}/smaps_rollup").read_text().splitlines()
                sizes.append(int(next(line for line in lines if line.startswith("Pss:")).split()[1]))
        return round(sum(sizes)/1024,1) if sizes else None
    except (OSError,StopIteration):
        return None
    finally:
        session.detach()


def profile(browser, mode):
    model=BankModel() if mode=="BLE6" else Model()
    if mode in ('USB','BLE','BLE6'):
        page, errors=connect(browser,mode.startswith('BLE'),model,init_script=init)
    else:
        page=browser.new_page(viewport={'width':1280,'height':900})
        page.route(ORIGIN+'/**',serve)
        page.route("https://raw.githubusercontent.com/**",lambda r:r.abort())
        page.add_init_script(init)
        page.goto(ORIGIN+('/demo.html' if mode=='Demo' else '/editor.html'))
    if mode!='Offline':
        page.wait_for_selector('#block input[type=range]',state='attached',timeout=8000)
    elapsed,connect_ms,font_bytes=page.evaluate("""[Math.round(performance.now()), window.connectMs,
        performance.getEntriesByType('resource').filter(e=>e.name.includes('/fonts/'))
          .reduce((n,e)=>n+e.decodedBodySize,0)]""")
    cdp=page.context.new_cdp_session(page)
    cdp.send('Performance.enable')
    trace=[]
    cdp.on('Tracing.dataCollected',lambda e:trace.extend(x for x in e['value'] if x['name'] in ('Paint','CompositeLayers')))
    cdp.send('Tracing.start',{'categories':'devtools.timeline','transferMode':'ReportEvents'})
    def snap():
        m={x['name']:x['value'] for x in cdp.send('Performance.getMetrics')['metrics']}
        marks.append(m['Timestamp'])
        return [m['Timestamp'],m['TaskDuration'],0,model.commands,model.wire,page.evaluate('mutations'),m['LayoutCount']]
    def diff(a):
        b=snap()
        return [round(100*(b[1]-a[1])/(b[0]-a[0]),2),*[int(y-x) for x,y in zip(a[2:],b[2:])]]
    page.wait_for_timeout(500)
    cdp.send('HeapProfiler.collectGarbage')
    page.wait_for_timeout(100)
    marks=[]
    a=snap()
    page.wait_for_timeout(3200)
    idle=diff(a)
    edit=mem=lib=latency=mem_ops=None
    if mode!='Offline':
        a=snap()
        latency=page.evaluate("""async()=>{const times=[],s=document.querySelector('#block input[type=range]');
        s.dispatchEvent(new PointerEvent('pointerdown',{bubbles:true}));
        for(let i=0;i<32;i++){
        const t=performance.now();
        s.value=+s.min+(i%10+1)*s.step;s.dispatchEvent(new Event('input',{bubbles:true}));
        await new Promise(requestAnimationFrame);times.push(performance.now()-t);
        await new Promise(r=>setTimeout(r,36))}return times.sort((a,b)=>a-b)[30].toFixed(1)}""")
        page.evaluate("document.querySelector('#block input[type=range]').dispatchEvent(new Event('change'))")
        page.wait_for_timeout(250)
        edit=diff(a)
        mem_ops=[]
        for tab in ['memory','library','memory']:
            before=model.commands
            t=page.evaluate("""async tab=>{const t=performance.now();document.getElementById('tab-'+tab).click();
              for(let i=0;i<90;i++){await new Promise(requestAnimationFrame);
              if(document.querySelector(tab==='library'?'.package-row':'.memory-tile'))return Math.round(performance.now()-t)}}""",tab)
            if tab=='library':lib=t
            else:
                mem=[mem,t] if mem else t
                mem_ops.append(model.commands-before)
        if mode!='Demo':
            assert not errors and model.writes and model.writes[-1]==2, (errors,model.writes)
    cdp.send('HeapProfiler.collectGarbage')
    m={x['name']:x['value'] for x in cdp.send('Performance.getMetrics')['metrics']}
    cdp.send('Tracing.end')
    page.wait_for_timeout(300)
    for i,stats in enumerate([idle,edit]):
        if stats: stats[1]=sum(marks[2*i]<=x['ts']/1e6<marks[2*i+1] for x in trace)
    print(mode,dict(start=elapsed,connectMs=connect_ms,fontBytes=font_bytes,memoryCommands=mem_ops,idle=idle,edit=edit,p95=latency,memory=mem,library=lib,rendererMiB=renderer_memory(browser),heap=round(m['JSHeapUsedSize']/1048576,2),nodes=m['Nodes'],listeners=m['JSEventListeners'],writes=len(model.writes),long=page.evaluate('longTasks')),flush=True)
    page.close()

if __name__=='__main__':
    import argparse
    parser=argparse.ArgumentParser()
    parser.add_argument('web',nargs='?',type=Path)
    parser.add_argument('--lib6',action='store_true')
    args=parser.parse_args()
    if args.web:
        copilot_browser.WEB=editor_events_browser.WEB=args.web.resolve()
    with sync_playwright() as pw:
        browser=pw.chromium.launch(executable_path=shutil.which("chromium"))
        for mode in (('BLE6',) if args.lib6 else ('Demo','Offline','USB','BLE')):
            profile(browser,mode)
        browser.close()
