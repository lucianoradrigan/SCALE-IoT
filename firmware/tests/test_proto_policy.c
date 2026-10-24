#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "fleet.h"
#include "energy_model.h"
static fleet_t f;
/* This callback isolates policy and power tests; test_ml uses real TFLM. */
static fw_status_t model(void *ctx,const float *features,float fs,float rpm,
    uint8_t *label,float *severity,float *p,uint32_t *classes) {
    (void)ctx;(void)features;(void)fs;(void)rpm;
    *label=0;*severity=.1f;p[0]=.9f;p[1]=.1f;*classes=2;return FW_OK;
}
static void init(int network) {
    fleet_init(&f,2,745);
    for(unsigned i=0;i<2;i++) {
        f.nodes[i].app.cfg.stream_samples=0;
        f.nodes[i].app.cfg.infer_with_context=model;f.nodes[i].app.cfg.model_version=1;
    }
    if(network){assert(fleet_enable_network(&f,1)==FW_OK);fleet_advance(&f,50000);}
}
static fw_proto_config_t config(unsigned mode,unsigned duty) {
    fw_proto_config_t c={0};strcpy(c.id_device,"virtual-1");c.config_version=1;
    c.acc_sampling=1600;c.gyro_sensibility=500;c.send_interval_s=1;
    c.has_policy=1;c.policy_version=1;
    c.policy.telemetry=(fw_telemetry_t)mode;c.policy.operation=(fw_run_mode_t)duty;
    c.policy.cycles_per_wake=1;c.policy.sleep_time_s=duty?2:0;c.policy.max_awake_ms=5000;
    c.model_version=mode==FW_TELEMETRY_RAW?0:1;c.infer_source=mode==FW_TELEMETRY_RAW?0:2;
    return c;
}
static fw_status_t direct(fw_proto_config_t *c) {
    uint8_t wire[FW_PROTOBUF_MAX],ack[FW_PROTOBUF_MAX];size_t n=0,ack_len=0;
    assert(fw_proto_config_encode(c,wire,sizeof wire,&n)==FW_OK);host_bind(&f.nodes[0]);
    return fw_config_service_protobuf(&f.nodes[0].services,&f.nodes[0].app,&f.nodes[0].acquisition,
        wire,n,1,f.now,ack,sizeof ack,&ack_len);
}
static void protocol_tests(void) {
    init(0);fw_proto_config_t c=config(FW_TELEMETRY_BOTH,0);
    assert(direct(&c)==FW_OK);assert(f.nodes[0].services.accepted==1);
    fleet_advance(&f,200000);uint32_t fill=f.nodes[0].app.window_fill;
    assert(direct(&c)==FW_OK&&f.nodes[0].services.duplicates==1);
    assert(f.nodes[0].app.window_fill==fill&&f.nodes[0].services.accepted==1);
    c.policy.telemetry=FW_TELEMETRY_INFERENCE;assert(direct(&c)==FW_E_VERSION);
    assert(f.nodes[0].app.cfg.policy.telemetry==FW_TELEMETRY_BOTH);
    c.config_version=2;c.policy_version=99;assert(direct(&c)==FW_E_UNAVAILABLE);
    c.policy_version=1;c.policy.operation=FW_RUN_DUTY_CYCLED;c.policy.sleep_time_s=0;
    assert(direct(&c)==FW_E_ARG);assert(f.nodes[0].app.cfg.config_version==1);
    c.policy.sleep_time_s=2;c.sleep_time_s=3;assert(direct(&c)==FW_E_ARG);
    c.sleep_time_s=0;c.config_version=0;assert(direct(&c)==FW_E_VERSION);
    c.config_version=2;c.has_policy=0;assert(direct(&c)==FW_OK);
    assert(f.nodes[0].app.cfg.policy.telemetry==FW_TELEMETRY_BOTH);
    assert(f.nodes[1].app.cfg.policy.telemetry==FW_TELEMETRY_LEGACY);
    puts("PASS protobuf policy versioning, idempotent duplicate, conflicting/stale rejection, omission preserves policy, node isolation");
    uint8_t invalid[]={0x0a,9,'v','i','r','t','u','a','l','-','1',0xa2,1,2,0x08};
    fw_proto_config_t out={0};assert(fw_proto_config_decode(&out,invalid,sizeof invalid)==FW_E_ARG);
    init(0);f.nodes[0].app.cfg.infer_with_context=NULL;f.nodes[0].app.cfg.model_version=0;
    c=config(FW_TELEMETRY_INFERENCE,0);assert(direct(&c)==FW_E_UNAVAILABLE);
}
static void sleep_test(void) {
    init(1);host_node_t *n=&f.nodes[0];fw_proto_config_t c=config(FW_TELEMETRY_BOTH,1);
    uint8_t wire[FW_PROTOBUF_MAX];size_t len=0;
    assert(fw_proto_config_encode(&c,wire,sizeof wire,&len)==FW_OK);
    assert(gateway_protobuf_config(&f,0,wire,len,1)==FW_OK);fleet_advance(&f,1500000);
    assert(n->app.cfg.config_version==1&&n->last_config_ack.len&&n->app.inference_count==1);
    assert(n->services.power.state==FW_POWER_SLEEP&&n->app.imu.suspended);
    assert(n->sensor.regs[0x7d]==0&&(n->sensor.regs[0x7c]&1)&&!(n->sensor.regs[3]&0xc0));
    assert(n->link.state==FW_RADIO_SLEEP);
    uint64_t start=f.now,cpu=n->cpu_ops,bus=n->bus_bytes,reads=n->sensor.reads,commits=n->sensor.committed;
    uint64_t mcu_sleep=n->services.power.state_us[FW_POWER_SLEEP];
    uint64_t sensor_sleep=n->sensor.power_state_us[BMI270_SENSOR_SUSPEND];
    uint64_t radio_sleep=n->link.state_us[FW_RADIO_SLEEP];
    fw_energy_result_t before,after;
    assert(fw_energy_estimate(&fw_datasheet_sleep_energy_profile,n->services.power.state_us,n->sensor.power_state_us,n->link.state_us,&before)==FW_OK);
    uint64_t stop=n->wake_at_us-125;fleet_advance(&f,stop);
    assert(n->cpu_ops==cpu&&n->bus_bytes==bus&&n->sensor.reads==reads&&n->sensor.committed==commits);
    assert(n->services.power.state_us[FW_POWER_SLEEP]-mcu_sleep==stop-start);
    assert(n->sensor.power_state_us[BMI270_SENSOR_SUSPEND]-sensor_sleep==stop-start);
    assert(n->link.state_us[FW_RADIO_SLEEP]-radio_sleep==stop-start);
    assert(fw_energy_estimate(&fw_datasheet_sleep_energy_profile,n->services.power.state_us,n->sensor.power_state_us,n->link.state_us,&after)==FW_OK);
    double expected=(3.3*7e-6+1.8*3.5e-6)*(double)(stop-start)/1e6;
    assert(fabs((after.total_j-before.total_j)-expected)<1e-12);
    assert(!fw_datasheet_sleep_energy_profile.calibrated);
    host_bind(n);uint8_t byte;
    assert(fw_i2c_read(0x68,0,&byte,1)==FW_E_UNAVAILABLE&&n->cpu_ops==cpu);
    uint64_t wake=n->wake_at_us;fleet_advance(&f,wake+30000);
    assert(n->services.power.state==FW_POWER_ACTIVE&&n->services.power.wakes==1&&n->app.imu.configured&&!n->app.imu.suspended);
    assert(n->app.cfg.policy.telemetry==FW_TELEMETRY_BOTH&&n->sensor.regs[0x7d]==6);
    puts("PASS remote BOTH + sleep: acknowledged config; BMI engines off + APS verified; MCU/I2C/DSP and radio stop; wake restores policy");
    puts("PASS sleep-state duration conservation and datasheet-anchor energy equation; estimate is uncalibrated, not measured");
}
static void sleep_failure_and_retained_test(void) {
    init(1);fw_proto_config_t c=config(FW_TELEMETRY_RAW,1);
    assert(direct(&c)==FW_OK);host_node_t *n=&f.nodes[0];
    /* Interrupt the first sensor power transaction. Sleep must be delayed. */
    fw_power_transition(&n->services.power,FW_POWER_DRAIN,f.now);
    n->services.power.deadline_us=f.now;n->fault=FW_E_IO;
    fleet_advance(&f,f.now+5000);
    assert(n->services.power.state==FW_POWER_DRAIN&&!n->app.imu.suspended&&n->suspend_failures==1);
    fleet_advance(&f,f.now+15000);
    assert(n->services.power.state==FW_POWER_SLEEP&&n->app.imu.suspended);
    c.config_version=2;c.policy.operation=FW_RUN_CONTINUOUS;c.policy.sleep_time_s=0;
    uint8_t wire[FW_PROTOBUF_MAX];size_t len=0;
    assert(fw_proto_config_encode(&c,wire,sizeof wire,&len)==FW_OK);
    assert(gateway_protobuf_config(&f,0,wire,len,1)==FW_OK);
    assert(n->app.cfg.config_version==1);
    uint64_t wake=n->wake_at_us;fleet_advance(&f,wake+100000);
    assert(n->app.cfg.config_version==2&&n->app.cfg.policy.operation==FW_RUN_CONTINUOUS);
    assert(n->services.power.state==FW_POWER_ACTIVE&&n->services.power.sleep_us==0);
    puts("PASS failed BMI270 suspend blocks MCU sleep; retained policy change applies after wake/reassociation");
}
static void configuration_mode_test(void) {
    sensor_t sensor;sensor_init(&sensor,1);uint8_t zero=0;
    assert(sensor_write(&sensor,0x7c,&zero,1)==FW_OK);sensor_advance(&sensor,1000000);
    assert(sensor.power_state_us[BMI270_SENSOR_CONFIGURATION]==1000000&&sensor.power_state_us[0]==0);
    uint8_t aps=1;assert(sensor_write(&sensor,0x7c,&aps,1)==FW_OK);sensor_advance(&sensor,2000000);
    assert(sensor.power_state_us[0]==1000000);
    puts("PASS BMI270 configuration mode is distinct from suspend; disabling engines alone does not imply lowest consumption");
}
/* Python passes actual generated protobuf bytes through virtual QoS1 MQTT and
 * decodes native MCU ACK. This fixture uses no Python-side MCU reconstruction. */
