"""Generate an unrelated sequence module with interleaved steps and layout groups."""
import json
from pathlib import Path
import sys
import tempfile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"sdk/llfx"))
from build import build, module_metadata

def param(name, maximum):
    return {"name": name, "min": 0, "max": maximum, "default": 0, "step": 1}

steps = [f"Cell {i}" for i in range(16)]
spec = {"abi_minor": 4, "name":"UI PROBE", "id":"0x55495052", "version":1,
        "state_bytes":16, "latency_frames":0, "metadata":{"sequence_controls":True},
        "factory_patterns":[[i-8 for i in range(16)] for _ in range(4)],
        "parameters":[param("Motion",2), *[param(n,48) for n in reversed(steps[:8])],
                      param("Bank",4), dict(param("Trigger",1),unit="retrig"),
                      *[param(n,48) for n in reversed(steps[8:])]]}
ui = {"sequence":{"pattern":"Bank","steps":steps},
      "sections":[{"title":"Performance","fields":["Bank"]},{"title":"More","kind":"advanced","fields":["Motion"]}],
      "controls":{"Motion":{"editable":["Bank",4],"limit":[["Bank",4],1]},
                  "Trigger":{"editable":False}}}
for invalid in [dict(ui, sections=[{"title":"Oops","fields":["Missing"]}]),
                dict(ui, sequence={"pattern":"Bank","steps":[steps[0]]*16}),
                dict(ui, controls={"Motion":{"limit":[["Bank",4],3]}})]:
    try: module_metadata(spec,invalid)
    except ValueError: pass
    else: raise AssertionError("invalid UI accepted")
with tempfile.TemporaryDirectory() as tmp:
    folder=Path(tmp)
    (folder/"module.json").write_text(json.dumps(spec))
    (folder/"module.ui.json").write_text(json.dumps(ui))
    (folder/"probe.c").write_text("void llfx_process(void *s, int *b, unsigned n, const unsigned char *p) {}\n")
    build(folder/"module.json", folder/"probe.c", Path(sys.argv[1]), [], None)

    # 102 packed bits, no native clock, factory bank or pitch-specific fields.
    cells=[f"Pulse {i}" for i in range(32)]
    generic={"abi_minor":4, "name":"PULSE PROBE", "id":"0x50333250","version":1,
             "state_bytes":16,"latency_frames":0,
             "parameters":[dict(param(n,6),min=2,default=2,step=2) for n in reversed(cells)]
                          +[dict(param("Count",32),min=2,default=32)]}
    layout={"sequence":{"steps":cells,"length":"Count","playhead":True}}
    for invalid in [cells[:1],cells+[cells[0]],cells[:-1],cells[:-1]+["Count"]]:
        try: module_metadata(generic,{"sequence":dict(layout["sequence"],steps=invalid)})
        except ValueError: pass
        else: raise AssertionError("invalid variable sequence accepted")
    (folder/"module.json").write_text(json.dumps(generic))
    (folder/"module.ui.json").write_text(json.dumps(layout))
    build(folder/"module.json",folder/"probe.c",Path(sys.argv[1]).with_name("sequence32.llfx"),[],None)

    # UI-only fixtures. All labels, units and wire values live in descriptors.
    for count in (2, 5, 7, 10, 32):
        eq=count in (5,7,10)
        bands=["31","63","125","250","500","1k","2k","4k","8k","16k"][::10//count] if eq else cells[:count]
        if count==7: bands=bands[:7]
        params=[dict(param(n,24),default=12,choices=[f"{v:+d} dB" for v in range(-12,13)]) if eq
                else dict(param(n,6),min=2,default=4,step=2,unit="ms") for n in reversed(bands)]
        probe_spec=dict(generic,abi_minor=5,parameters=params,id=hex(0x47520000+count),name=f"GRAPH {count}")
        graph={"title":"BANDS" if eq else "TIMES","columns":bands}
        layout={"version":2,"primary":[{"view":"graph"}],"graph":graph,
                "controls":{n:{"widget":"bipolar"} for n in bands} if eq else {}}
        if count==7:
            graph["alternate"]="Mode"
            for p,other in zip(reversed(params),["40","80","160","320","640","1.2k","2.4k"]):
                p["lcd_name"]=p["name"]+"|"+other
            params.extend([param("Volume",100),dict(param("Mode",1),choices=["GUITAR","BASS"])])
            layout["primary"].insert(0,"Volume")
            layout["setup"]={"fields":["Mode"]}
            for source in ("Volume",bands[0],"Missing"):
                try: module_metadata(probe_spec,dict(layout,graph=dict(graph,alternate=source)))
                except ValueError: pass
                else: raise AssertionError("invalid graph label selector accepted")
        if count==32:
            layout["controls"][bands[-1]]={"zero":5}
            graph.update(length="Count",playhead=True)
            params.append(dict(param("Count",32),min=2,default=32))
            layout["primary"].append("Count")
        for invalid in [dict(layout,sequence=ui["sequence"]),dict(layout,graph=dict(graph,title="")),
                        dict(layout,controls={bands[0]:{"zero":65536}})]:
            try: module_metadata(probe_spec,invalid)
            except ValueError: pass
            else: raise AssertionError("invalid graph accepted")
        (folder/"module.json").write_text(json.dumps(probe_spec))
        (folder/"module.ui.json").write_text(json.dumps(layout))
        build(folder/"module.json",folder/"probe.c",Path(sys.argv[1]).with_name(f"graph{count}.llfx"),[],None)

# UI 2 reuses the LMD1 ranks and predicates even for nested groups.
tree = {"version":2, "primary":["Motion", {"title":"PATCH","editor":"PERFORMANCE",
        "visible":["Motion",1],"fields":["Bank",{"title":"ADVANCED","fields":["Trigger"]}]},
        {"view":"sequence"}], "sequence":ui["sequence"]}
compiled = module_metadata(spec, tree)
assert b"PERFORMANCE" in compiled
for bad in [dict(tree,primary=tree["primary"][:-1]+steps),
            dict(tree,primary=tree["primary"]+["Motion"]),
            dict(tree,setup={"sync":steps[0]}), dict(tree,version=3)]:
    try: module_metadata(spec,bad)
    except ValueError: pass
    else: raise AssertionError("invalid UI 2 accepted")
try: module_metadata(dict(spec,metadata={"sequence_controls":True,"visible":{steps[0]:[["Motion",1]]}}),tree)
except ValueError: pass
else: raise AssertionError("inconsistent step visibility")

probe=Path(__file__).parent/"fixtures/ui-refs"
spec=json.loads((probe/"module.json").read_text())
layout=json.loads((probe/"module.ui.json").read_text())
for bad in [dict(layout,version=2),dict(layout,primary=layout["primary"]+[{"ref":"DEPTH"}]),
            dict(layout,primary=layout["primary"]+[{"ref":"missing"}]),
            dict(layout,primary=layout["primary"]+[{"title":"X","visible":["GATE",1],"fields":[{"ref":"WAVE"}]}]),
            dict(layout,primary=["DEPTH","GATE",{"title":"X","fields":[{"ref":"WAVE"}]}],setup={"fields":["WAVE"]})]:
    try: module_metadata(spec,bad)
    except ValueError: pass
    else: raise AssertionError("invalid UI 3 reference accepted")
