// SPDX-License-Identifier: GPL-3.0-only
// Real mixer and publication with a repeatable, silent-input return.
typedef struct { int level; unsigned calls; } SpillSource;

static void spill_source(void *state,const uint8_t *params,int32_t *pcm,unsigned frames)
{
    (void)params;
    SpillSource *source=state;
    ++source->calls;
    for (unsigned j=0;j<2*frames;++j) {
        assert(!pcm[j]);
        pcm[j]=source->level;
    }
}

static int test_spillover(const char *file)
{
    unsigned n=read_file(file,fx_transfer,sizeof fx_transfer);
    assert(!fx_validate(fx_transfer,n));
    // Two milliseconds of consecutive quiet, not a lifetime bound.
    fx_transfer[62]=2;
    fx_transfer[63]=0;
    SpillSource source[3]={{2000,0},{4000,0},{6000,0}};
    for (unsigned i=0;i<3;++i)
        fx_instances[i]=(FxInstance){.image=fx_transfer,.process=spill_source,.state=(void *)&source[i]};
    FxInstance *a=fx_instances,*b=a+1,*c=b+1;
    fx_live=(FxSetup){.slot={a,b,c},.enabled=7};
    FxSetup target={.slot={[7]=a}};
    assert(!spill_plan(&target,0) && !sync_tail_plan(&target));
    assert(spill_plan(&target,1)==6 && sync_tail_plan(&target)==6);
    assert(!sync_tails.ringing && !a->value[LLFX_RESET]);
    sync_tail_commit(&target);
    target.retire=0;
    fx_live=target;
    assert(sync_tails.ringing==6 && a->value[LLFX_RESET]==SYNC_SCRUB);
    int32_t dry[32]={0},out[32];
    sync_tail_finish(dry,out,16,1);
    assert(out[0]==10000 && !source[0].calls && source[1].calls==1 && source[2].calls==1);
    spill_park();
    assert(!sync_tails.ringing && fx_live.slot[7]==a && !fx_live.enabled);

    // Preserve current-generation bypass. A late echo restarts the
    // complete silence window. Measure the routed level on both sides.
    fx_live=(FxSetup){.slot={b},.enabled=1};
    FxSetup off={.slot={b}};
    sync_tail_commit(&off);
    fx_live=off;
    assert(!spill_shed() && sync_tails.ringing==2);
    sync_quiet[1].level=(TailLevel){{8192,0}};
    source[1].level=200;
    for (unsigned i=0;i<5;++i) sync_tail_finish(dry,out,16,1);
    assert(sync_quiet[1].frames==80 && out[0]==100 && !out[1]);
    source[1].level=-300;
    sync_tail_finish(dry,out,16,1);
    assert(!sync_quiet[1].frames && out[0]==-150);
    source[1].level=20;
    for (unsigned i=0;i<6;++i) sync_tail_finish(dry,out,16,1);
    assert(!sync_tails.ringing && b->value[LLFX_RESET]==SYNC_SCRUB);

    // A prior bypass tail belongs to the outgoing setup. A re-used
    // bypass slot cannot keep rendering it under the incoming controls.
    b->value[LLFX_RESET]=0;
    sync_tails.ringing=2;
    spill_park();
    assert(sync_tails.ringing==2);
    assert(!spill_plan(&off,1));
    sync_tail_commit(&off);
    assert(!sync_tails.ringing && b->value[LLFX_RESET]==SYNC_SCRUB);

    // Keep an asynchronous voice only while it has its own instance.
    // A moved bypassed instance must never inherit its outgoing controls.
    assert(2*n<=sizeof fx_transfer);
    uint8_t *async=fx_transfer+n;
    memcpy(async,fx_transfer,n);
    async[35]=1;
    async[60]=64;
    c->image=async;
    fx_live=(FxSetup){.slot={c},.enabled=1};
    wet_commit(&fx_live);
    assert(wet.owner==c && wet.active);
    FxSetup moved={.slot={[9]=c}};
    assert(!spill_plan(&moved,1));
    wet_commit(&moved);
    assert(!wet.owner && !wet.active && moved.slot[9]==c);
    wet_commit(&fx_live);
    assert(spill_plan(&off,1)==4);
    wet_commit(&off);
    fx_live=off;
    fx_live.retire=0;
    assert(wet.owner==c && !wet.active && wet.frames==64);
    wet.tail_gain=(TailLevel){{8192,0}};
    wet.play=1;
    wet.playable=1;
    wet_banks[1].pcm[0]=200;
    wet_banks[1].pcm[1]=10000;
    wet_finish(dry,out,16,1);
    assert(wet.quiet==16 && out[0]==100 && !out[1]);
    // Discard the detached returns under pressure. Keep the current
    // bypass and any outstanding worker lease until actual completion.
    sync_tails.ringing=3;
    wet.work=0;
    wet.inflight=1;
    wet_banks[0].instance=c;
    wet_banks[0].done=0;
    scene_arm=budget_changed=0;
    assert(spill_shed() && scene_arm && budget_changed && sync_tails.ringing==2);
    assert(wet.owner==c && wet.cut && wet.discard && !wet.playable && !spill_shed());
    assert(fx_reserved(&fx_live,2*FX_SLOTS+1)==c);
    wet_banks[0].done=1;
    wet_boundary();
    assert(!wet.owner && !wet.inflight && !wet.playable);
    puts("PASS spillover generation, ownership, routed silence, echo gaps and worker retirement");
    return 0;
}
