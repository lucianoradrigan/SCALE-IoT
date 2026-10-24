#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fleet.h"
#include "ml_backend.h"
static fleet_t f,g;
static fw_control_cmd_t command(unsigned version) {
    fw_control_cmd_t c={version,16000,4000,4,500,4,0,1,1800000,10};return c;
}
static void drain(host_node_t *n) {frame_t b;while(radio_pop(&n->tx,&b)==FW_OK){} }
int main(void) {
    fleet_init_legacy(&f,2,42);fleet_init_legacy(&g,2,42);
    fleet_advance(&f,6000000);fleet_advance(&g,6000000);
    assert(f.nodes[0].app.emitted_windows==1&&f.nodes[1].app.emitted_windows==1);
    assert(memcmp(&f,&g,sizeof f)==0);
    assert(f.nodes[0].app.dsp.z!=f.nodes[1].app.dsp.z);
    assert(f.nodes[0].delivered&&f.nodes[1].delivered);
    assert(f.nodes[0].sensor.generated==48000);
    assert(f.nodes[0].sensor.committed==2400);
    assert(f.nodes[0].sensor.overwritten==0);
    puts("PASS T01/T02/T07/T11/T19: driver init, deterministic two-node DSP, private state, shared medium");
    fleet_init_legacy(&f,2,7);fw_control_cmd_t c=command(1);
    assert(gateway_config(&f,0,&c)==FW_OK);fleet_advance(&f,5000);
    assert(f.nodes[0].app.cfg.config_version==1&&f.nodes[1].app.cfg.config_version==0);
    assert(f.nodes[0].sensor.regs[0x40]==0xac&&f.nodes[0].sensor.regs[0x41]==1);
    assert(f.nodes[0].sensor.committed==7);
    assert(f.nodes[1].sensor.committed==2);
    assert(f.nodes[0].last_delivered.data[0]==0xac);
    assert(f.nodes[0].last_delivered.data[6]==0);
    assert(gateway_config(&f,0,&c)==FW_OK);fleet_advance(&f,10000);
    assert(f.nodes[0].services.duplicates==1);
    assert(f.nodes[0].last_config_ack.data[6]==0);
    /* Invalid RX command and queue overflow cannot mutate active config. */
    uint8_t malformed[42]={0};
    assert(radio_push(&f.nodes[0].rx,malformed,42,f.now)==FW_OK);
    fleet_advance(&f,15000);assert(f.nodes[0].app.cfg.config_version==1);
    assert(f.nodes[0].last_delivered.data[6]==(uint8_t)FW_E_ARG);
    for(unsigned i=0;i<HOST_QUEUE;i++)assert(gateway_config(&f,1,&c)==FW_OK);
    assert(gateway_config(&f,1,&c)==FW_E_OVERFLOW);
    puts("PASS T03/T09: remote RX -> MCU config -> I2C -> versioned ACK; idempotent duplicate");
    fleet_init_legacy(&f,1,42);f.nodes[0].acquisition.period_us=10000;f.nodes[0].acquisition.next_us=10000;
    fleet_advance(&f,100000);
    assert(f.nodes[0].sensor.committed==40&&f.nodes[0].sensor.reads==10);
    assert(f.nodes[0].sensor.overwritten==30&&f.nodes[0].acquisition.invalid_windows==9);
    assert(f.nodes[0].app.emitted_windows==0);
    puts("PASS T04/T08: 100 Hz reads / 400 Hz ODR, overwrites and invalid windows");
    host_node_t *n=&f.nodes[0];host_bind(n);
    uint8_t before[12],after[12];assert(fw_i2c_read(0x68,0x0c,before,12)==FW_OK);
    sensor_advance(&n->sensor,102500);
    memcpy(after,before,12);assert(memcmp(before,after,12)==0);
    assert(n->sensor.acc_id==41);
    assert(memcmp(before,n->sensor.regs+0x0c,12)!=0);
    uint64_t copies=n->sensor.reads;
    n->fault=FW_E_TIMEOUT;
    assert(fw_i2c_read(0x68,0x0c,after,12)==FW_E_TIMEOUT);
    assert(n->sensor.reads==copies&&memcmp(before,after,12)==0&&n->timeouts==1);
    n->fault=FW_E_IO;assert(fw_i2c_read(0x68,0,after,1)==FW_E_IO);
    assert(fw_i2c_read(0x68,0,after,1)==FW_OK&&after[0]==0x24);
    drain(n);uint8_t bytes[18]={0};
    for(unsigned i=0;i<HOST_QUEUE;i++)assert(fw_send_bytes(bytes,18)==FW_OK);
    assert(fw_send_bytes(bytes,18)==FW_E_OVERFLOW);
    for(unsigned i=0;i<HOST_QUEUE;i++){frame_t v;assert(radio_pop(&n->tx,&v)==FW_OK&&v.len==18);}
    puts("PASS T05(functional snapshot)/T06/T10: bounded faults, unchanged output, queue backpressure");
    sensor_t quant;sensor_init(&quant,1);quant.regs[0x7d]=4;
    quant.regs[0x41]=0;quant.physical.output.acc_ug[0]=20000000;quant.next_physical=100000;
    sensor_advance(&quant,2500);assert(quant.regs[0x0c]==0xff&&quant.regs[0x0d]==0x7f);
    quant.physical.output.acc_ug[0]=-20000000;sensor_advance(&quant,5000);
    assert(quant.regs[0x0c]==0&&quant.regs[0x0d]==0x80);
    sensor_advance(&quant,4000);assert(quant.now==5000);
    puts("PASS: signed quantization saturation and monotonic sensor time");
    fleet_init_legacy(&f,4,42);f.loss_per_mille=1000;
    fleet_advance(&f,100000);
    for(unsigned i=0;i<4;i++)assert(f.nodes[i].retries&&f.nodes[i].drops&& !f.nodes[i].delivered);
    fleet_init_legacy(&f,2,42);f.nodes[0].sleep_us=20000;f.nodes[0].sleep_window=1;
    fleet_advance(&f,100000);
    assert(f.nodes[1].sensor.reads>f.nodes[0].sensor.reads);
    assert(f.nodes[1].app.cfg.config_version==0);
    assert(ml_init()==ML_NOT_IMPLEMENTED&&ml_invoke(NULL,NULL)==ML_NOT_IMPLEMENTED);
    puts("PASS T12/T13/T20: deterministic loss/retry/drop, independent sleep, unconfigured legacy ML API");
    printf("host sizes: app=%zu node=%zu fleet=%zu bytes; not RV32 RAM/stack measurements\n",sizeof(fw_app_t),sizeof(host_node_t),sizeof(fleet_t));
    return 0;
}