static int roundtrip(int argc,char **argv) {
    uint8_t wire[513];FILE *input=fopen(argv[1],"rb");if(!input)return 2;
    size_t len=fread(wire,1,sizeof wire,input);fclose(input);init(1);
    if(argc==5){f.nodes[0].app.cfg.infer_with_context=NULL;f.nodes[0].app.cfg.model_version=0;}
    if(gateway_protobuf_config(&f,0,wire,len,1)!=FW_OK)return 3;
    fleet_advance(&f,1600000);host_node_t *n=&f.nodes[0];
    if(!n->last_config_ack.len)return 4;
    FILE *out=fopen(argv[2],"wb");if(!out)return 5;
    if(fwrite(n->last_config_ack.data,1,n->last_config_ack.len,out)!=n->last_config_ack.len||fclose(out))return 6;
    out=fopen(argv[3],"w");if(!out)return 7;
    fprintf(out,"{\"mode\":%u,\"state\":%u,\"version\":%u,\"inferences\":%u,\"raw\":%u,\"sensor_power\":%u,\"sensor_aps\":%u,\"peer_version\":%u}\n",
        (unsigned)n->app.cfg.policy.telemetry,(unsigned)n->services.power.state,n->app.cfg.config_version,
        n->app.inference_count,n->app.has_sent_sample,n->sensor.regs[0x7d],n->sensor.regs[0x7c]&1,f.nodes[1].app.cfg.config_version);
    return fclose(out)?8:0;
}
int main(int argc,char **argv) {
    if(argc==4||argc==5)return roundtrip(argc,argv);
    assert(argc==1);protocol_tests();sleep_test();sleep_failure_and_retained_test();configuration_mode_test();return 0;
}
