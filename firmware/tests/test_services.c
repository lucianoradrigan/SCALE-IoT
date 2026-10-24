#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fleet.h"
#include "energy_model.h"
static fleet_t f;
static fw_node_command_t command(uint32_t ver) {
    fw_node_command_t c={0};c.sensor=(fw_control_cmd_t){ver,4000,4000,8,500,4,1,1,1800000,10};
    c.time_client=1700000000;c.acquisition_period_us=2500;return c;
}
int main(void) {
    fleet_init_legacy(&f,2,9);host_node_t *n=&f.nodes[0];fw_node_command_t c=command(1);
    assert(gateway_node_config(&f,0,&c)==FW_OK);fleet_advance(&f,5000);
    assert(n->services.accepted==1&&n->services.saved_valid);
    assert(n->acquisition.period_us==2500&&n->app.cfg.config_version==1);
    c.time_client+=100;c.sensor.acc_odr_x10=16000; /* Same version: content ignored. */
    assert(gateway_node_config(&f,0,&c)==FW_OK);fleet_advance(&f,10000);
    assert(n->services.duplicates==1&&n->app.cfg.acc_odr_x10==4000);
    assert(fw_clock_epoch(&n->services.clock,f.now)==1700000100);
    c.retained=1;c.time_client+=100;
    assert(gateway_node_config(&f,0,&c)==FW_OK);fleet_advance(&f,15000);
    assert(fw_clock_epoch(&n->services.clock,f.now)==1700000100);
    c=command(0);c.time_client=1700000300;
    assert(gateway_node_config(&f,0,&c)==FW_OK);fleet_advance(&f,20000);
    assert(n->services.rejected==1&&fw_clock_epoch(&n->services.clock,f.now)==1700000300);
    assert(f.nodes[1].services.accepted==0);
    puts("PASS original config semantics: equal-version ACK, stale rejection, fresh/retained clock, node isolation");
    host_bind(n);c=command(2);c.sensor.acc_range_g=4;n->fault=FW_E_IO;
    assert(fw_config_service_apply(&n->services,&n->app,&n->acquisition,&c,f.now)==FW_E_IO);
    assert(n->app.cfg.config_version==1&&!n->app.imu.configured);
    fleet_advance(&f,35000);
    assert(n->app.imu.configured&&n->app.cfg.acc_range_g==8&&n->services.sensor_recoveries==1);
    c.acquisition_period_us=10000;
    assert(gateway_node_config(&f,0,&c)==FW_OK);fleet_advance(&f,100000);
    assert(n->app.cfg.config_version==2&&n->acquisition.period_us==10000);
    assert(n->acquisition.invalid_windows>0);
    puts("PASS transactional config failure and bounded recovery; independent acquisition rate and DSP gap guard");
    fleet_init_legacy(&f,2,9);n=&f.nodes[0];c=command(1);c.sleep_time_s=1;c.sleep_window_size=2;
    assert(gateway_node_config(&f,0,&c)==FW_OK);fleet_advance(&f,30000);
    assert(n->services.power.state==FW_POWER_SLEEP&&n->sensor.regs[0x7d]==0);
    assert(n->last_delivered.len==3&&n->last_delivered.data[0]==4);
    uint64_t commits=n->sensor.committed,other=f.nodes[1].sensor.committed;
    fleet_advance(&f,900000);
    assert(n->sensor.committed==commits&&f.nodes[1].sensor.committed>other);
    fleet_advance(&f,1040000);
    assert(n->services.power.wakes==1&&n->services.saved_valid);
    assert(n->app.cfg.config_version==1&&n->app.cfg.acc_range_g==8);
    assert(n->sensor.committed>commits);
    uint64_t accounted=0;fw_power_account(&n->services.power,f.now);
    for(unsigned i=0;i<FW_POWER_STATES;i++)accounted+=n->services.power.state_us[i];
    assert(accounted==f.now);
    host_bind(n);n->services.saved.sensor.acc_range_g=2;
    assert(fw_config_restore(&n->services,&n->app,&n->acquisition,f.now)==FW_E_IO);
    puts("PASS send-window sleep notice, sensor suspend, persistent wake config, CRC rejection, state-time conservation");
    fleet_init_legacy(&f,1,9);n=&f.nodes[0];c=command(1);c.sleep_time_s=1;c.sleep_window_size=1;
    /* Isolate send-failure power policy; a 100% loss downlink cannot deliver Config. */
    host_bind(n);assert(fw_config_service_apply(&n->services,&n->app,&n->acquisition,&c,0)==FW_OK);f.loss_per_mille=1000;
    fleet_advance(&f,100000);
    assert(n->services.power.state==FW_POWER_SLEEP&&n->services.power.drain_timeouts==0);
    /* The original counts terminal application-send attempts, even failures.
     * Virtual radio completion is our conservative stand-in for send_data. */
    assert(n->drops>0);
    uint8_t bytes[FW_NODE_COMMAND_SIZE];fw_node_command_t out;
    assert(fw_node_command_encode(&c,bytes)==FW_OK);bytes[5]^=1;
    memset(&out,0x55,sizeof out);fw_node_command_t before=out;
    assert(fw_node_command_decode(&out,bytes,sizeof bytes)==FW_E_ARG);
    assert(memcmp(&out,&before,sizeof out)==0);
    puts("PASS failed data sends count toward sleep; malformed command preserves destination");
    uint64_t radio_time=0,sensor_time=0;
    fw_radio_state(&n->link,n->link.state,f.now);
    for(unsigned i=0;i<FW_RADIO_STATES;i++)radio_time+=n->link.state_us[i];
    for(unsigned i=0;i<BMI270_SENSOR_POWER_STATES;i++)sensor_time+=n->sensor.power_state_us[i];
    assert(radio_time==f.now&&sensor_time==f.now);
    fw_energy_result_t energy;fw_power_account(&n->services.power,f.now);
    assert(fw_energy_estimate(&fw_synthetic_energy_profile,n->services.power.state_us,
        n->sensor.power_state_us,n->link.state_us,&energy)==FW_OK);
    assert(energy.total_j==energy.mcu_j+energy.sensor_j+energy.radio_j);
    assert(n->link.state_us[FW_RADIO_WAIT_ACK]>0&&n->link.terminal_failures>0);
    host_bind(n);fw_radio_state(&n->link,FW_RADIO_DISCONNECTED,f.now);
    uint8_t packet[3]={4,'d','s'};
    assert(fw_send_bytes(packet,3)==FW_E_IO);
    puts("PASS radio ACK wait/disconnection, per-block state conservation and decomposed energy estimate");
    sensor_t bits;sensor_init(&bits,1);
    uint8_t power_bits=0x0c;assert(sensor_write(&bits,0x7d,&power_bits,1)==FW_OK);
    sensor_advance(&bits,10000);assert(bits.acc_id==4&&bits.gyr_id==0);
    power_bits=0x06;assert(sensor_write(&bits,0x7d,&power_bits,1)==FW_OK);
    sensor_advance(&bits,20000);assert(bits.acc_id==8&&bits.gyr_id==4);
    sensor_init(&bits,1);power_bits=2;assert(sensor_write(&bits,0x7d,&power_bits,1)==FW_OK);
    uint8_t odr=0xad;assert(sensor_write(&bits,0x42,&odr,1)==FW_OK);
    sensor_advance(&bits,1000000);assert(bits.gyr_id==3200);
    puts("PASS actual PWR_CTRL gyro bit and exact 3200-Hz rational schedule");
    fleet_init_legacy(&f,1,5);n=&f.nodes[0];host_bind(n);
    uint8_t raw[12]={0};assert(fw_packet_emit(FW_TYPE_SAMPLE,1,0,0,raw,12)==FW_OK);
    c=command(1);c.sensor.acc_range_g=4;
    assert(fw_config_service_apply(&n->services,&n->app,&n->acquisition,&c,0)==FW_OK);
    frame_t old;assert(radio_pop(&n->tx,&old)==FW_OK);
    assert(old.acc_range_g==8&&old.config_version==0&&n->app.cfg.acc_range_g==4);
    puts("PASS queued sample descriptors retain range and config version across reconfiguration");
    return 0;
}
