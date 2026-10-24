#include <string.h>
#include "checkpoint.h"
#include "fw_packets.h"
static void put(uint8_t *b,uint64_t v,unsigned n){for(unsigned i=0;i<n;i++)b[i]=(uint8_t)(v>>(8*i));}
static uint64_t get(const uint8_t *b,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;i++)v|=(uint64_t)b[i]<<(8*i);return v;}
fw_status_t fw_checkpoint_encode(const fw_checkpoint_t *c,uint8_t b[FW_CHECKPOINT_SIZE]) {
    if(!c||!b||!memchr(c->device_id,0,64)||c->saved_at_us>c->sleep_at_us||c->sleep_at_us>c->wake_at_us)return FW_E_ARG;
    memset(b,0,256);memcpy(b,"NBS1",4);put(b+4,1,2);put(b+6,256,2);
    put(b+8,c->node_id,2);b[10]=c->wire_format;
    put(b+12,c->saved_at_us,8);put(b+20,c->sleep_at_us,8);put(b+28,c->wake_at_us,8);
    put(b+36,c->clock.anchor_us,8);put(b+44,c->clock.epoch_s,4);b[48]=c->clock.synchronized;
    memcpy(b+49,c->device_id,64);
    fw_status_t st=fw_node_command_encode(&c->command,b+113);if(st!=FW_OK)return st;
    uint32_t t[]={c->timing.control_repeats,c->timing.control_spacing_us,c->timing.ack_drain_us,
        c->timing.settle_us,c->timing.wake_us,c->timing.drain_timeout_us,c->timing.send_count};
    for(unsigned i=0;i<7;i++)put(b+179+4*i,t[i],4);
    if(c->policy.telemetry!=FW_TELEMETRY_LEGACY) {
        b[207]=c->policy.communication==FW_COMM_LIVE?1:2;b[208]=(uint8_t)c->policy.telemetry;b[209]=(uint8_t)c->policy.operation;
        b[210]=c->policy.publish_features;
        uint32_t values[]={c->policy.cycles_per_wake,c->policy.sleep_time_s,c->policy.max_awake_ms,
            c->policy.inference_every_windows,c->policy.inference_interval_ms};
        for(unsigned i=0;i<5;i++)put(b+211+4*i,values[i],4);
    }
    if(b[207]==2) {
        b[231]=(uint8_t)c->policy.communication;
        put(b+232,c->policy.upload_interval_ms,4);put(b+236,c->policy.upload_window_ms,4);
        put(b+240,c->policy.upload_max_records,4);put(b+244,c->policy.upload_threshold_records,4);
    }
    put(b+254,fw_crc16(b,254),2);
    fw_checkpoint_t validated;return fw_checkpoint_decode(&validated,b,FW_CHECKPOINT_SIZE);
}
fw_status_t fw_checkpoint_decode(fw_checkpoint_t *out,const uint8_t *b,size_t len) {
    if(!out||!b||len!=256||memcmp(b,"NBS1",4)||get(b+4,2)!=1||get(b+6,2)!=256||
       get(b+254,2)!=fw_crc16(b,254)||!memchr(b+49,0,64)||b[10]>1||b[48]>1)return FW_E_IO;
    fw_checkpoint_t c={0};c.node_id=(uint16_t)get(b+8,2);c.wire_format=b[10];
    c.saved_at_us=get(b+12,8);c.sleep_at_us=get(b+20,8);c.wake_at_us=get(b+28,8);
    c.clock.anchor_us=get(b+36,8);c.clock.epoch_s=(uint32_t)get(b+44,4);c.clock.synchronized=b[48];
    memcpy(c.device_id,b+49,64);
    if(c.saved_at_us>c.sleep_at_us||c.sleep_at_us>c.wake_at_us||c.clock.anchor_us>c.saved_at_us)return FW_E_IO;
    if(fw_node_command_decode(&c.command,b+113,66)!=FW_OK)return FW_E_IO;
    c.timing=(fw_timing_profile_t){(uint32_t)get(b+179,4),(uint32_t)get(b+183,4),
        (uint32_t)get(b+187,4),(uint32_t)get(b+191,4),(uint32_t)get(b+195,4),
        (uint32_t)get(b+199,4),(fw_send_count_t)get(b+203,4)};
    if(get(b+203,4)>FW_COUNT_SEND_ADMISSION)return FW_E_IO;
    fw_power_t power={0};if(fw_power_set_timing(&power,&c.timing)!=FW_OK)return FW_E_IO;
    const fw_control_cmd_t *s=&c.command.sensor;
    bmi270_settings_t settings={s->acc_odr_x10,s->gyr_odr_x10,s->acc_range_g,s->gyr_range_dps,s->acc_avg};
    if(bmi270_min_validate(&settings)!=FW_OK||s->send_interval_ms>3600000||s->rpm_milli>100000000||
       c.command.sleep_time_s>86400||c.command.sleep_window_size>1000000||
       (c.command.acquisition_period_us&&c.command.acquisition_period_us<125)||c.command.acquisition_period_us>10000000)return FW_E_IO;
    if(c.wake_at_us-c.sleep_at_us!=(uint64_t)c.command.sleep_time_s*1000000||
       c.sleep_at_us-c.saved_at_us!=c.timing.settle_us)return FW_E_IO;
    if(b[207]>2)return FW_E_IO;
    if(b[207]) {
        c.policy.telemetry=(fw_telemetry_t)b[208];c.policy.operation=(fw_run_mode_t)b[209];
        c.policy.publish_features=b[210];
        c.policy.cycles_per_wake=(uint32_t)get(b+211,4);c.policy.sleep_time_s=(uint32_t)get(b+215,4);
        c.policy.max_awake_ms=(uint32_t)get(b+219,4);c.policy.inference_every_windows=(uint32_t)get(b+223,4);
        c.policy.inference_interval_ms=(uint32_t)get(b+227,4);
        if(!b[208]||b[208]>3||b[209]>1||b[210]>1||c.policy.inference_every_windows>1000000u||
           c.policy.inference_interval_ms>3600000u)return FW_E_IO;
        if(c.policy.operation==FW_RUN_DUTY_CYCLED && (!c.policy.cycles_per_wake||c.policy.cycles_per_wake>1000000u||
           !c.policy.sleep_time_s||c.policy.sleep_time_s>86400u||!c.policy.max_awake_ms||c.policy.max_awake_ms>86400000u||
           c.command.sleep_time_s!=c.policy.sleep_time_s))return FW_E_IO;
    }
    if(b[207]==2) {
        c.policy.communication=(fw_comm_mode_t)b[231];
        c.policy.upload_interval_ms=(uint32_t)get(b+232,4);c.policy.upload_window_ms=(uint32_t)get(b+236,4);
        c.policy.upload_max_records=(uint32_t)get(b+240,4);c.policy.upload_threshold_records=(uint32_t)get(b+244,4);
        if(b[231]<1||b[231]>2||c.policy.operation!=FW_RUN_CONTINUOUS)return FW_E_IO;
        if(c.policy.communication==FW_COMM_STORE_FORWARD&&(!c.policy.upload_interval_ms||c.policy.upload_interval_ms>86400000u||
           !c.policy.upload_window_ms||c.policy.upload_window_ms>3600000u))return FW_E_IO;
    }
    *out=c;return FW_OK;
}
