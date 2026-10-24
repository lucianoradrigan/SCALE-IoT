#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fw_control.h"
#include "mock_hal.h"
static fw_app_t app;
static const fw_config_t initial={.wire_format=FW_WIRE_LEGACY,.node_id=42,.acc_range_g=8,.gyr_range_dps=500,
      .fs_hz=400.0f,.rpm=1800.0f,.stream_samples=1,.infer=0,.config_version=1};
int main(void){
    mock_reset();
    assert(fw_app_init(&app,&initial)==FW_OK);
    assert(mock_sensor_regs[0x40]==0xAAu); /* avg 4, acc 400Hz */
    assert(mock_sensor_regs[0x41]==2);
    assert(mock_sensor_regs[0x42]==0xAAu); /* gyro 400Hz */
    assert(mock_sensor_regs[0x43]==2);
    assert(fw_app_sample_period_us(&app)==2500u);

    /* Read a sample and build a partial processing window. */
    mock_next_sample(200,0,0,0,0,0);assert(fw_app_step(&app)==FW_OK);
    assert(app.window_fill==1);
    fw_control_cmd_t c={.version=2,.acc_odr_x10=16000,.gyr_odr_x10=8000,
       .acc_range_g=4,.gyr_range_dps=250,.acc_avg=8,.stream_samples=1,
       .features_mode=1,.rpm_milli=2400000,.send_interval_ms=1000};
    assert(fw_control_apply(&app,&c)==FW_OK);
    assert(app.cfg.config_version==2 && app.window_fill==0);
    assert(app.cfg.fs_hz==1600.0f && app.cfg.rpm==2400.0f);
    assert(fw_app_sample_period_us(&app)==625u);
    assert(mock_sensor_regs[0x40]==0xBCu); /* avg 8, acc 1600Hz */
    assert(mock_sensor_regs[0x41]==1);
    assert(mock_sensor_regs[0x42]==0xABu); /* gyro 800Hz */
    assert(mock_sensor_regs[0x43]==3);
    assert(fw_control_apply(&app,&c)==FW_E_VERSION);
    c.version=3;c.acc_odr_x10=32000;
    assert(fw_control_apply(&app,&c)==FW_E_ARG);
    assert(app.cfg.config_version==2 && app.imu.configured);
    c.acc_odr_x10=4000;
    mock_fail_config_at_reg=0x41;
    assert(fw_control_apply(&app,&c)==FW_E_IO);
    assert(app.cfg.config_version==2 && !app.imu.configured);
    /* Recovery occurs by repeating a newer configuration and reinitializing. */
    c.version=4;
    assert(fw_control_apply(&app,&c)==FW_OK);
    assert(app.imu.configured && app.cfg.config_version==4);
    assert(mock_sensor_regs[0x40]==0xBAu && mock_sensor_regs[0x41]==1);

    /* Independent processing reconfiguration: no sensor I2C writes needed. */
    uint32_t before=mock_config_writes;
    c.version=5;c.stream_samples=0;c.features_mode=2;c.rpm_milli=3000000;
    assert(fw_control_apply(&app,&c)==FW_OK);
    assert(mock_config_writes==before);
    uint32_t before_packets=mock_packet_count;
    mock_next_sample(300,0,0,0,0,0);
    assert(fw_app_step(&app)==FW_OK);
    assert(mock_packet_count==before_packets && app.window_fill==0);

    /* Test the proposed MMIO control protocol with an in-memory bank. */
    volatile uint32_t regs[32]={0};fw_control_state_t ctrl={0};
    assert(fw_control_poll_regs(&ctrl,&app,regs)==FW_NO_DATA);
    regs[1]=6;regs[2]=4000;regs[3]=4000;regs[4]=8;regs[5]=500;
    regs[6]=4;regs[7]=1800000;regs[8]=1;regs[9]=250;regs[10]=1;
    regs[0]=11; /* commit sequence: written LAST */
    assert(fw_control_poll_regs(&ctrl,&app,regs)==FW_OK);
    assert(regs[16]==11 && (int32_t)regs[17]==FW_OK && regs[18]==6);
    assert(fw_control_poll_regs(&ctrl,&app,regs)==FW_NO_DATA);
    assert(app.cfg.send_interval_ms==250 && app.cfg.stream_samples==1);
    regs[1]=5;regs[0]=12;
    assert(fw_control_poll_regs(&ctrl,&app,regs)==FW_E_VERSION);
    assert(regs[16]==12 && (int32_t)regs[17]==FW_E_VERSION && regs[18]==6);
    /* New config enables raw streaming; immediately publish first sample. */
    before_packets=mock_sample_packets;
    mock_next_sample(100,0,0,0,0,0);assert(fw_app_step(&app)==FW_OK);
    assert(mock_sample_packets==before_packets+1);
    mock_next_sample(100,0,0,0,0,0);assert(fw_app_step(&app)==FW_OK);
    assert(mock_sample_packets==before_packets+1); /* publish interval throttles */
    assert(app.window_fill==2); /* acquisition/DSP unaffected by TX pacing */

    printf("PASS: I2C runtime ODR/range/filter, config versions, error recovery, DSP controls, mailbox/ACK, telemetry pacing\n");
    return 0;
}
