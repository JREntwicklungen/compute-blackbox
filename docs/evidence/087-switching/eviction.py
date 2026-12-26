# SPDX-License-Identifier: GPL-3.0-only
"""Exercise real Hint replacement and library upgrade in an isolated host binary."""

from pathlib import Path
import subprocess

extra = r"""
    // A hit on the oldest entry must not refresh FIFO order. Each request
    // starts from a blank setup to force a new instance and a Hint lookup.
    calls8=calls16=0;
    for (unsigned i=0;i<67;++i) {
        next=(FxSetup){0};
        unsigned tempo=i<64 ? 150+i : i==65 ? 214 : 150;
        fx_set_tempo(tempo);
        assert(!fx_stage(&next,file,n,0,0));
        unsigned full=i+1-(i>=64);
        assert(calls8==full*1024 && calls16==full*512);
    }
    puts("PASS 64 cold, oldest hit, FIFO wrap, first evicted, full reprobe");
    fx_set_tempo(bpm);
    next=(FxSetup){0};
    missing=0;
    assert(!llp_stage(&p,&next,&missing,NULL) && !missing);
    fx_live=next;
    next=(FxSetup){0};
    version=fx_u32(file+16);
    ++file[16];
    crc=fx_crc32(file,n-4);
    memcpy(file+n-4,&crc,4);
    assert(!store_change_kind(id,file,n,library.entries[0].generation,STORE_FX));
    assert(!llp_resident(&next,0));
    calls8=calls16=bytes6=0;
    assert(!llp_stage(&p,&next,&missing,NULL) && !missing && bytes6==n);
    assert(calls8==1024 && calls16==512);
    assert(next.slot[0]!=fx_live.slot[0] && next.slot[0]->crc==crc);
    assert(fx_u32(fx_live.slot[0]->image+16)==version);
    assert(next.slot[0]->state!=fx_live.slot[0]->state);
    puts("PASS new revision revalidates once, separate live state, new cold profile");
"""
where = Path("build/eviction")
where.mkdir(parents=True, exist_ok=True)
code = Path("tests/lib6_store.c").read_text()
adaptive = (
    Path("tests/adaptive.c")
    .read_text()
    .replace(
        "static LlfxProcess *bind_native",
        """
static unsigned spill_size;
static uint8_t spill_file[16384];
extern LlfxProcess reverse_process;
static LlfxProcess *bind_native""",
    )
    .replace(
        "    return counted_kentaur;",
        """
    if (spill_size && size+4==(unsigned)(spill_file+spill_size-fx_payload(spill_file)) &&
        !memcmp(code,fx_payload(spill_file),size)) return reverse_process;
    return counted_kentaur;""",
    )
)
model = Path("tests/wet_model.h").read_text().replace('#include "adaptive.c"', adaptive)
code = code.replace('#include "wet_model.h"', model)
start = code.rindex("int main(int argc,char **argv)")
code = (
    code[:start]
    + Path(__file__).with_name("revision_tail.c").read_text()
    + code[start:]
)
code = code.replace(
    "    uint8_t seen[256]={0};",
    """
    if (argc==2 && !strcmp(argv[1],"--spill")) return revision_tail();
    uint8_t seen[256]={0};""",
)
at = code.index('    puts("PASS resident identity')
(where / "eviction.c").write_text(code[:at] + extra + code[at:])
make = (
    Path("Makefile")
    .read_text()
    .replace("tests/lib6_store.c", "-Itests build/eviction/eviction.c")
)
make = make.replace("build/host/lib6-store", "build/eviction/check")
make = make.replace(
    "-Itests build/eviction/eviction.c",
    "-DFX_POOL_BYTES=67072 -Itests build/eviction/eviction.c build/eviction/reverse.o",
)
make = make.replace(
    "lib6-store-test:\n",
    "lib6-store-test:\n\t$(CC) $(M6_MODEL) -DLLFX_SAMPLE_RATE=48000 -Dllfx_process=reverse_process -c modules/pedal-effects/reverse-delay.c -o build/eviction/reverse.o\n",
)
subprocess.run(
    ["make", "-f", "-", "lib6-store-test"], input=make, text=True, check=True
)
subprocess.run(["build/eviction/check", "--spill"], check=True)
