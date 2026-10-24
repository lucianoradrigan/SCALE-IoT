#include <string.h>
#include "config_service.h"
#include "fw_packets.h"
#include "mcu_controller.h"
static void put32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
fw_status_t fw_node_command_encode(const fw_node_command_t *c,uint8_t b[FW_NODE_COMMAND_SIZE]) {
    if(!c||!b)return FW_E_ARG;
    const fw_control_cmd_t *s=&c->sensor;
    uint32_t w[]={s->version,s->acc_odr_x10,s->gyr_odr_x10,s->acc_range_g,s->gyr_range_dps,
        s->acc_avg,s->stream_samples,s->features_mode,s->rpm_milli,s->send_interval_ms,
        c->acquisition_period_us,c->sleep_time_s,c->sleep_window_size,c->time_client,c->retained};
    b[0]='N';b[1]='C';b[2]=2;b[3]=0;
    for(unsigned i=0;i<15;i++)put32(b+4+4*i,w[i]);
    uint16_t crc=fw_crc16(b,64);b[64]=(uint8_t)crc;b[65]=(uint8_t)(crc>>8);return FW_OK;
}
fw_status_t fw_node_command_decode(fw_node_command_t *out,const uint8_t *b,size_t len) {
    if(!out||!b||len!=FW_NODE_COMMAND_SIZE||b[0]!='N'||b[1]!='C'||b[2]!=2||b[3]!=0||
       fw_crc16(b,64)!=(uint16_t)(b[64]|b[65]<<8))return FW_E_ARG;
    uint32_t w[15];for(unsigned i=0;i<15;i++)w[i]=get32(b+4+4*i);
    if(w[1]>65535||w[2]>65535||w[3]>65535||w[4]>65535||w[5]>255||w[6]>1||w[7]>2||w[14]>1)return FW_E_ARG;
    fw_node_command_t c={0};
    c.sensor=(fw_control_cmd_t){w[0],(uint16_t)w[1],(uint16_t)w[2],(uint16_t)w[3],(uint16_t)w[4],
        (uint8_t)w[5],(uint8_t)w[6],(uint8_t)w[7],w[8],w[9]};
    c.acquisition_period_us=w[10];c.sleep_time_s=w[11];c.sleep_window_size=w[12];
    c.time_client=w[13];c.retained=(uint8_t)w[14];*out=c;return FW_OK;
}
fw_status_t fw_config_service_apply(fw_services_t *s,fw_app_t *app,
    fw_acquisition_t *acq,const fw_node_command_t *c,uint64_t now) {
    if(!s||!app||!acq||!c)return FW_E_ARG;
    /* Upstream synchronizes fresh time before checking version. Retained MQTT
     * commands carry old time, so only their configuration is considered. */
    if(c->retained>1)return FW_E_ARG;
    fw_clock_sync(&s->clock,c->time_client,now,c->retained);
    app->clock=s->clock;
    if(c->sensor.version<app->cfg.config_version){s->rejected++;return FW_E_VERSION;}
    if(c->sensor.version==app->cfg.config_version){s->duplicates++;return FW_OK;}
    if((c->acquisition_period_us&&c->acquisition_period_us<125)||c->acquisition_period_us>10000000||
       c->sleep_time_s>86400||c->sleep_window_size>1000000){s->rejected++;return FW_E_ARG;}
    fw_status_t st=fw_control_apply(app,&c->sensor);
    if(st!=FW_OK){s->rejected++;return st;}
    /* Every accepted version restarts the discontinuous send window. */
    (void)fw_power_configure(&s->power,c->sleep_time_s,c->sleep_window_size,now);
    acq->period_us=c->acquisition_period_us?c->acquisition_period_us:fw_app_sample_period_us(app);
    app->window_fill=0;fw_acquisition_reset(acq,now+acq->period_us);
    s->saved=*c;s->saved.time_client=0;s->saved.retained=1;
    uint8_t b[FW_NODE_COMMAND_SIZE];(void)fw_node_command_encode(&s->saved,b);
    s->saved_crc=fw_crc16(b,FW_NODE_COMMAND_SIZE);s->saved_valid=1;s->accepted++;
    return FW_OK;
}
fw_status_t fw_sensor_recover(fw_services_t *s,fw_app_t *app,uint64_t now) {
    if(app->imu.configured)return FW_OK;
    if(now<s->recovery_due_us)return FW_NO_DATA;
    s->recovery_due_us=now+10000u;
    bmi270_settings_t desired={app->cfg.acc_odr_x10,app->cfg.gyr_odr_x10,
        app->cfg.acc_range_g,app->cfg.gyr_range_dps,app->cfg.acc_avg};
    fw_status_t st=bmi270_min_init_settings(&app->imu,&desired);
    if(st==FW_OK){app->window_fill=0;s->sensor_recoveries++;}
    return st;
}
fw_status_t fw_config_restore(fw_services_t *s,fw_app_t *app,fw_acquisition_t *acq,uint64_t now) {
    if(!s||!app||!acq||!s->saved_valid)return FW_E_INIT;
    uint8_t bytes[FW_NODE_COMMAND_SIZE];(void)fw_node_command_encode(&s->saved,bytes);
    if(s->saved_crc!=fw_crc16(bytes,sizeof bytes))return FW_E_IO;
    /* The host persistence image survives sleep; real filesystem/flash I/O is
     * outside the firmware policy. Validate before any sensor write. */
    if(now<s->recovery_due_us)return FW_NO_DATA;
    s->recovery_due_us=now+10000u;
    const fw_control_cmd_t *cmd=&s->saved.sensor;
    fw_config_t restored=app->cfg;
    restored.config_version=cmd->version;restored.acc_odr_x10=cmd->acc_odr_x10;
    restored.gyr_odr_x10=cmd->gyr_odr_x10;restored.acc_range_g=cmd->acc_range_g;
    restored.gyr_range_dps=cmd->gyr_range_dps;restored.acc_avg=cmd->acc_avg;
    restored.stream_samples=cmd->stream_samples;restored.features_mode=cmd->features_mode;
    restored.rpm=(float)cmd->rpm_milli/1000.0f;restored.fs_hz=0;
    restored.send_interval_ms=cmd->send_interval_ms;
    fw_status_t st=fw_app_init(app,&restored);
    if(st!=FW_OK)return st;
    s->sensor_recoveries++;app->clock=s->clock;
    acq->period_us=s->saved.acquisition_period_us?s->saved.acquisition_period_us:fw_app_sample_period_us(app);
    fw_acquisition_reset(acq,now+acq->period_us);
    return FW_OK;
}

