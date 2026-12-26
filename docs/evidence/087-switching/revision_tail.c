// SPDX-License-Identifier: GPL-3.0-only
// Included only in the native evidence harness. The second release is a
// private in-memory fixture with changed metadata and identical DSP code.
static int revision_tail(void)
{
    spill_size=read_file("web/modules/pedal-effects-v1/reverse-delay.llfx",spill_file,sizeof spill_file);
    unsigned id=fx_u32(spill_file+12), missing=0;
    assert(!store_change(id,spill_file,spill_size,0));
    LlpPreset p;
    llp_empty_defaults(&p);
    p.slot[0].id=id;
    p.enabled[0]=1;
    FxSetup first={0},off={0},second={0};
    assert(!llp_stage(&p,&first,&missing,NULL) && !missing);
    FxInstance *old=first.slot[0];
    assert(old->process==reverse_process);
    fx_put(old->image,old->value,0,250);
    fx_put(old->image,old->value,1,0);
    fx_put(old->image,old->value,old->image[32]-2,1);
    fx_live=first;
    for (unsigned t=0;t<3000;t+=8) {
        int32_t pcm[16]={0};
        if (t==2400) pcm[0]=pcm[1]=2000000;
        fx_process(old,pcm,8);
    }
    sync_tail_commit(&off);
    fx_live=off;
    unsigned ring=1u<<(old-fx_instances);
    assert(sync_tails.ringing==ring && llp_resident(&second,0)==old->image);
    unsigned v=fx_u32(spill_file+16)+1;
    memcpy(spill_file+16,&v,4);
    unsigned crc=fx_crc32(spill_file,spill_size-4);
    memcpy(spill_file+spill_size-4,&crc,4);
    assert(!store_change(id,spill_file,spill_size,library.entries[0].generation));
    assert(!llp_resident(&second,0));
    assert(!llp_stage(&p,&second,&missing,NULL) && !missing);
    FxInstance *fresh=second.slot[0];
    assert(fresh!=old && fresh->state!=old->state && fresh->image!=old->image);
    assert(fresh->crc==crc && fresh->process==reverse_process);
    sync_tail_commit(&second);
    fx_live=second;
    assert(sync_tails.ringing==ring);
    unsigned heard=0;
    for (unsigned t=3000;t<130000;t+=8) {
        int32_t dry[16]={0},out[16]={0};
        fx_process(fresh,dry,8);
        for (unsigned j=0;j<16;++j) assert(!dry[j]);
        const int32_t *mixed=wet_finish(dry,out,8,1);
        for (unsigned j=0;j<16;++j) heard+=mixed[j]!=0;
    }
    assert(heard && !sync_tails.ringing);
    printf("PASS previous REVERSE DELAY revision rings independently, %u nonzero samples, new DSP silent\n",heard);
    return 0;
}
