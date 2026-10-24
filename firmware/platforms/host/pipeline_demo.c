#include <stdio.h>
#include "fleet.h"
static fleet_t fleet;
static void hex(const uint8_t *bytes,size_t n){for(size_t i=0;i<n;i++)printf("%02x",bytes[i]);}
int main(void) {
    static const inertial_trace_point_t points[]={
        {0,{{0,0,1000000},{0,0,0}}},
        {2500,{{1000000,-2000000,250000},{-125000000,500000000,125000000}}},
        {5000,{{-500000,1000000,-250000},{125000000,-500000000,-125000000}}}
    };
    fleet_init(&fleet,1,42);host_node_t *node=&fleet.nodes[0];
    inertial_config_t cfg=inertial_default_config(42);cfg.profile=INERTIAL_TRACE;
    cfg.trace=points;cfg.trace_count=3;
    if(sensor_set_regressor(&node->sensor,&cfg)!=FW_OK)return 1;
    node->app.cfg.send_interval_ms=0;node->app.cfg.features_mode=2;
    fw_clock_sync(&node->app.clock,1700000000,0,0);
    puts("t_virtual_us,sample_id,ax_ug,ay_ug,az_ug,gx_udps,gy_udps,gz_udps,i2c_hex,ax_ms2,ay_ms2,az_ms2,gx_rads,gy_rads,gz_rads,mcu_protobuf_hex");
    uint32_t previous=0;
    for(uint64_t t=125;t<=10000;t+=125) {
        fleet_advance(&fleet,t);
        if(node->app.sample_seq==previous)continue;
        previous=node->app.sample_seq;
        if(!node->tx.count)return 2;
        frame_t *frame=&node->tx.frames[(node->tx.head+node->tx.count-1)%HOST_QUEUE];
        if(frame->kind!=FW_PAYLOAD_DATA2_PROTOBUF)return 3;
        printf("%llu,%llu",(unsigned long long)t,(unsigned long long)node->last_sensor_id);
        for(unsigned i=0;i<3;i++)printf(",%d",node->published_physical.acc_ug[i]);
        for(unsigned i=0;i<3;i++)printf(",%d",node->published_physical.gyr_udps[i]);
        putchar(',');hex(node->published_sensor_bytes,12);
        for(unsigned i=0;i<3;i++)printf(",%.9g",(double)node->app.last_sample.acc_ms2[i]);
        for(unsigned i=0;i<3;i++)printf(",%.9g",(double)node->app.last_sample.gyr_rads[i]);
        putchar(',');hex(frame->data,frame->len);putchar('\n');
    }
    return 0;
}
