// SPDX-License-Identifier: GPL-3.0-only
// LIB6 owns the entire allocation map. Borrow a free sector, with no owner
// and no directory update. Every allocator can reclaim it without asking.
// No cache I/O in an IRQ, a module lookup, or a running audio epoch.
// Keep the free-sector tag recognizable. Separate configured steady-state
// estimates from old factory profiles, including builds with reused IDs.
enum { HINT_MAGIC=0x31434d44, HINT_PROFILE=0x04000000, HINT_BATCH=20, HINT_PAGES=STORE_PAYLOAD/256 };
typedef struct {
    uint32_t magic, scope, count;
    FxHint rows[HINT_BATCH];
    uint32_t crc;
} HintPage;
_Static_assert(sizeof(HintPage)==256 && sizeof(FxHint)==12,"DMA cache page");

static int hint_available(void)
{
    return hint_log.sector && store_ready && !library.owner[hint_log.sector];
}

static __attribute__((noinline,minsize,section(".xip_cold"))) void hint_flush(void)
{
    if (!hint_log.scope || !hint_available() || !hint_log.dirty || hint_log.pages>=HINT_PAGES ||
        active_mode>=0 || worker_busy()) return;
    unsigned n=hint_log.dirty;
    if (n>HINT_BATCH) n=HINT_BATCH;
    HintPage p={.magic=HINT_MAGIC,.scope=hint_log.scope^HINT_PROFILE,.count=n};
    unsigned i=hint_cursor+HINT_COUNT-hint_log.dirty;
    for (unsigned j=0;j<n;++j) p.rows[j]=hints[(i+j)%HINT_COUNT];
    p.crc=fx_crc32((const uint8_t *)&p,sizeof p-4);
    unsigned a=store_addr(hint_log.sector)+256*hint_log.pages;
    if (store_program(a,&p,sizeof p) || store_verify(a,(const uint8_t *)&p,sizeof p)) {
        hint_log.sector=0; // No retry on this boot. The cursor is independent.
        return;
    }
    ++hint_log.pages;
    hint_log.dirty-=n;
    hint_log.written=usb_ms;
}

// Read once before the boot preset. A torn page consumes its slot, never
// contributes timings. Repack the newest FIFO only at boot, never at recall.
static __attribute__((noinline,minsize,section(".xip_cold"))) void hint_mount(void)
{
    hint_log.sector=hint_log.pages=hint_log.dirty=0;
    if (!hint_log.scope || !store_ready || active_mode>=0 || worker_busy()) return;
    unsigned s=STORE_SECTORS,a;
    // Leave unrecognised old data alone, even on free sectors. Programming
    // starts at page zero. Torn suffix pages are skipped on the next boot.
    uint32_t first;
    do {
        while (--s>=2 && library.owner[s]) {}
        if (s<2) return;
        a=store_addr(s);
        if (store_read(a,&first,sizeof first)) return;
    } while (first!=HINT_MAGIC && first!=UINT32_MAX);
    HintPage p;
    for (unsigned j=0;j<HINT_PAGES;++j) {
        if (store_read(a+256*j,&p,sizeof p)) return;
        if (p.magic==UINT32_MAX) {
            unsigned k=0;
            while (k<sizeof p && ((uint8_t *)&p)[k]==255) ++k;
            if (k==sizeof p) continue;
        }
        if (first==UINT32_MAX) return;
        hint_log.pages=j+1;
        if (p.magic!=HINT_MAGIC || p.scope!=(hint_log.scope^HINT_PROFILE) || p.count>HINT_BATCH ||
            !fx_crc_ok((const uint8_t *)&p,sizeof p)) continue;
        for (unsigned k=0;k<p.count;++k) {
            FxHint h=p.rows[k];
            if (h.crc && h.t8 && h.t16 && h.t8<=64000 && h.t16<=64000) fx_hint_push(h);
        }
    }
    hint_log.sector=s;
    if (hint_log.pages==HINT_PAGES) {
        if (store_erase(a)) { hint_log.sector=0; return; }
        hint_log.pages=0;
        hint_log.dirty=hint_cursor;
        if (hints[HINT_COUNT-1].crc) hint_log.dirty=HINT_COUNT;
        for (unsigned i=0;i<HINT_COUNT/HINT_BATCH && hint_log.dirty;++i) hint_flush();
    }
}
