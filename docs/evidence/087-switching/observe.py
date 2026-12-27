# SPDX-License-Identifier: GPL-3.0-only
"""Host-only strict interpreter probe derived from 086-lib6/phases.py."""

import os
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, "tools/compumulator")
import cli

FUNCTIONS = """
llp_load llp_stage llp_recall llp_recall_cold llp_cold_cursor llp_preflight llp_displace
park_preset_audio park_audio wait_silent fm1_cpu1_wait llp_flush_scene llp_cache
bank_header bank_record bank_crc llp_valid llp_read llp_module_entry store_file
llp_resident store_read ota_fread fx_crc_update fx_stage fx_stage_image fx_validate
fx_room fx_find_room_except fx_reserved memcmp memcpy memset fx_profile_sync
fx_profile_pitch fx_time_call llp_restore_controls llp_recall_limits llp_write_cursor
bank_select llp_settings preset_clock_set fx_apply_route commit_latency_floor
plan_graph_for probe_route measure_route start_audio start_banks fx_publish
direct_execute chain_add chain_replace chain_remove editor_action hint_flush master_ramp sync_prepare split_collect fx_bind_sidechain fx_budget_key
""".split()

# Observe returns by (rets,sp), including tail calls. RAM access is a direct
# host vector lookup with no bus transactions. Print only id, size and timing.
RUST = """
 fn recall_pc(&self, pc:u32, rets:u32, sp:u32, r:&[u32;16]) {
    use std::cell::RefCell;
    thread_local! {
        static CALLS: RefCell<Vec<(u32,u32,&'static str,u64,u32)>> = RefCell::new(Vec::new());
    }
    let ticks=self.periph.cycles;
    if pc==GRAPH || pc==RAW {
        let m=MASTER-0x1c00000;
        println!("GAIN {} {} {} {} {}",ticks,self.ram.read32(m+8),
                 self.ram.read32(m+4),self.ram.read32(m+16),pc==RAW);
    }
    CALLS.with(|stack| {
        let mut s=stack.borrow_mut();
        if s.is_empty() && pc!=ENTRY && pc!=EDIT_PC && pc!=PANEL_PC && pc!=RAMP {return}
        while s.last().is_some_and(|p|p.0==pc && p.1==sp) {
            let (_,_,name,start,arg)=s.pop().unwrap();
            let peak=if name=="fx_time_call" {r[0]} else {0};
            println!("CALL {} {} {} {} {} {}",s.len(),name,start,ticks,arg,peak);
        }
        let name=match pc {
            MARKERS
            _=>return,
        };
        let arg=match name {
          "fx_time_call"=>r[3],
          "llp_module_entry"|"llp_load"=>r[0],
          "fx_profile_sync"|"llp_restore_controls"=>{
              let image=self.ram.read32(r[0]-0x1c00000);
              self.ram.read32(image+12-0x1c00000)
          },
          "master_ramp"=>r[1],
          "ota_fread"|"memcpy"|"memset"|"memcmp"=>r[2],
          "fx_room"=>r[2],
          _=>0,
        };
        s.push((rets,sp,name,ticks,arg));
    });
 }
"""


def instrument(folder, out, modern=False):
    elf = Path(folder) / "compute.elf"
    tree = Path(out)
    src = cli.binary(modern=modern).parents[2]
    shutil.copytree(src, tree, ignore=shutil.ignore_patterns("target"))
    nm = Path(os.environ["JIELI_TOOLCHAIN"]) / "pi32v2/bin/nm"
    exports = subprocess.check_output([nm, "-n", elf], text=True)
    names = {
        c[2]: int(c[0], 16)
        for line in exports.splitlines()
        if len(c := line.split()) == 3
    }
    markers = "\n".join(f'{names[f]}=>"{f}",' for f in FUNCTIONS if f in names)
    code = RUST.replace("MARKERS", markers)
    for key, name in (("EDIT_PC", "editor_action"), ("PANEL_PC", "direct_execute")):
        code = code.replace(key, str(names.get(name, 0)))
    for key, name in zip(
        ("ENTRY", "RAMP", "GRAPH", "RAW", "MASTER"),
        ("llp_load", "master_ramp", "graph_transfer", "raw_transfer", "master"),
    ):
        code = code.replace(key, str(names[name]))

    def insert(crate, match, added):
        path = tree / f"crates/fm1-{crate}/src/lib.rs"
        text = path.read_text()
        assert text.count(match) == 1
        path.write_text(text.replace(match, added))

    insert(
        "core",
        "pub trait Bus {",
        "pub trait Bus {\n fn recall_pc(&self,_pc:u32,_rets:u32,_sp:u32,_r:&[u32;16]){}",
    )
    site = "let (outside, trip) = self.pc_enter(pc);"
    insert("core", site, "bus.recall_pc(pc,self.rets,self.sp,&self.regs);\n" + site)
    insert("soc", "impl Bus for Soc {", "impl Bus for Soc {" + code)
    subprocess.run(
        ["cargo", "build", "--offline", "--locked", "--release", "-j", "2"],
        cwd=tree,
        check=True,
    )


if __name__ == "__main__":
    instrument(sys.argv[1], sys.argv[2], "modern" in sys.argv[1])
