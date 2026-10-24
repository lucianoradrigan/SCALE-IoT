#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "fleet.h"
#include "mcu_controller.h"
#include "checkpoint.h"
static fleet_t f;
static int fail_model;
/* Policy fixture only: real TFLM is covered separately by test_ml. */
static fw_status_t infer(void *ctx,const float *features,float fs,float rpm,
    uint8_t *label,float *severity,float *p,uint32_t *count) {
    (void)ctx;(void)features;(void)fs;(void)rpm;
    if(fail_model)return FW_E_UNAVAILABLE;
    *label=0;*severity=.25f;p[0]=.75f;p[1]=.25f;*count=2;return FW_OK;
}
static void setup(fw_telemetry_t mode,fw_run_mode_t operation,uint32_t timeout) {
    fleet_init(&f,1,123);host_node_t *n=&f.nodes[0];host_bind(n);
    n->app.cfg.infer_with_context=infer;n->app.cfg.model_version=1;
    fw_node_command_t c={0};c.sensor=(fw_control_cmd_t){1,16000,4000,8,500,4,1,1,1800000,10};
    fw_mcu_policy_t p={0};p.telemetry=mode;p.operation=operation;p.cycles_per_wake=1;
    p.sleep_time_s=1;p.max_awake_ms=timeout;
    assert(fw_mcu_configure(&n->app,&n->services,&n->acquisition,&c,&p,0)==FW_OK);
}
int main(void) {
    for(unsigned mode=1;mode<=3;mode++) {
        setup((fw_telemetry_t)mode,FW_RUN_CONTINUOUS,4000);
        fleet_advance(&f,2700000);host_node_t *n=&f.nodes[0];
        assert(n->services.power.state==FW_POWER_ACTIVE);
        assert(n->app.inference_count==(mode==FW_TELEMETRY_RAW?0u:2u));
        assert(n->app.packets_ok>0&&!n->app.emit_failures);
        if(mode==FW_TELEMETRY_INFERENCE)assert(!n->app.has_sent_sample);
        else assert(n->app.has_sent_sample);
        if(mode==FW_TELEMETRY_BOTH)assert(n->app.controller.completed_cycles==2);
    }
    puts("PASS continuous RAW / INFERENCE / BOTH selection without changing acquisition ODR");
    for(unsigned mode=1;mode<=3;mode++) {
        setup((fw_telemetry_t)mode,FW_RUN_DUTY_CYCLED,4000);
        char path[128];snprintf(path,sizeof path,"/tmp/nebula_mcu_policy_%ld.bin",(long)getpid());
        assert(fleet_checkpoint_path(&f,0,path)==FW_OK);
        if(mode!=FW_TELEMETRY_RAW) {
            fleet_advance(&f,1200000);
            assert(f.nodes[0].services.power.state==FW_POWER_ACTIVE);
            assert(f.nodes[0].app.window_fill>0);
        }
        fleet_advance(&f,mode==FW_TELEMETRY_RAW?100000:1400000);
        host_node_t *n=&f.nodes[0];assert(n->services.power.state==FW_POWER_SLEEP);
        assert(n->app.controller.completed_cycles==1&&n->sensor.regs[0x7d]==0);
        assert(n->checkpoint_valid&&!n->persistence_error);
        fw_checkpoint_t saved;assert(fw_checkpoint_decode(&saved,n->checkpoint,256)==FW_OK);
        assert(saved.policy.telemetry==(fw_telemetry_t)mode&&saved.policy.sleep_time_s==1);
        uint8_t damaged[256];memcpy(damaged,n->checkpoint,256);damaged[208]^=1;
        assert(fw_checkpoint_decode(&saved,damaged,256)==FW_E_IO);
        uint64_t wake=n->wake_at_us;
        /* Discard the whole fleet, then restore only the serialized record.
         * Firmware/model callbacks are executable code and must be reattached. */
        fleet_init_at(&f,1,123,wake);n=&f.nodes[0];
        n->app.cfg.infer_with_context=infer;n->app.cfg.model_version=1;
        assert(fleet_resume_file(&f,0,path)==FW_OK);
        fleet_advance(&f,wake+2000);assert(remove(path)==0);
        assert(n->services.power.state==FW_POWER_ACTIVE&&n->services.power.wakes==1);
        assert(n->app.cfg.policy.telemetry==(fw_telemetry_t)mode&&n->app.imu.configured);
    }
    puts("PASS duty cycle waits for required raw/result admissions; combined mode completes DSP before sleep; suspend/CRC/wake restore");
    setup(FW_TELEMETRY_INFERENCE,FW_RUN_CONTINUOUS,4000);
    fleet_advance(&f,1270000);
    fw_radio_state(&f.nodes[0].link,FW_RADIO_DISCONNECTED,f.now);
    fleet_advance(&f,1310000);
    assert(f.nodes[0].app.controller.pending_len&&f.nodes[0].app.inference_count==1);
    assert(!f.nodes[0].app.controller.completed_cycles);
    fw_radio_state(&f.nodes[0].link,FW_RADIO_IDLE,f.now);
    fleet_advance(&f,1340000);
    assert(!f.nodes[0].app.controller.pending_len&&f.nodes[0].app.controller.completed_cycles==1);
    assert(f.nodes[0].app.inference_count==1);
    puts("PASS exact pending inference retained and retried after disconnect without invoking model twice");
    fail_model=1;setup(FW_TELEMETRY_INFERENCE,FW_RUN_DUTY_CYCLED,1500);
    fleet_advance(&f,1600000);assert(f.nodes[0].services.power.state==FW_POWER_SLEEP);
    assert(f.nodes[0].app.inference_failures==1&&f.nodes[0].app.controller.completed_cycles==0);
    assert(f.nodes[0].app.controller.awake_timeouts==1);
    fail_model=0;
    setup(FW_TELEMETRY_BOTH,FW_RUN_CONTINUOUS,4000);
    f.nodes[0].app.cfg.policy.inference_every_windows=2;
    fleet_advance(&f,3900000);assert(f.nodes[0].app.inference_count==1);
    fw_config_t invalid=f.nodes[0].app.cfg;invalid.features_mode=2;
    assert(fw_mcu_policy_validate(&invalid)==FW_E_UNAVAILABLE);
    puts("PASS inference cadence, bounded model-failure activity and invalid configuration rejection");
    return 0;
}
