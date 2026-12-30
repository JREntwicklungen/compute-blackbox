// SPDX-License-Identifier: GPL-3.0-only
extern int fluerescent_running(const void *state);

static void micro_foot(FxInstance *inst,uint8_t presses,unsigned held,int running)
{
    int32_t audio[16]={0};
    assert(llfx_foot_presses(inst->value,LLFX_FOOT_UP)==presses);
    assert(llfx_foot_held(inst->value,LLFX_FOOT_UP)==held);
    fluerescent_process(inst->state,inst->value,audio,8);
    if (fluerescent_running(inst->state)!=running)
        fprintf(stderr,"FLÜRESCENT MICRO at %u ms, LIVE FSW %u, presses %u, held %u: expected transport %d, got %d\n",
                usb_ms,live_fsw,presses,held,running,fluerescent_running(inst->state));
    assert(fluerescent_running(inst->state)==running);
}

static int test_live_foot(const char *file)
{
    memset(nor,255,sizeof nor);
    store_supported=require_drained=1;
    assert(!llp_boot() && !store_mount());
    fluerescent_size=read_file(file,fluerescent_file,sizeof fluerescent_file);
    assert(!fx_validate(fluerescent_file,fluerescent_size) && fx_u32(fluerescent_file+16)==5);
    assert(!store_edit(fx_u32(fluerescent_file+12),fluerescent_file,fluerescent_size,0));
    assert(!chain_add(0,0));
    FxInstance *inst=fx_live.slot[0];
    assert(inst->process==fluerescent_process && inst->hold_field && inst->foot_cc);
    assert(!fx_edit_control(inst,inst->hold_field-1,1,0)); // LATCH
    assert(!llp_save(0,1) && !llp_save(1,1) && !llp_apply(0));
    live_mode=1;
    panel_home();
    unsigned now=1000;
    for (live_fsw=0;live_fsw<2;++live_fsw) {
        inst=fx_live.slot[0];
        uint8_t presses=llfx_foot_presses(inst->value,LLFX_FOOT_UP);
        unsigned scene=llp_edit.scene;
        int preset=llp_active;
        micro_foot(inst,presses,0,0);
        keys_at(FOOT_UP,now);
        keys_at(FOOT_UP,now+298);
        micro_foot(inst,presses,0,0);
        // Raw release falls before 300 ms, debounced release falls after it.
        panel_buttons(0,(now+299)*1000u*FM1_TICKS_PER_US);
        keys_at(0,now+=309);
        assert(live_fsw ? llp_active!=preset : llp_edit.scene==(scene+1)%4);
        inst=fx_live.slot[0];
        micro_foot(inst,presses,0,0);
        preset=llp_active;
        scene=llp_edit.scene;
        for (int running=1;running>=0;--running) {
            keys_at(FOOT_UP,now+=100);
            keys_at(FOOT_UP,now+299);
            micro_foot(inst,presses,0,!running);
            keys_at(FOOT_UP,now+300+!running);
            micro_foot(inst,++presses,1,running);
            assert(lcd_inverted);
            keys_at(FOOT_UP,now+=1100);
            micro_foot(inst,presses,1,running);
            keys_at(0,++now);
            micro_foot(inst,presses,0,running);
            assert(!lcd_inverted && llp_active==preset && llp_edit.scene==scene);
        }
    }

    live_fsw=0;
    unsigned source=inst->foot_cc-2, cc=source+1;
    assert(!fx_edit_control(inst,source,2,0) && !fx_edit_control(inst,cc,18,0));
    uint8_t presses=llfx_foot_presses(inst->value,LLFX_FOOT_UP);
    micro_foot(inst,presses,0,0);
    for (unsigned midi=0;midi<2;++midi) {
        // Exercise both contact orders and both possible final releases.
        keys_at(FOOT_UP,now+=100);
        if (!midi) {
            controller(midi,18,127);
            micro_foot(inst,++presses,1,1);
        }
        keys_at(FOOT_UP,now+=300);
        if (midi) {
            micro_foot(inst,++presses,1,0);
            controller(midi,18,127);
            keys_at(0,++now);
            micro_foot(inst,presses,1,0);
        }
        controller(midi,18,0);
        micro_foot(inst,presses,!midi,!midi);
        keys_at(0,++now);
        micro_foot(inst,presses,0,!midi);
    }

    // At the hold deadline the tuner chord owns the pending local action.
    unsigned scene=llp_edit.scene;
    keys_at(FOOT_UP,now+=100);
    keys_at(FEET,now+=300);
    keys_at(FEET,now+=700);
    assert(page==TUNER);
    keys_at(FOOT_UP,++now);
    keys_at(0,++now);
    micro_foot(inst,presses,0,0);
    assert(page==TUNER && llp_edit.scene==scene);
    panel_home();
    keys_at(FOOT_DOWN,now+=100);
    keys_at(FEET,now+=300);
    assert(!tap_mode);
    keys_at(FEET,now+=700);
    assert(page==TUNER);
    keys_at(0,++now);
    panel_home();

    // A scene or assignment change while waiting cannot deliver a stale edge.
    keys_at(FOOT_UP,now+=100);
    assert(!llp_scene((scene+1)%4));
    keys_at(FOOT_UP,now+=350);
    keys_at(0,++now);
    assert(llp_edit.scene==(scene+1)%4);
    micro_foot(inst,presses,0,0);
    keys_at(FOOT_UP,now+=100);
    assert(!fx_edit_control(inst,source,3,0) && !fx_edit_control(inst,source,0,0));
    keys_at(FOOT_UP,now+=350);
    keys_at(0,++now);
    micro_foot(inst,presses,0,0);

    // A recall between the raw edge and debounce must disarm the gesture too.
    panel_buttons(FOOT_UP,(now+=100)*1000u*FM1_TICKS_PER_US);
    assert(!llp_scene(scene));
    keys_at(FOOT_UP,now+=5);
    keys_at(FOOT_UP,now+=310);
    micro_foot(inst,presses,0,0);
    keys_at(0,++now);
    assert(llp_edit.scene==scene);

    // A single low sample is contact bounce, not a new gesture.
    panel_buttons(FOOT_UP,(now+=100)*1000u*FM1_TICKS_PER_US);
    assert(!llp_scene((scene+1)%4));
    panel_buttons(0,(++now)*1000u*FM1_TICKS_PER_US);
    keys_at(FOOT_UP,now+=5);
    keys_at(FOOT_UP,now+=310);
    micro_foot(inst,presses,0,0);
    keys_at(0,++now);
    assert(llp_edit.scene==(scene+1)%4);

    // A temporary page change during debounce must also stay cancelled.
    panel_buttons(FOOT_UP,(now+=100)*1000u*FM1_TICKS_PER_US);
    page=SETTINGS;
    panel_buttons(FOOT_UP|KEY_MOD,(++now)*1000u*FM1_TICKS_PER_US);
    panel_home();
    keys_at(FOOT_UP,now+=5);
    keys_at(0,now+=90);
    assert(llp_edit.scene==(scene+1)%4);
    micro_foot(inst,presses,0,0);

    live_mode=0;
#ifdef LLFX_HAS_RECALL_PORT
    panel_home();
    assert(!llp_save(llp_active,0)); // Persist the test's CC change before navigation.
    int preset=llp_active;
    for (unsigned duration=300;duration<=301;++duration) {
        keys_at(FOOT_UP,now+=100);
        keys_at(FOOT_UP,now+299);
        micro_foot(inst,presses,0,duration==301);
        // The first raw release at the threshold still counts as a hold.
        panel_buttons(duration==300 ? 0 : FOOT_UP,(now+=duration)*1000u*FM1_TICKS_PER_US);
        micro_foot(inst,++presses,1,duration==300);
        keys_at(0,++now);
        micro_foot(inst,presses,0,duration==300);
        assert(llp_active==preset);
    }
    keys_at(FOOT_UP,now+=100);
    micro_foot(inst,presses,0,0);
    panel_buttons(0,(now+299)*1000u*FM1_TICKS_PER_US);
    panel_buttons(FOOT_UP,(now+309)*1000u*FM1_TICKS_PER_US);
    panel_buttons(0,(now+319)*1000u*FM1_TICKS_PER_US);
    micro_foot(inst,presses,0,0);
    keys_at(0,now+329);
    assert(llp_active!=preset && !fx_live.slot[0]->contacts);
    inst=fx_live.slot[0];
    presses=llfx_foot_presses(inst->value,LLFX_FOOT_UP);
    micro_foot(inst,presses,0,0);
    // Stop, edit and save without changing transport, then exercise the
    // actual preset path (including a repeated load on the same instance).
    assert(!fx_edit_control(inst,11,1,0));
    assert(!fx_edit_control(inst,0,30,0));
    uint16_t seq=llfx_recall_seq(inst->value);
    assert(!llp_save(2,1) && !llp_scene(1) && !llp_set_bpm(173));
    assert(llfx_recall_seq(inst->value)==seq);
    micro_foot(inst,presses,0,0);
    for (unsigned repeat=0;repeat<2;++repeat) {
        assert(!llp_apply(2) && inst==fx_live.slot[0]);
        assert(llfx_recall_seq(inst->value)==++seq);
        assert(fx_get(inst,0)==30 && fx_get(inst,11)==1);
        micro_foot(inst,presses,0,1);
        assert(!fx_edit_control(inst,1,1,0));
        micro_foot(inst,presses,0,0);
        assert(!fx_edit_control(inst,1,0,0));
    }
    assert(!fx_toggle(0) && !fx_live.enabled);
    assert(!llp_save(3,1) && !llp_apply(3) && inst==fx_live.slot[0]);
    assert(!fx_live.enabled && llfx_recall_seq(inst->value)==++seq);
    assert(!fx_edit_control(inst,11,0,0) && !fx_edit_control(inst,0,3,0));
    assert(inst->value[LLFX_RECALL_VALUES+11]==1 && inst->value[LLFX_RECALL_VALUES]==30);
    assert(!fx_toggle(0));
    micro_foot(inst,presses,0,1);
    assert(!fx_edit_control(inst,1,1,0));
    micro_foot(inst,presses,0,0);
    assert(!fx_toggle(0) && !fx_toggle(0));
    micro_foot(inst,presses,0,0);
#else
    keys_at(FOOT_UP,now+=100);
    micro_foot(inst,++presses,1,1);
    keys_at(0,now+20);
    micro_foot(inst,presses,0,1);
#endif
    puts("PASS FLÜRESCENT MICRO v5 LATCH, scene and preset gestures, threshold and tuner, MIDI/LOCAL overlap, cancellation and CHAIN");
    return 0;
}
