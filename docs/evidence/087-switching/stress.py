# SPDX-License-Identifier: GPL-3.0-only
"""Retarget the 084 native twin test to the real LIB6 bank and current pool."""

from pathlib import Path
import os
import subprocess
import sys

here = Path(__file__).resolve().parent
src = here.parent / "084-dma"
out = Path("build/switch-stress")
out.mkdir(parents=True, exist_ok=True)
code = (src / "stress.c").read_text()
assert code.count("    assert(!store_mount());") == 1 and "i<1000;" in code
code = code.replace("#define FX_POOL_BYTES 65936", "#define FX_POOL_BYTES 67072")
code = code.replace(
    "    assert(!store_mount());",
    """
    StoreDirectory d={.magic=STORE_MAGIC,.schema=LIB6_SCHEMA,.revision=1,.inverse=~1u,.next_uid=2,
        .bank={{.uid=1,.length=7,.version=1,.name="DEFAULT"}}};
    d.owner[149]=254;
    d.checksum=store_checksum(&d);
    memcpy(nor+store_addr(0),&d,sizeof d);
    assert(!store_mount());""",
)
code = code.replace("i<1000;", "i<10000;")
# LIB6 reports a failed bank header as damaged, and a failed body as IO.
code = code.replace(
    "    assert(llp_apply(0)==FX_IO);",
    """
    assert(llp_apply(0)==FX_DAMAGED);
    check(1);
    fail_read=0;
    fail_read_after=2;
    assert(llp_apply(0)==FX_IO && !fail_read_after);""",
)
code = code.replace(
    "    return 0;\n}",
    """    stop_audio();
    assert(!store_mount() && !llp_mount());
    for (unsigned i=0;i<7;++i) assert(!store_file(i,NULL,images[i]));
    for (unsigned i=0;i<4;++i) assert(!llp_cache(i) && llp_valid(&LLP_VALUE(i)));
    puts("PASS 10000 mixed + 3200 ordered, remount, library bytes and preset CRC");
    return 0;
}""",
)
(out / "stress.c").write_text(code)
script = (src / "stress.sh").read_text().replace("build/recall", str(out))
script = script.replace("docs/evidence/084-dma/stress.c", str(out / "stress.c"))
script = script.replace(
    "-DFX_SPL2=1", "-DFX_SPL2=1 -DCOMPUTE_UNIFIED=1 -DCOMPUTE_LIB6=1"
)
(out / "stress.sh").write_text(script)
subprocess.run(
    ["sh", out / "stress.sh", os.environ["Q"], os.environ["P"], *sys.argv[1:]],
    check=True,
)