fw_status_t fw_config_service_protobuf(fw_services_t *s,fw_app_t *app,fw_acquisition_t *acq,
    const uint8_t *data,size_t len,int retained,uint64_t now,
    uint8_t *ack,size_t cap,size_t *ack_len) {
    if(!s||!app||!acq||!ack||!ack_len||(retained!=0&&retained!=1))return FW_E_ARG;
    *ack_len=0;fw_proto_config_t pb;
    fw_status_t st=fw_proto_config_decode(&pb,data,len);
    if(st!=FW_OK)return st;
    if(strcmp(pb.id_device,app->cfg.device_id))return FW_E_ID;
    fw_clock_sync(&s->clock,pb.time_client,now,retained);app->clock=s->clock;
    int local_model=app->cfg.infer_with_context&&app->cfg.model_version;
    if((pb.protocol_conf!=0&&!(pb.protocol_conf==4&&local_model&&pb.infer_source==2))||
       (pb.model_version&&(!local_model||pb.model_version!=app->cfg.model_version))||
       (pb.infer_source&&!(local_model&&pb.infer_source==2)))st=FW_E_UNAVAILABLE;
    else if(pb.has_policy&&((pb.policy_version!=1&&pb.policy_version!=2)||pb.policy.telemetry==FW_TELEMETRY_LEGACY))st=FW_E_UNAVAILABLE;
    else if(pb.has_policy&&pb.policy.communication!=FW_COMM_LIVE&&pb.policy_version<2)st=FW_E_UNAVAILABLE;
    else if(pb.has_policy&&pb.policy.telemetry!=FW_TELEMETRY_RAW&&
            (!local_model||pb.model_version!=app->cfg.model_version||pb.infer_source!=2))st=FW_E_UNAVAILABLE;
    else if(pb.send_interval_s>3600||pb.acc_sampling>1600)st=FW_E_ARG;
    else {
        fw_node_command_t cmd={0};
        cmd.sensor.version=pb.config_version;cmd.sensor.acc_odr_x10=(uint16_t)(pb.acc_sampling*10);
        cmd.sensor.gyr_odr_x10=4000;cmd.sensor.acc_range_g=8;
        cmd.sensor.gyr_range_dps=pb.gyro_sensibility<=65535?(uint16_t)pb.gyro_sensibility:0;
        cmd.sensor.acc_avg=4;cmd.sensor.stream_samples=pb.protocol_conf==4?0:app->cfg.stream_samples;
        cmd.sensor.features_mode=app->cfg.features_mode;cmd.sensor.rpm_milli=(uint32_t)(app->cfg.rpm*1000.0f);
        cmd.sensor.send_interval_ms=pb.send_interval_s*1000;cmd.sleep_time_s=pb.sleep_time_s;
        cmd.sleep_window_size=pb.sleep_window_size;cmd.time_client=pb.time_client;cmd.retained=(uint8_t)retained;
        if(pb.has_policy) {
            cmd.sensor.stream_samples=pb.policy.telemetry!=FW_TELEMETRY_INFERENCE;
            if(pb.policy.telemetry!=FW_TELEMETRY_RAW)cmd.sensor.features_mode=1;
            /* The nested policy is authoritative. Conflicting legacy sleep
             * fields are rejected rather than silently interpreted twice. */
            uint32_t sleep=pb.policy.operation==FW_RUN_DUTY_CYCLED?pb.policy.sleep_time_s:0;
            if((pb.sleep_time_s&&pb.sleep_time_s!=sleep)||
               (pb.sleep_window_size&&pb.sleep_window_size!=pb.policy.cycles_per_wake))st=FW_E_ARG;
            else st=fw_mcu_configure(app,s,acq,&cmd,&pb.policy,now);
        } else if(app->cfg.policy.telemetry!=FW_TELEMETRY_LEGACY) {
            /* Old clients can update sensor/time settings but cannot select or
             * erase an explicit policy by omitting its extension. */
            st=fw_mcu_configure(app,s,acq,&cmd,&app->cfg.policy,now);
        } else st=fw_config_service_apply(s,app,acq,&cmd,now);
    }
    fw_status_t encoded=fw_proto_config_ack_policy(app->cfg.device_id,pb.config_version,st==FW_OK,
        fw_clock_epoch(&s->clock,now),app->cfg.model_version,app->cfg.config_version,&app->cfg.policy,ack,cap,ack_len);
    return encoded==FW_OK?st:encoded;
}
