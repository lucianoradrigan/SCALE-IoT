#include <string.h>
#include <math.h>
#include "fw_app.h"
#include "fw_packets.h"
#include "mcu_controller.h"
static fw_status_t emit_inference(fw_app_t *app,const uint8_t *bytes,size_t len) {
    fw_status_t st=fw_send_bytes(bytes,len);
    if(app->cfg.policy.telemetry!=FW_TELEMETRY_LEGACY) {
        if(st==FW_OK)fw_mcu_publication(app,0);
        else if(len<=sizeof app->controller.pending) {
            memcpy(app->controller.pending,bytes,len);app->controller.pending_len=(uint32_t)len;
            app->controller.retry_at_us=fw_time64_us()+10000u;
        }
    }
    return st;
}
static void le16(uint8_t *p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void le32(uint8_t *p,uint32_t v){le16(p,(uint16_t)v);le16(p+2,(uint16_t)(v>>16));}
static void f32le(uint8_t *p,float f){uint32_t bits;memcpy(&bits,&f,4);le32(p,bits);}
static bmi270_settings_t sensor_settings(const fw_config_t *c){
    bmi270_settings_t s={c->acc_odr_x10?c->acc_odr_x10:4000u,
        c->gyr_odr_x10?c->gyr_odr_x10:4000u,c->acc_range_g,c->gyr_range_dps,
        c->acc_avg?c->acc_avg:4u};return s;
}
static int eq_settings(const bmi270_settings_t *a,const bmi270_settings_t *b){
    return a->acc_odr_x10==b->acc_odr_x10&&a->gyr_odr_x10==b->gyr_odr_x10&&
    a->acc_range_g==b->acc_range_g&&a->gyr_range_dps==b->gyr_range_dps&&
    a->acc_avg==b->acc_avg;
}
static fw_status_t canonical_config(fw_config_t *out,const fw_config_t *in){
    if(!out||!in||!isfinite(in->rpm)||in->rpm<0.0f || !isfinite(in->fs_hz)
       ||in->wire_format>FW_WIRE_LEGACY
       ||(in->wire_format==FW_WIRE_PROTOBUF&&!fw_proto_identity_valid(in->device_id))
       ||in->features_mode>2 || in->stream_samples>1
       ||in->send_interval_ms>3600000u) return FW_E_ARG;
    if(fw_mcu_policy_validate(in)!=FW_OK)return FW_E_ARG;
    bmi270_settings_t sensor=sensor_settings(in);
    if(bmi270_min_validate(&sensor)!=FW_OK)return FW_E_ARG;
    const float fs=(float)sensor.acc_odr_x10/10.0f;
    if(in->fs_hz!=0.0f && fabsf(in->fs_hz-fs)>0.001f)return FW_E_ARG;
    *out=*in;
    out->fs_hz=fs;
    out->acc_odr_x10=sensor.acc_odr_x10;
    out->gyr_odr_x10=sensor.gyr_odr_x10;
    out->acc_avg=sensor.acc_avg;
    return FW_OK;
}
uint32_t fw_app_sample_period_us(const fw_app_t *app){
    return app?(10000000u/app->cfg.acc_odr_x10):0u;
}
fw_status_t fw_app_init(fw_app_t *app,const fw_config_t *cfg){
    fw_config_t c;fw_status_t st=canonical_config(&c,cfg);
    if(!app||st!=FW_OK)return FW_E_ARG;
    memset(app,0,sizeof(*app));app->cfg=c;
    const bmi270_settings_t sensor=sensor_settings(&c);
    uint32_t t0=fw_cpu_cycles();
    st=bmi270_min_init_settings(&app->imu,&sensor);
    app->config_cycles=fw_cpu_cycles()-t0;
    return st;
}
fw_status_t fw_app_reconfigure(fw_app_t *app,const fw_config_t *cfg){
    if(!app||!cfg)return FW_E_ARG;
    if(cfg->config_version<=app->cfg.config_version){app->config_rejected++;return FW_E_VERSION;}
    fw_config_t next;
    if(canonical_config(&next,cfg)!=FW_OK){app->config_rejected++;return FW_E_ARG;}
    const bmi270_settings_t desired=sensor_settings(&next);
    const int sensor_changed=!app->imu.configured ||
        !eq_settings(&app->imu.settings,&desired);
    const int reset_window=sensor_changed || next.rpm!=app->cfg.rpm
        ||next.features_mode!=app->cfg.features_mode
        ||next.policy.telemetry!=app->cfg.policy.telemetry;
    if(sensor_changed){
        uint32_t t0=fw_cpu_cycles();
        fw_status_t st=app->imu.configured ?
            bmi270_min_reconfigure(&app->imu,&desired):
            bmi270_min_init_settings(&app->imu,&desired);
        app->config_cycles=fw_cpu_cycles()-t0;
        if(st!=FW_OK){app->config_rejected++;return st;}
    }
    if(next.stream_samples && !app->cfg.stream_samples)app->has_sent_sample=0;
    app->cfg=next;
    memset(&app->controller,0,sizeof app->controller);
    if(reset_window)app->window_fill=0;
    app->config_applied++;
    return FW_OK;
}
fw_status_t fw_app_step(fw_app_t *app){
    if(!app)return FW_E_ARG;
    const fw_mcu_policy_t *policy=&app->cfg.policy;
    int managed=policy->telemetry!=FW_TELEMETRY_LEGACY;
    if(managed && app->controller.pending_len) {
        if(fw_time64_us()<app->controller.retry_at_us)return FW_NO_DATA;
        fw_status_t retry=fw_send_bytes(app->controller.pending,app->controller.pending_len);
        if(retry==FW_OK) {
            app->controller.pending_len=0;fw_mcu_publication(app,0);app->packets_ok++;
        } else {app->emit_failures++;app->controller.retry_at_us=fw_time64_us()+10000u;}
        return retry;
    }
    bmi270_sample_t s;
    uint32_t read_start=fw_cpu_cycles();
    fw_status_t st=bmi270_min_read(&app->imu,&s);
    app->last_read_cycles=fw_cpu_cycles()-read_start;
    if(st==FW_NO_DATA){app->no_data++;return st;}
    if(st!=FW_OK){app->i2c_failures++;return st;}
    app->last_sample=s;
    uint32_t ts=fw_time_us();
    uint32_t seq=app->sample_seq++;
    fw_status_t tx_status=FW_OK;
    int due=!app->has_sent_sample || app->cfg.send_interval_ms==0 ||
       (uint32_t)(ts-app->last_sample_sent_us)>=app->cfg.send_interval_ms*1000u;
    int raw=managed?(policy->telemetry==FW_TELEMETRY_RAW||policy->telemetry==FW_TELEMETRY_BOTH):app->cfg.stream_samples;
    if(raw && due){
        if(app->cfg.wire_format==FW_WIRE_PROTOBUF) {
            uint8_t pb[FW_PROTOBUF_MAX];size_t len=0;
            st=fw_proto_data2(app->cfg.device_id,&s,app->cfg.config_version,
                fw_clock_epoch(&app->clock,fw_time64_us()),pb,sizeof pb,&len);
            if(st==FW_OK)st=fw_send_bytes(pb,len);
        } else {
        uint8_t raw[12];
        for(unsigned i=0;i<3;i++){
            le16(raw+2*i,(uint16_t)s.acc_raw[i]);
            le16(raw+6+2*i,(uint16_t)s.gyr_raw[i]);
        }
        st=fw_packet_emit(FW_TYPE_SAMPLE,app->cfg.node_id,seq,ts,raw,sizeof(raw));
        }
        if(st!=FW_OK){app->emit_failures++;tx_status=st;}
        else{app->packets_ok++;app->last_sample_sent_us=ts;app->has_sent_sample=1;
            if(managed)fw_mcu_publication(app,1);}
    }
    if(app->cfg.features_mode==2)return tx_status;
    /* Integer window: the DSP scales once per window, not per sample. A range
     * change mid-window restarts it so no window mixes two scales. */
    const float scale=bmi270_acc_scale(&app->imu);
    if(app->window_fill&&scale!=app->window_scale)app->window_fill=0;
    if(!app->window_fill)app->window_scale=scale;
    app->window[app->window_fill++]=s.acc_raw[0];
    if(app->window_fill!=FEATURES_WINDOW_SIZE)return tx_status;
    uint32_t t0=fw_cpu_cycles();const uint64_t feature_t0=fw_time64_us();
    if(features_extract_i16(&app->dsp,app->window,FEATURES_WINDOW_SIZE,app->window_scale,app->cfg.fs_hz,
                        app->cfg.rpm,app->features)!=0){app->window_fill=0;return FW_E_ARG;}
    app->last_window_cycles=fw_cpu_cycles()-t0;
    /* Device time, not cycle proxies: 0 (omitted) where time is virtual. */
    const uint64_t feature_dt=fw_time64_us()-feature_t0;
    const uint32_t feature_us=feature_dt>UINT32_MAX?UINT32_MAX:(uint32_t)feature_dt;
    uint8_t feat_bytes[FEATURES_COUNT*4];
    for(unsigned i=0;i<FEATURES_COUNT;i++)f32le(feat_bytes+4*i,app->features[i]);
    if(!managed||policy->publish_features) {
    st=fw_packet_emit(FW_TYPE_FEATURES,app->cfg.node_id,seq,ts,feat_bytes,sizeof(feat_bytes));
    if(st==FW_OK)app->packets_ok++;
    else{app->emit_failures++;if(tx_status==FW_OK)tx_status=st;}
    }
    uint32_t every=policy->inference_every_windows?policy->inference_every_windows:1;
    int infer_due=!managed || (((app->emitted_windows+1)%every)==0 &&
        (!app->controller.inference_started || fw_time64_us()-app->controller.last_inference_us>=
         (uint64_t)policy->inference_interval_ms*1000u));
    if((!managed||policy->telemetry!=FW_TELEMETRY_RAW)&&infer_due&&
       (app->cfg.infer||app->cfg.infer_with_context)){
        app->controller.inference_started=1;app->controller.last_inference_us=fw_time64_us();
        uint8_t fault=0;float severity=0.0f,probabilities[4]={0};uint32_t n_classes=0;
        uint32_t infer_start=fw_cpu_cycles();const uint64_t infer_t0=fw_time64_us();
        st=app->cfg.infer_with_context?
            app->cfg.infer_with_context(app->cfg.infer_context,app->features,app->cfg.fs_hz,app->cfg.rpm,&fault,&severity,probabilities,&n_classes):
            app->cfg.infer(app->features,&fault,&severity);
        app->last_inference_cycles=fw_cpu_cycles()-infer_start;
        const uint64_t infer_dt=fw_time64_us()-infer_t0;
        const uint32_t inference_us=infer_dt>UINT32_MAX?UINT32_MAX:(uint32_t)infer_dt;
        if(st==FW_OK){app->inference_count++;app->last_fault_class=fault;app->last_severity=severity;}
        else app->inference_failures++;
        if(st==FW_OK&&app->cfg.infer_with_context&&n_classes>=2&&n_classes<=4&&app->cfg.wire_format==FW_WIRE_PROTOBUF) {
            uint8_t pb[FW_PROTOBUF_MAX];size_t len=0;
            st=fw_proto_infer_result(app->cfg.device_id,app->cfg.model_version,app->cfg.config_version,
                fw_clock_epoch(&app->clock,fw_time64_us()),fault,severity,probabilities,n_classes,
                app->features,FEATURES_COUNT,feature_us,inference_us,pb,sizeof pb,&len);
            app->last_n_classes=n_classes;memcpy(app->last_probabilities,probabilities,n_classes*sizeof(float));
            if(st==FW_OK)st=emit_inference(app,pb,len);
            if(st==FW_OK)app->packets_ok++;else{app->emit_failures++;if(tx_status==FW_OK)tx_status=st;}
        } else if(st==FW_OK){
            uint8_t result[5];result[0]=fault;f32le(result+1,severity);
            uint8_t encoded[FW_FRAME_MAX];size_t length=0;
            st=fw_packet_encode(FW_TYPE_INFER,app->cfg.node_id,seq,ts,result,sizeof result,encoded,sizeof encoded,&length);
            if(st==FW_OK)st=emit_inference(app,encoded,length);
            if(st==FW_OK)app->packets_ok++;
            else{app->emit_failures++;if(tx_status==FW_OK)tx_status=st;}
        }
    }
    app->emitted_windows++;app->window_fill=0;
    return tx_status!=FW_OK?tx_status:st;
}
