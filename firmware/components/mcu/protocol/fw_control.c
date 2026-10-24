#include "fw_control.h"
/* Register layout relative to 0x300; 32-bit LE word accesses only. */
enum {SEQ=0,VERSION=1,ACC_ODR=2,GYR_ODR=3,ACC_RANGE=4,GYR_RANGE=5,
      ACC_AVG=6,RPM_MILLI=7,STREAM=8,INTERVAL=9,FEATURES_MODE=10,
      ACK_SEQ=16,ACK_STATUS=17,APPLIED_VERSION=18};
fw_status_t fw_control_apply(fw_app_t *app,const fw_control_cmd_t *cmd){
    if(!app||!cmd)return FW_E_ARG;
    /* Reject truncation rather than silently changing registers. */
    if(!cmd->acc_odr_x10 || !cmd->gyr_odr_x10 || cmd->features_mode>2 ||
       cmd->stream_samples>1 || cmd->send_interval_ms>3600000u ||
       cmd->rpm_milli>100000000u)return FW_E_ARG;
    fw_config_t cfg=app->cfg;
    cfg.config_version=cmd->version;
    cfg.acc_odr_x10=cmd->acc_odr_x10;cfg.gyr_odr_x10=cmd->gyr_odr_x10;
    cfg.acc_range_g=cmd->acc_range_g;cfg.gyr_range_dps=cmd->gyr_range_dps;
    cfg.acc_avg=cmd->acc_avg;cfg.rpm=(float)cmd->rpm_milli/1000.0f;
    cfg.fs_hz=0.0f; /* always derive DSP sampling frequency from sensor ODR */
    cfg.stream_samples=cmd->stream_samples;
    cfg.send_interval_ms=cmd->send_interval_ms;
    cfg.features_mode=cmd->features_mode;
    return fw_app_reconfigure(app,&cfg);
}
fw_status_t fw_control_poll_regs(fw_control_state_t *state,fw_app_t *app,
                                 volatile uint32_t *r){
    if(!state||!app||!r)return FW_E_ARG;
    uint32_t seq=r[SEQ];
    if(seq==0u||seq==state->last_seq)return FW_NO_DATA;
    /* Firmware reads a stable mailbox snapshot; FPGA host holds payload
     * unchanged until ACK_SEQ==SEQ. New SEQ is written LAST by the host. */
    fw_control_cmd_t cmd;
    uint32_t ver=r[VERSION],ao=r[ACC_ODR],go=r[GYR_ODR],ar=r[ACC_RANGE],gr=r[GYR_RANGE];
    uint32_t av=r[ACC_AVG],rpm=r[RPM_MILLI],stream=r[STREAM],period=r[INTERVAL],feature=r[FEATURES_MODE];
    if(r[SEQ]!=seq)return FW_NO_DATA; /* revised mid-read: try later */
    fw_status_t st;
    if(ao>65535u||go>65535u||ar>65535u||gr>65535u||av>255u||stream>255u||feature>255u){
        st=FW_E_ARG;
    }else{
        cmd.version=ver;cmd.acc_odr_x10=(uint16_t)ao;cmd.gyr_odr_x10=(uint16_t)go;
        cmd.acc_range_g=(uint16_t)ar;cmd.gyr_range_dps=(uint16_t)gr;
        cmd.acc_avg=(uint8_t)av;cmd.rpm_milli=rpm;
        cmd.stream_samples=(uint8_t)stream;cmd.send_interval_ms=period;
        cmd.features_mode=(uint8_t)feature;
        st=fw_control_apply(app,&cmd);
    }
    /* ACK_SEQ is written last: gateway observes a fully committed response. */
    r[ACK_STATUS]=(uint32_t)(int32_t)st;
    r[APPLIED_VERSION]=app->cfg.config_version;
    r[ACK_SEQ]=seq;
    state->last_seq=seq;
    return st;
}
