#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "fleet.h"
static fleet_t fleet;
int main(void) {
    inertial_config_t cfg=inertial_default_config(42);
    inertial_regressor_t a,b;
    assert(inertial_regressor_init(&a,&cfg)==0&&inertial_regressor_init(&b,&cfg)==0);
    int changed[6]={0};inertial_signal_t first=a.output;
    for(unsigned tick=0;tick<10000;tick++) {
        assert(inertial_regressor_step(&a)==0&&inertial_regressor_step(&b)==0);
        assert(memcmp(&a.output,&b.output,sizeof a.output)==0);
        for(unsigned axis=0;axis<3;axis++) {
            changed[axis]|=a.output.acc_ug[axis]!=first.acc_ug[axis];
            changed[axis+3]|=a.output.gyr_udps[axis]!=first.gyr_udps[axis];
        }
    }
    for(unsigned i=0;i<6;i++)assert(changed[i]);
    puts("PASS six-axis C regressor: seeded repeatability, independent acceleration and angular-rate outputs");
    static const inertial_trace_point_t trace[]={
        {0,{{0,0,1000000},{0,0,0}}},
        {2500,{{1000000,-2000000,250000},{-125000000,500000000,125000000}}},
        {5000,{{-500000,1000000,-250000},{125000000,-500000000,-125000000}}}
    };
    fleet_init(&fleet,1,42);host_node_t *node=&fleet.nodes[0];host_bind(node);
    assert(node->app.cfg.wire_format==FW_WIRE_PROTOBUF);
    cfg.profile=INERTIAL_TRACE;cfg.trace=trace;cfg.trace_count=3;
    assert(inertial_regressor_init(&a,&cfg)==0);
    for(unsigned i=0;i<10;i++)assert(inertial_regressor_step(&a)==0);
    assert(a.output.acc_ug[0]==500000&&a.output.acc_ug[1]==-1000000&&a.output.acc_ug[2]==625000);
    assert(a.output.gyr_udps[0]==-62500000&&a.output.gyr_udps[1]==250000000&&a.output.gyr_udps[2]==62500000);
    assert(sensor_set_regressor(&node->sensor,&cfg)==FW_OK);
    node->now=2500;sensor_advance(&node->sensor,2500);
    const uint8_t expected[]={0x00,0x10,0x00,0xe0,0x00,0x04,0x00,0xe0,0xff,0x7f,0x00,0x20};
    inertial_regressor_t physical=node->sensor.physical;
    bmi270_sample_t sample;
    assert(bmi270_min_read(&node->app.imu,&sample)==FW_OK);
    assert(memcmp(node->last_sensor_bytes,expected,12)==0);
    assert(memcmp(&physical,&node->sensor.physical,sizeof physical)==0);
    assert(sample.acc_raw[0]==4096&&sample.acc_raw[1]==-8192&&sample.acc_raw[2]==1024);
    assert(sample.gyr_raw[0]==-8192&&sample.gyr_raw[1]==32767&&sample.gyr_raw[2]==8192);
    assert(fabsf(sample.acc_ms2[0]-9.80665f)<1e-6f);
    assert(fabsf(sample.acc_ms2[1]+19.6133f)<1e-5f);
    assert(fabsf(sample.gyr_rads[0]+2.18166156f)<1e-6f);
    assert(bmi270_min_read(&node->app.imu,&sample)==FW_NO_DATA);
    uint8_t old[12];memcpy(old,node->last_sensor_bytes,12);
    node->now=5000;sensor_advance(&node->sensor,5000);
    assert(memcmp(old,node->sensor.regs+0x0c,12)!=0);
    assert(fw_app_step(&node->app)==FW_OK);
    frame_t packet;assert(radio_pop(&node->tx,&packet)==FW_OK);
    assert(packet.kind==FW_PAYLOAD_DATA2_PROTOBUF&&packet.data[0]==2);
    assert(node->app.last_sample.acc_raw[0]==-2048);
    puts("PASS physical units -> range/saturation -> 12 exact I2C bytes -> MCU signed decoding and SI conversion -> C protobuf");
    bmi270_settings_t next=node->app.imu.settings;next.acc_range_g=2;next.gyr_range_dps=250;
    physical=node->sensor.physical;
    assert(bmi270_min_reconfigure(&node->app.imu,&next)==FW_OK);
    assert(memcmp(&physical,&node->sensor.physical,sizeof physical)==0);
    node->now=7500;sensor_advance(&node->sensor,7500);
    assert(bmi270_min_read(&node->app.imu,&sample)==FW_OK);
    assert(sample.acc_raw[0]==-8192&&fabsf(sample.acc_ms2[0]+4.903325f)<1e-6f);
    assert(sample.gyr_raw[1]==-32768); /* Saturation at the narrower gyro range. */
    assert(fabsf(sample.gyr_rads[1]+4.36332313f)<1e-6f);
    physical=node->sensor.physical;
    uint8_t reset=0xb6;assert(fw_i2c_write(0x68,0x7e,&reset,1)==FW_OK);
    assert(memcmp(&physical,&node->sensor.physical,sizeof physical)==0);
    for(unsigned i=0;i<3;i++)assert(node->sensor.committed_physical.acc_ug[i]==0&&node->sensor.committed_physical.gyr_udps[i]==0);
    uint8_t buf[FW_PROTOBUF_MAX];memset(buf,0x55,sizeof buf);size_t length=123;
    assert(fw_proto_data2("virtual-1",&sample,1,1700000000,buf,1,&length)==FW_E_OVERFLOW);
    assert(buf[0]==0x55&&length==123);
    sample.acc_ms2[0]=NAN;
    assert(fw_proto_data2("virtual-1",&sample,1,0,buf,sizeof buf,&length)==FW_E_ARG);
    fw_proto_config_t parsed,before;memset(&parsed,0x55,sizeof parsed);before=parsed;
    const uint8_t truncated[]={0x0a,0x7f,'x'};
    assert(fw_proto_config_decode(&parsed,truncated,sizeof truncated)==FW_E_ARG);
    assert(memcmp(&before,&parsed,sizeof parsed)==0);
    puts("PASS independent range changes, sign/saturation, protobuf finite-input/capacity/malformed-input specs");
    {   /* InferResult carries device DSP features (field 12) and measured timings (8, 9). */
        const float probs[3]={0.75f,0.25f,0.0f};float feats[FEATURES_COUNT];
        for(unsigned i=0;i<FEATURES_COUNT;i++)feats[i]=(float)i-2.5f;
        assert(fw_proto_infer_result("virtual-1",1,1,0,0,0.5f,probs,3,feats,FEATURES_COUNT,120,345,buf,sizeof buf,&length)==FW_OK);
        assert(buf[0]==7);
        size_t at=0;for(size_t i=1;i+1<length;i++)if(buf[i]==((12u<<3)|2u)&&buf[i+1]==FEATURES_COUNT*4u){at=i+2;break;}
        assert(at&&at+FEATURES_COUNT*4u+2u==length&&memcmp(buf+at,feats,sizeof feats)==0); /* LE host. */
        const uint8_t timing[]={8u<<3,120,9u<<3,0xd9,0x02};
        int found=0;for(size_t i=1;i+sizeof timing<=length;i++)if(!memcmp(buf+i,timing,sizeof timing))found=1;
        assert(found);
        assert(fw_proto_infer_result("virtual-1",1,1,0,0,0.5f,probs,3,NULL,0,0,0,buf,sizeof buf,&length)==FW_OK);
        for(size_t i=1;i+1<length;i++)assert(!(buf[i]==((12u<<3)|2u)&&buf[i+1]==FEATURES_COUNT*4u));
        assert(fw_proto_infer_result("virtual-1",1,1,0,0,0.5f,probs,3,NULL,3,0,0,buf,sizeof buf,&length)==FW_E_ARG);
        assert(fw_proto_infer_result("virtual-1",1,1,0,0,0.5f,probs,3,feats,FW_PROTO_FEATURES_MAX+1,0,0,buf,sizeof buf,&length)==FW_E_ARG);
        feats[7]=INFINITY;
        assert(fw_proto_infer_result("virtual-1",1,1,0,0,0.5f,probs,3,feats,FEATURES_COUNT,0,0,buf,sizeof buf,&length)==FW_E_ARG);
        puts("PASS InferResult protobuf features/timing fields and invalid-feature rejection");
    }
    /* Bounded malformed-input stress: failure must leave decoded state intact. */
    uint32_t fuzz=19;uint8_t random[96];
    for(unsigned run=0;run<10000;run++) {
        for(unsigned i=0;i<sizeof random;i++){fuzz=fuzz*1664525u+1013904223u;random[i]=(uint8_t)(fuzz>>24);}
        memset(&parsed,0x55,sizeof parsed);before=parsed;
        fw_status_t result=fw_proto_config_decode(&parsed,random,1+run%sizeof random);
        if(result!=FW_OK)assert(memcmp(&parsed,&before,sizeof parsed)==0);
    }
    cfg=inertial_default_config(3);cfg.period_us=250;
    sensor_t cadence;sensor_init(&cadence,3);
    assert(sensor_set_regressor(&cadence,&cfg)==FW_OK);sensor_advance(&cadence,10000);
    assert(cadence.physical.tick==40&&cadence.physical.time_us==10000);
    puts("PASS bounded protobuf malformed-input stress and physical regressor cadence independent of sensor ODR");
    fleet_init(&fleet,2,42);fleet_advance(&fleet,6000000);
    for(unsigned i=0;i<2;i++) {
        host_node_t *n=&fleet.nodes[i];
        assert(n->app.emitted_windows==1&&n->last_sample.kind==FW_PAYLOAD_DATA2_PROTOBUF);
        assert(n->last_sample.data[0]==2&&n->last_sample.data[1]==0x0a);
        assert(n->last_sample.data[2]==9&&memcmp(n->last_sample.data+3,n->app.cfg.device_id,9)==0);
    }
    assert(fleet.nodes[0].app.dsp.z!=fleet.nodes[1].app.dsp.z);
    puts("PASS default protobuf profile: two independent nodes run real DSP and emit node-specific MCU protobuf");
    return 0;
}
