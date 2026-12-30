# SPDX-License-Identifier: GPL-3.0-only
"""Compile the production preferences journal against a fault-injected NOR."""
import os
from pathlib import Path
import subprocess
import tempfile


def section(path, start, end):
    text = (Path(__file__).resolve().parents[1] / "firmware" / path).read_text()
    i = text.index(start)
    return text[i:text.index(end, i)]


source = """
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include "ble/radio.h"
#define COMPUTE_BLE 1
#define LLFX_MIDI_MAX_BYTES 32
static int llp_pause(void) {return 1;}
static int store_resume_audio(int mode) {return mode==1;}

enum { PANEL_PREFS_LO=0, PANEL_PREFS_HI=4096, MIDI_GLOBALS=10, MIDI_OFF=128 };
static unsigned live_numbers,live_fsw,recall_last,midi_saved,store_supported=1;
static uint8_t usb_flex_global;
typedef struct { uint8_t value[10]; } MidiGlobal;
static const MidiGlobal midi_defaults={{0,16,20,21,22,23,17,24,128,128}};
static MidiGlobal midi_global;
typedef struct { uint8_t value[16]; } MasterEqPrefs;
static const MasterEqPrefs master_eq_defaults={{0}};
static MasterEqPrefs master_eq_saved, master_eq_prefs;
static int master_eq_valid(const MasterEqPrefs *eq) {return eq->value[0]<25;}
static uint8_t flash[4096];
static unsigned limit=40, unreadable;
static int ota_fread(unsigned off,void *dst,unsigned n) {
    assert(off+n<=sizeof flash);
    if (unreadable) return -1;
    memcpy(dst,flash+off,n);
    return 0;
}
static int fl_write(unsigned off,const uint8_t *src,unsigned n) {
    assert(off+n<=sizeof flash);
    for (unsigned i=0;i<n && i<limit;++i) {
        assert(flash[off+i]==255);
        flash[off+i]=src[i];
    }
    return n>limit;
}
static int fl_erase4k(unsigned off,uint32_t *ticks) {
    assert(!off);
    *ticks=1;
    memset(flash,255,sizeof flash);
    return 0;
}
"""
source += section("core/m5_runtime.h", "static uint32_t fx_crc_update(", "static int fx_crc_ok(")
source += section("core/midi_commands.h", "static int midi_valid(", "static unsigned midi_global_apply(")
source += section("core/ble_service.h", "typedef struct {", "#if COMPUTE_UNIFIED")
source += section("usb/update.h", "static int prefs_read(uint32_t *word) {", "static int bt_settings_save_paused(")
source += "#endif\n"
source += section("usb/update.h", "static int prefs_write_eq(", "static int llp_read(")
source += """
int main(void) {
    memset(flash,255,sizeof flash);
    master_eq_prefs_read();
    assert(!usb_flex_global && !midi_saved);
    assert(!master_eq_program(NULL));
    usb_flex_global=255;
    master_eq_prefs_read();
    assert(midi_saved && !usb_flex_global);
    // MID1 used these offsets differently. A coincidental UF must not
    // survive migration, even if its old CRC is valid.
    MasterEqRecord legacy={.tag=MIDI_TAG_OLD,.midi=midi_defaults};
    legacy.reserved[0]='U'; legacy.reserved[1]='F'; legacy.reserved[2]=255;
    legacy.crc=master_eq_crc(&legacy);
    assert(!fl_write(master_eq_flash_next,(const uint8_t *)&legacy,sizeof legacy));
    master_eq_prefs_read();
    assert(!usb_flex_global && midi_saved);
    for (unsigned i=0;i<256;++i) {
        usb_flex_global=i;
        midi_saved=1;
        live_numbers=1; live_fsw=3; recall_last=1;
        MasterEqPrefs eq={{17}};
        assert(!prefs_write_eq(123,&eq));
        usb_flex_global=0;
        master_eq_prefs_read();
        assert(usb_flex_global==i && live_fsw==3 && live_numbers && recall_last);
        assert(master_eq_saved.value[0]==17);
        midi_global.value[0]=4;
        assert(!master_eq_program(NULL));
        master_eq_prefs_read();
        assert(usb_flex_global==i && midi_global.value[0]==4);
    }
    for (limit=0;limit<24;++limit) {
        unsigned at=master_eq_flash_next;
        usb_flex_global=128;
        assert(master_eq_program(NULL));
        master_eq_prefs_read();
        assert(usb_flex_global==255 && master_eq_flash_next==at+(limit ? 24 : 0));
        unsigned cut=limit;
        limit=24;
        assert(!prefs_write(123));
        limit=cut;
    }
    unreadable=1;
    master_eq_prefs_read();
    assert(!usb_flex_global && midi_saved==2 && prefs_write(123));
    unreadable=0;
    master_eq_prefs_read();
    assert(usb_flex_global==255);
    limit=40;
    bt_settings_load();
    bt.settings.enabled=1;
    assert(bt_settings_dirty() && !bt_settings_write_paused());
    BtBond key={.tag=BT_BOND_TAG};
    assert(!bt_bond_save(&key));
    for (unsigned i=0;i<15;++i) {
        usb_flex_global=128+i;
        assert(!midi_save());
        master_eq_prefs.value[0]=i+1;
        assert(!master_eq_prefs_write());
        master_eq_saved=master_eq_prefs;
        master_eq_prefs_read();
        bt_settings_load();
        assert(bt.saved.enabled && bt_bond.tag==BT_BOND_TAG);
        assert(usb_flex_global==128+i && master_eq_saved.value[0]==i+1);
    }
    assert(!bt_journal_compact());
    master_eq_prefs_read();
    bt_settings_load();
    assert(usb_flex_global==142 && bt.saved.enabled && bt_bond.tag==BT_BOND_TAG);
    assert(!prefs_rewrite(UINT32_MAX,NULL,NULL));
    bt_settings_load();
    assert(!bt.saved.enabled && !bt_bond.tag);
    master_eq_prefs_read();
    assert(!usb_flex_global && !live_numbers && !recall_last && !live_fsw);
}
"""
# Mach-O does not accept the device linker section names.


with tempfile.TemporaryDirectory() as folder:
    binary = Path(folder) / "journal"
    subprocess.run([os.environ.get("CC", "clang"), "-std=c11", "-Wall", "-Wextra",
                    "-Werror", "-I", str(Path(__file__).resolve().parents[1] / "firmware"),
                    "-I", str(Path(__file__).resolve().parents[1] / "firmware/usb"),
                    "-Dsection(name)=", "-fsanitize=undefined", "-x", "c", "-", "-o", binary],
                   input=source, text=True, check=True)
    subprocess.run([binary], check=True)
print("PASS USB MID2 journal, 256 settings, torn appends, read error, BLE/MIDI/EQ compaction and reset")
