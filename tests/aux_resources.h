// SPDX-License-Identifier: GPL-3.0-only
static unsigned aux_frames_seen, aux_return_mode, aux_inputs_seen;
static void aux_probe(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    (void)state;
    const LlfxAuxAudio *port=llfx_aux(p);
    assert(port);
    for (unsigned i=0;i<frames;++i) {
        unsigned n=aux_frames_seen++;
        if (port->send) {
            port->send[2*i]=(123+(int)n)*256;
            port->send[2*i+1]=-(321+(int)n)*256;
        }
        if (port->input) {
            ++aux_inputs_seen;
            int32_t l=(1000+(int)n)*256,r=-(2000+(int)n)*256;
            if (aux_return_mode==USB_FLEX_RETURN_L) r=l;
            if (aux_return_mode==USB_FLEX_RETURN_R) l=r;
            assert(aux_return_mode!=USB_FLEX_RETURN_OFF);
            assert(port->input[2*i]==l && port->input[2*i+1]==r);
            pcm[2*i]=port->input[2*i];
            pcm[2*i+1]=port->input[2*i+1];
        }
    }
}

static void aux_transfer_test(FxInstance *inst)
{
    LlfxProcess *saved=inst->process;
    fm1_irq_off(); // Drive ALNK explicitly in this test.
    inst->process=aux_probe;
    int32_t rx[256]={0}, tx[256];
    Master master={.position=50,.target=GAIN_ONE,.gain=GAIN_ONE};
    for (unsigned mode=0;mode<3;++mode) {
        fx_put(inst->image,inst->value,0,mode);
        for (unsigned frames=8;frames<=128;frames*=2) {
            usb_stream_set(&usb_audio.capture,48000,1);
            usb_stream_set(&usb_audio.playback,48000,1);
            adaptive_services=LOAD_IN|LOAD_OUT;
            // Publish a slice to request the route change, then simulate the
            // TIMER5 re-prime. Distinct signed samples detect repeated reads.
            aux_frames_seen=0;
            m3_transfer(&master,rx,tx,16);
            usb_stream_set(&usb_audio.capture,48000,1);
            usb_stream_set(&usb_audio.playback,48000,1);
            usb_audio.playback.playing=usb_audio.capture.playing=1;
            for (unsigned i=0;i<frames;++i)
                usb_audio.playback.ready[i]=(1000+i) | ((0u-2000-i)<<16);
            usb_audio.playback.produced=frames;
            aux_frames_seen=0;
            m3_transfer(&master,rx,tx,frames*2);
            assert(aux_frames_seen==frames && usb_audio.playback.consumed==frames &&
                   usb_audio.capture.write==frames);
            for (unsigned i=0;i<frames;++i) {
                unsigned expected=mode==2 ? 0 : (123+i) | ((0u-321-i)<<16);
                assert(usb_audio.capture.samples[i]==expected);
            }
        }
    }
    GraphKey cached={.services=LOAD_IN|LOAD_FLEX_CAPTURE};
    usb_flex_global=0xb8;
    GraphTiming *seen=timing_for(&cached);
    assert(find_timing(&cached)==seen);
    usb_flex_global=0xba;
    assert(!find_timing(&cached));
    usb_flex_global=0;
    // Real callback with asymmetric AUX capture and explicit AUX return mapping.
    fx_put(inst->image,inst->value,0,0);
    SmartGate saved_gate=gate;
    for (unsigned closed=0;closed<2;++closed)
    for (unsigned l=0;l<4;++l) for (unsigned r=0;r<4;++r)
    for (unsigned mode=0;mode<4;++mode) {
        usb_flex_global=usb_flex_global_encode(l,r,mode,0);
        aux_return_mode=mode;
        gate=(SmartGate){.enabled=closed,.threshold=GATE_THRESHOLDS-1,.prime=1};
        for (unsigned i=0;i<16;++i) {
            rx[2*i]=(40+(int)i)*256;
            rx[2*i+1]=-(50+(int)i)*256;
        }
        usb_stream_set(&usb_audio.capture,48000,1);
        usb_stream_set(&usb_audio.playback,48000,1);
        adaptive_services=LOAD_IN|LOAD_OUT|LOAD_FLEX_CAPTURE|LOAD_FLEX_RETURN|(closed ? LOAD_GATE : 0);
        aux_frames_seen=0;
        m3_transfer(&master,rx,tx,16);
        usb_stream_set(&usb_audio.capture,48000,1);
        usb_stream_set(&usb_audio.playback,48000,1);
        usb_audio.playback.playing=usb_audio.capture.playing=1;
        for (unsigned i=0;i<16;++i)
            usb_audio.playback.ready[i]=(1000+i)|((0u-2000-i)<<16);
        usb_audio.playback.produced=16;
        aux_frames_seen=aux_inputs_seen=0;
        m3_transfer(&master,rx,tx,32);
        assert(aux_inputs_seen==(mode==USB_FLEX_RETURN_OFF ? 0 : 16));
        assert(aux_frames_seen==16 && usb_audio.playback.consumed==16 &&
               usb_audio.capture.write==16);
        for (unsigned i=0;i<16;++i) {
            int left[]={40+(int)i,123+(int)i,1000+(int)i,40+(int)i};
            int right[]={-50-(int)i,-321-(int)i,-2000-(int)i,-50-(int)i};
            if (closed) left[3]=right[3]=0;
            // Parallel mixing/scene correction can alter output; check
            // immutable DI, gate and actual AUX send on both topologies.
            if (l!=USB_FLEX_CH_OUTPUT)
                assert((int16_t)usb_audio.capture.samples[i]==left[l]);
            if (r!=USB_FLEX_CH_OUTPUT)
                assert((int16_t)(usb_audio.capture.samples[i]>>16)==(l==r ? right[r] : left[r]));
        }
    }
    gate=saved_gate;
    usb_flex_global=0;
    aux_return_mode=0;
    inst->process=saved;
    adaptive_services=0;
    usb_stream_set(&usb_audio.capture,48000,0);
    usb_stream_set(&usb_audio.playback,48000,0);
    fm1_irq_on();
}
// No AUX owner: verify the actual callback, not just the packing helper.
// No effects/gate, unity master. Capture Output and Send remain pre-return
// at Post; Pre Output follows the returned signal.
static void flex_fallback_test(void)
{
    fm1_irq_off();
    int32_t rx[32],tx[32];
    Master master={.position=50,.target=GAIN_ONE,.gain=GAIN_ONE};
    for (unsigned i=0;i<16;++i) {
        rx[2*i]=(40+(int)i)*256;
        rx[2*i+1]=-(50+(int)i)*256;
    }
    for (unsigned post=0;post<2;++post)
    for (unsigned mode=0;mode<4;++mode)
    for (unsigned condition=0;condition<4;++condition) {
        // ready; unavailable return; capture not playing; no Send selected.
        usb_flex_global=usb_flex_global_encode(condition==3 ? USB_FLEX_CH_DI : USB_FLEX_CH_SEND,
                                               USB_FLEX_CH_OUTPUT,mode,post);
        adaptive_services=LOAD_IN|LOAD_OUT|LOAD_FLEX_CAPTURE|LOAD_FLEX_RETURN;
        usb_stream_set(&usb_audio.capture,48000,1);
        usb_stream_set(&usb_audio.playback,48000,1);
        m3_transfer(&master,rx,tx,32); // retire previous AUX owner
        usb_stream_set(&usb_audio.capture,48000,1);
        usb_stream_set(&usb_audio.playback,48000,1);
        usb_audio.capture.playing=condition!=2;
        usb_audio.playback.playing=1;
        for (unsigned i=0;i<16;++i)
            usb_audio.playback.ready[i]=(1000+i)|((0u-2000-i)<<16);
        usb_audio.playback.produced=condition==1 ? 0 : 16;
        // This matrix checks settled behavior. The separate ramp test checks transitions.
        usb_flex_fade_state=(UsbFlexFade){0};
        usb_fade_post=post;
        if (condition==0 && mode!=USB_FLEX_RETURN_OFF)
            usb_flex_fade_state.blend=USB_FLEX_RAMP;
        // Settle any scene ramp before checking output; no synthetic return
        // is supplied to the ramp, and each scenario starts a fresh stream.
        scene_arm=scene_left=0;
        m3_transfer(&master,rx,tx,32);
        assert(usb_audio.capture.write==16);
        uint8_t query[]={SPL_STATS,1,0,0,0,2,0}, reply[STORE_REPLY_BYTES];
        assert(store_dispatch(query,7,reply)==140 && !reply[7]);
        assert(fx_u32(reply+8)==1 && fx_u32(reply+8+4*21)==16);
        assert(fx_u32(reply+8+4*27)==48000);
        assert(usb_audio.playback.consumed==(condition==1 ? 0 : 16));
        for (unsigned i=0;i<16;++i) {
            unsigned active=condition==0 && mode!=USB_FLEX_RETURN_OFF;
            int l=active ? (mode==USB_FLEX_RETURN_R ? -2000-(int)i : 1000+(int)i) : 40+(int)i;
            int r=active ? (mode==USB_FLEX_RETURN_L ? 1000+(int)i : -2000-(int)i) : -50-(int)i;
            assert((int16_t)usb_audio.capture.samples[i]==40+(int)i);
            assert((int16_t)(usb_audio.capture.samples[i]>>16)==(post ? 40+(int)i : l));
            assert(pcm24(tx[2*i])==l*256 && pcm24(tx[2*i+1])==r*256);
        }
    }
    // A real all-zero return must finish the fade to silence. Removing
    // both endpoints must still run the fade back with no USB services.
    for (unsigned post=0;post<2;++post) {
        usb_flex_global=usb_flex_global_encode(USB_FLEX_CH_SEND,USB_FLEX_CH_OUTPUT,0,post);
        for (unsigned connection=0;connection<2;++connection) {
            adaptive_services=LOAD_IN|LOAD_OUT|LOAD_FLEX_CAPTURE|LOAD_FLEX_RETURN;
            usb_stream_set(&usb_audio.capture,48000,1);
            usb_stream_set(&usb_audio.playback,48000,1);
            usb_audio.playback.playing=usb_audio.capture.playing=1;
            memset(usb_audio.playback.ready,0,sizeof usb_audio.playback.ready);
            usb_audio.playback.produced=USB_FLEX_RAMP;
            for (unsigned i=0;i<USB_FLEX_RAMP;i+=16) {
                m3_transfer(&master,rx,tx,32);
                assert(usb_flex_fade_state.blend==i+16);
            }
            assert(!pcm24(tx[30]) && !pcm24(tx[31]));
            assert(usb_audio.capture.write==USB_FLEX_RAMP);
            usb_stream_set(&usb_audio.capture,48000,0);
            usb_stream_set(&usb_audio.playback,48000,0);
            adaptive_services=0;
            for (unsigned i=0;i<USB_FLEX_RAMP;i+=16) {
                m3_transfer(&master,rx,tx,32);
                assert(usb_flex_fade_state.blend==USB_FLEX_RAMP-i-16);
            }
            assert(pcm24(tx[30])==rx[30] && pcm24(tx[31])==rx[31]);
            m3_transfer(&master,rx,tx,32);
            for (unsigned i=0;i<32;++i) assert(pcm24(tx[i])==rx[i]);
        }
    }
    for (unsigned mute=0;mute<2;++mute) {
        usb_flex_global=usb_flex_global_encode(USB_FLEX_CH_SEND,USB_FLEX_CH_OUTPUT,0,1);
        adaptive_services=LOAD_IN|LOAD_OUT|LOAD_FLEX_CAPTURE|LOAD_FLEX_RETURN|
                          (mute ? LOAD_TUNER : LOAD_REAMP);
        usb_stream_set(&usb_audio.capture,48000,1);
        usb_stream_set(&usb_audio.playback,48000,1);
        usb_audio.playback.playing=usb_audio.capture.playing=1;
        usb_audio.playback.produced=16;
        for (unsigned i=0;i<16;++i) usb_audio.playback.ready[i]=0xf0001000u;
        m3_transfer(&master,rx,tx,32);
        assert(usb_audio.capture.write==16 && usb_audio.playback.consumed==16);
        for (unsigned i=0;i<16;++i)
            assert(usb_audio.capture.samples[i]==(mute ? 0 : (40+i)*65537u));
    }
    tuner_level=RAMP_FRAMES;
    usb_flex_global=0;
    unsigned saved_send=send_gated;
    send_gated=SEND_DI_WET;
    for (unsigned ret=RETURN_INPUT;ret<=RETURN_OUTPUT;++ret) {
        adaptive_services=usb_services_for(LOAD_IN|LOAD_OUT|LOAD_REAMP,send_gated,ret);
        usb_stream_set(&usb_audio.capture,48000,1);
        usb_stream_set(&usb_audio.playback,48000,1);
        usb_audio.playback.playing=usb_audio.capture.playing=1;
        usb_audio.playback.produced=32;
        for (unsigned i=0;i<32;++i) usb_audio.playback.ready[i]=0xf0001000u;
        m3_transfer(&master,rx,tx,32);
        assert(usb_audio.capture.write==16 && usb_audio.playback.consumed==16);
        for (unsigned i=0;i<16;++i) {
            assert(usb_audio.capture.samples[i]==(40+i)*65537u);
            assert(pcm24(tx[2*i])==4096*256 && pcm24(tx[2*i+1])==-4096*256);
        }
    }
    send_gated=saved_send;
    usb_flex_fade_state=(UsbFlexFade){0};
    usb_fade_post=0;
    adaptive_services=0;
    usb_stream_set(&usb_audio.capture,48000,0);
    usb_stream_set(&usb_audio.playback,48000,0);
    fm1_irq_on();
}
static int test_aux_resources(const char *file)
{
    usb_filter_test();
    UsbStream stream={0};
    uint32_t samples[8];
    usb_stream_set(&stream,48000,1);
    stream.playing=1;
    stream.recover=1;
    assert(!usb_take_ready(&stream,samples,8) && !stream.underruns);
    usb_stream_set(&stream,48000,1);
    stream.playing=1;
    assert(!usb_take_ready(&stream,samples,8) && stream.recover && stream.underruns==1);
    // A producer overrun invalidates old ready data before TIMER5 runs.
    usb_stream_set(&stream,48000,1);
    stream.playing=1;
    stream.produced=8;
    stream.write=USB_RING;
    usb_push(&stream,samples,8);
    assert(stream.overruns==1 && stream.recover);
    assert(!usb_take_ready(&stream,samples,8) && !stream.consumed);
    static uint8_t bytes[8192];
    unsigned n=read_file(file,bytes,sizeof bytes);
    assert(!fx_install(bytes,n,0,0));
    FxInstance *original=fx_live.slot[0];
    assert(fx_aux_routes()==3);
    for (unsigned mode=1;mode<=2;++mode) {
        fx_put(original->image,original->value,0,mode);
        assert(fx_aux_routes()==mode);
    }
    aux_transfer_test(original);
    assert(!chain_split(1,0,0,1,77));
    aux_transfer_test(original);
    assert(!chain_route(0));
    ++bytes[16]; // same stable ID, different implementation
    uint32_t crc=fx_crc32(bytes,n-4);
    memcpy(bytes+n-4,&crc,4);
    assert(fx_install(bytes,n,1,1)==FX_INSTANCE_LIMIT);
    assert(!fx_toggle(0) && !fx_aux_routes());
    assert(fx_install(bytes,n,1,0)==FX_INSTANCE_LIMIT);
    assert(fx_live.slot[0]==original && !fx_live.slot[1]);
    ++bytes[12]; // distinct module, same endpoints
    crc=fx_crc32(bytes,n-4);
    memcpy(bytes+n-4,&crc,4);
    assert(!fx_toggle(0));
    assert(fx_install(bytes,n,1,1)==FX_AUX_BUSY);
    assert(!fx_toggle(0) && !fx_install(bytes,n,1,1));
    assert(fx_toggle(0)==FX_AUX_BUSY);
    assert(!chain_remove(1) && !fx_aux_routes());
    assert(!chain_remove(0));
    flex_fallback_test();
    // Opening the app can negotiate both endpoints. Inject deadline
    // losses, keep EP4 moving, then retry after both interfaces close.
    usb.up=usb.config=1;
    uac_defaults();
    assert(!set_latency(DMA48_16,90));
    assert(set_interface(UAC_AS_IF,1)==0x48 && set_interface(UAC_ASO_IF,1)==0x48);
    adaptive_service();
    uac_service();
    assert(usb_audio.capture.enabled && usb_audio.playback.enabled);
    Master unity={.gain=GAIN_ONE,.target=GAIN_ONE,.position=50};
    int32_t raw[16], out[16];
    for (unsigned i=0;i<16;++i) raw[i]=(i&1) ? -123456 : 345678;
    m3_transfer(&unity,raw,out,16);
    strikes=0;
    for (unsigned i=0;i<3;++i) adaptive_strike(0,0,85,100);
    assert(!usb_fault_hold);
    strikes=0;
    for (unsigned i=0;i<2;++i) adaptive_strike(1,0,101,100);
    assert(!usb_fault_hold);
    adaptive_strike(1,0,101,100);
    assert(usb_fault_hold);
    uint8_t report[STORE_REPLY_BYTES], request[]={SPL_STATS,1,0,0,0,2,0};
    assert(store_dispatch(request,7,report)==140 && (fx_u32(report+8+15*4)>>31));
    endpoint_regs[4][1]=0;
    memset(ep4tx,255,sizeof ep4tx);
    uac_service();
    assert(!usb_audio.capture.enabled && !usb_audio.playback.enabled);
    assert(adaptive_usb_request==(LOAD_IN|LOAD_OUT));
    assert(!(requested_services()&(LOAD_IN|LOAD_OUT)));
    assert(set_interface(UAC_AS_IF,1)==0x48);
    assert(set_interface(UAC_ASO_IF,1)==0x48);
    assert(!usb_audio.capture.enabled && !usb_audio.playback.enabled);
    assert(uac.alt && uo.alt && ep4tx[0]==0 && ep4tx[43]==0);
    m3_transfer(&unity,raw,out,16);
    for (unsigned i=0;i<16;++i) assert(pcm24(out[i])==raw[i]);
    assert(set_interface(UAC_AS_IF,0)==0x48);
    uac_service();
    assert(usb_fault_hold);
    assert(set_interface(UAC_ASO_IF,0)==0x48);
    uac_service();
    assert(!usb_fault_hold);
    adaptive_service();
    assert(set_interface(UAC_AS_IF,1)==0x48 && usb_audio.capture.enabled);
    assert(set_interface(UAC_AS_IF,0)==0x48);
    adaptive_service();
    // A DAW can open either direction first, suspend with both open
    // and change the endpoint rates before stopping in either order.
    assert(!set_usb_flex(usb_flex_global_encode(USB_FLEX_CH_DI,USB_FLEX_CH_OUTPUT,
                                               USB_FLEX_RETURN_OFF,0)));
    for (unsigned first=0;first<2;++first) {
        unsigned a=first ? UAC_ASO_IF : UAC_AS_IF, b=first ? UAC_AS_IF : UAC_ASO_IF;
        unsigned rate=first ? 44100 : 48000;
        host_rate(0x84,rate);
        host_rate(4,rate);
        assert(set_interface(a,1)==0x48);
        adaptive_service();
        assert(adaptive_services==usb_services(first ? LOAD_OUT : LOAD_IN));
        assert(set_interface(b,1)==0x48);
        adaptive_service();
        assert(adaptive_services==usb_services(LOAD_IN|LOAD_OUT));
        m3_transfer(&unity,raw,out,16);
        assert(usb_audio.capture.write==8);
        usb.suspended=1;
        uac_service();
        assert(!adaptive_usb_request && !usb_audio.capture.enabled && !usb_audio.playback.enabled);
        m3_transfer(&unity,raw,out,16);
        for (unsigned i=0;i<16;++i) assert(pcm24(out[i])==raw[i]);
        usb.suspended=0;
        uac_service();
        assert(usb_audio.capture.enabled && usb_audio.playback.enabled);
        unsigned next_rate=first ? 48000 : 44100;
        host_rate(0x84,next_rate);
        host_rate(4,next_rate);
        assert(!usb_audio.capture.write && !usb_audio.playback.produced);
        assert(set_interface(a,0)==0x48);
        adaptive_service();
        assert(adaptive_services==usb_services(first ? LOAD_IN : LOAD_OUT));
        assert(set_interface(b,0)==0x48);
        adaptive_service();
        assert(!adaptive_services && !usb_fault_hold);
    }
    assert(!set_usb_flex(0));
    assert(!fx_install(bytes,n,1,0));
    puts("PASS AUX graph ownership, mode selection, bypass, parallel, instance version and rollback");
    return 0;
}
