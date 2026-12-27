# SPDX-License-Identifier: GPL-3.0-only
"""Run python tests/editor_profile.py [path/to/baseline/web].
Idle and edit columns: renderer task %, paints, commands, bidirectional
SysEx or MTU-23 characteristic bytes, DOM mutations, layouts. No physical I/O.
"""
import sys, shutil, struct
from pathlib import Path
import copilot_browser, editor_events_browser
from playwright.sync_api import sync_playwright
from editor_events_browser import connect, EventPedal
from copilot_browser import ORIGIN, serve

class Model(EventPedal):
    wire=0
    def usb(self, frame):
        initial=self.wire
        reply=super().usb(frame)
        self.wire=initial+len(frame)+len(reply)
        return reply

    def request(self, body):
        before=self.reply_bytes
        reply=self.answer(body)
        self.reply_bytes=before+len(reply)
        for size in (len(body),len(reply)):
            self.wire+=size+6*((size+13)//14)
        return reply

    def answer(self, body):
        if len(body)>7 and body[0]==5 and body[7]==2:
            return [*body[:7],0,*struct.pack('<IBBB',1,140,140,0)]
        return super().request(body)

init = """window.mutations=0;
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
    model=Model()
    if mode in ('USB','BLE'):
        page, errors=connect(browser,mode=='BLE',model,init_script=init)
    else:
        page=browser.new_page(viewport={'width':1280,'height':900})
        page.route(ORIGIN+'/**',serve)
        page.route("https://raw.githubusercontent.com/**",lambda r:r.abort())
        page.add_init_script(init)
        page.goto(ORIGIN+('/demo.html' if mode=='Demo' else '/editor.html'))
    if mode!='Offline':
        page.wait_for_selector('#block input[type=range]',state='attached',timeout=8000)
    elapsed=round(page.evaluate("performance.now()"))
    cdp=page.context.new_cdp_session(page)
    cdp.send('Performance.enable')
    trace=[]
    cdp.on('Tracing.dataCollected',lambda e:trace.extend(x for x in e['value'] if x['name'] in ('Paint','CompositeLayers')))
    cdp.send('Tracing.start',{'categories':'devtools.timeline','transferMode':'ReportEvents'})
    def snap():
        m={x['name']:x['value'] for x in cdp.send('Performance.getMetrics')['metrics']}
        marks.append(m['Timestamp'])
        return [m['Timestamp'],m['TaskDuration'],0,len(model.ops),model.wire,page.evaluate('mutations'),m['LayoutCount']]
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
    edit=mem=lib=latency=None
    if mode!='Offline':
        a=snap()
        latency=page.evaluate("""async()=>{let times=[];for(let i=0;i<32;i++){
        const s=document.querySelector('#block input[type=range]'),t=performance.now();
        s.value=+s.min+(i%10+1)*s.step;s.dispatchEvent(new Event('input',{bubbles:true}));
        await new Promise(requestAnimationFrame);times.push(performance.now()-t);
        await new Promise(r=>setTimeout(r,36))}return times.sort((a,b)=>a-b)[29].toFixed(1)}""")
        page.evaluate("document.querySelector('#block input[type=range]').dispatchEvent(new Event('change'))")
        page.wait_for_timeout(250)
        edit=diff(a)
        for tab in ['memory','library','memory']:
            t=page.evaluate("""async tab=>{const t=performance.now();document.getElementById('tab-'+tab).click();
              for(let i=0;i<90;i++){await new Promise(requestAnimationFrame);
              if(document.querySelector(tab==='library'?'.package-row':'.memory-tile'))return Math.round(performance.now()-t)}}""",tab)
            if tab=='library':lib=t
            else:mem=[mem,t] if mem else t
    cdp.send('HeapProfiler.collectGarbage')
    m={x['name']:x['value'] for x in cdp.send('Performance.getMetrics')['metrics']}
    cdp.send('Tracing.end')
    page.wait_for_timeout(300)
    for i,stats in enumerate([idle,edit]):
        if stats: stats[1]=sum(marks[2*i]<=x['ts']/1e6<marks[2*i+1] for x in trace)
    print(mode,dict(start=elapsed,idle=idle,edit=edit,p95=latency,memory=mem,library=lib,rendererMiB=renderer_memory(browser),heap=round(m['JSHeapUsedSize']/1048576,2),nodes=m['Nodes'],listeners=m['JSEventListeners'],writes=len(model.writes),long=page.evaluate('longTasks')),flush=True)
    page.close()

if __name__=='__main__':
    if len(sys.argv)>1:
        copilot_browser.WEB=editor_events_browser.WEB=Path(sys.argv[1]).resolve()
    with sync_playwright() as pw:
        browser=pw.chromium.launch(executable_path=shutil.which("chromium"))
        for mode in ('Demo','Offline','USB','BLE'):
            profile(browser,mode)
        browser.close()
