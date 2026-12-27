// SPDX-License-Identifier: GPL-3.0-only
#define llfx_process poly_process
#include "fixtures/midi/poly.c"
#undef llfx_process

static uint8_t poly_tx[256][3];
static unsigned poly_sent, poly_credit, poly_wireless;
static int poly_usb(const uint8_t *b,unsigned n)
{
    if (!poly_credit) return 0;
    --poly_credit;
    assert(n==3 && poly_sent<256);
    memcpy(poly_tx[poly_sent++],b,3);
    return 1;
}
static int poly_ble(const uint8_t *b,unsigned n)
{
    assert(n==3 && b[0]>=128);
    ++poly_wireless;
    return 1;
}
static void poly_event(unsigned status,unsigned a,unsigned b)
{
    LlfxMidiEvent e={.frame=3,.source=status&1,.length=3,.bytes={status,a,b}};
    midi_deliver(&e,0,0);
}
static void poly_run(FxInstance *inst,MidiJob *job,unsigned count)
{
    midi_job_begin(job,inst,0,8,inst->value);
    assert(job->block.count==count && job->block.voice_count==6 && job->block.compact);
    poly_process(NULL,inst->value,NULL,8);
    midi_job_end(job,inst);
    midi_port_set(inst->value,NULL);
}

static int test_poly(const char *file)
{
    unsigned n=read_file(file,fx_transfer,sizeof fx_transfer);
    assert(fx_validate(fx_transfer,n)==FX_OK);
    FxInstance *a=fx_instances,*b=a+1;
    FxSetup g={.slot={a,b,b+1},.enabled=3};
    for (unsigned i=0;i<3;++i) {
        a[i].image=fx_transfer;
        a[i].midi_flags=*fx_midi_meta(fx_transfer);
        a[i].value[0]=3;
    }
    midi_graph_init();
    midi_register(0,poly_usb); midi_register(1,poly_ble);
    poly_credit=256;
    assert(midi_room(&g));
    midi_graph_commit(&g,1,3,1);
    assert(midi_members[0]==63 && midi_members[1]==4032);
    // A foreground USB batch may straddle an audio IRQ. Both readers
    // must keep their cursors until the complete chord is visible.
    midi_voice_batch=1;
    for (unsigned i=0;i<3;++i) poly_event(0x90+i,50+i,81+i);
    poly_run(a,&midi_sync_job,0);
    poly_run(b,&midi_wet_job,0);
    midi_service_output(9);
    assert(!poly_sent && !poly_wireless);
    for (unsigned i=3;i<6;++i) poly_event(0x90+i,50+i,81+i);
    midi_voice_batch=0;
    poly_run(a,&midi_sync_job,6);
    poly_run(b,&midi_wet_job,6);
    midi_service_output(10);
    assert(poly_sent==6 && poly_wireless==6); // shared pitches, one physical owner
    for (unsigned i=0;i<6;++i)
        assert(poly_tx[i][0]==0x90+i && poly_tx[i][1]==50+i && poly_tx[i][2]==81+i);
    g.enabled=7;
    assert(!midi_room(&g)); // no change to the sounding graph on refusal
    g.enabled=3;
    midi_graph_commit(&g,0,3,1);
    for (unsigned i=0;i<6;++i) poly_event(0x80+i,50+i,0);
    for (unsigned i=0;i<6;++i) poly_event(0x90+i,60+i,101+i);
    poly_run(a,&midi_sync_job,12);
    assert(!midi_sync_job.block.reset);
    poly_run(b,&midi_wet_job,12);
    poly_credit=3;
    midi_service_output(11);
    assert(poly_sent==9 && poly_wireless==18 && midi_voice_pending);
    poly_credit=256;
    midi_service_output(12);
    assert(poly_sent==18);
    for (unsigned i=0;i<6;++i)
        assert(poly_tx[6+i][0]==0x80+i && poly_tx[12+i][0]==0x90+i);
    for (unsigned i=0;i<6;++i) {
        poly_event(0xe0+i,1,64);
        poly_event(0xe0+i,2+i,64);
    }
    poly_run(a,&midi_sync_job,12);
    poly_run(b,&midi_wet_job,12);
    midi_service_output(13);
    assert(poly_sent==24);
    for (unsigned i=0;i<6;++i) assert(poly_tx[18+i][0]==0xe0+i && poly_tx[18+i][1]==2+i);
    poly_event(0x90,60,55);
    poly_run(a,&midi_sync_job,1);
    midi_service_output(14);
    assert(poly_sent==26 && poly_tx[24][0]==0x80 && poly_tx[25][2]==55);
    // A worker's completion cannot resurrect a removed bank.
    midi_job_begin(&midi_wet_job,b,0,8,b->value);
    g.enabled=1;
    midi_graph_commit(&g,0,1,1);
    midi_job_end(&midi_wet_job,b);
    midi_service_output(15);
    assert(poly_sent==26 && !midi_members[1]);
    midi_register(0,NULL);
    midi_disconnect(0);
    g.enabled=0;
    midi_graph_commit(&g,0,0,1);
    midi_service_output(16);
    assert(poly_sent==26 && poly_wireless==38);
    midi_register(0,poly_usb);
    midi_service_output(17);
    assert(poly_sent==38);
    for (unsigned i=0;i<6;++i) assert(poly_tx[26+i][0]==0x80+i && poly_tx[32+i][0]==0xe0+i);
    g.enabled=1;
    midi_graph_commit(&g,1,1,1);
    for (unsigned i=0;i<17;++i) poly_event(0x90,i,1);
    poly_run(a,&midi_sync_job,0);
    assert(midi_sync_job.block.reset==MIDI_RESET_ALL && midi_rx_overruns);
    midi_service_output(18);
    assert(poly_sent==38);
    puts("PASS 2 x 6 managed voices, USB/BLE, notes, bend, reattack, back pressure, stale jobs, overload, graph cleanup");
    return 0;
}
