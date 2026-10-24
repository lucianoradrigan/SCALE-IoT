#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fleet.h"
static fleet_t f,g;
static void init(fleet_t *v,unsigned count,unsigned qos) {
    fleet_init(v,count,42);
    for(unsigned i=0;i<count;i++){v->nodes[i].app.cfg.stream_samples=0;v->nodes[i].app.cfg.features_mode=0;}
    assert(fleet_enable_network(v,qos)==FW_OK);
}
static void ready(fleet_t *v,unsigned count,unsigned qos) {
    init(v,count,qos);fleet_advance(v,1500000);
    for(unsigned i=0;i<count;i++) {
        if(v->nodes[i].mqtt.state!=MQTT_ONLINE)fprintf(stderr,"not ready node=%u wifi=%u mqtt=%u assoc=%llu timeouts=%llu q=%u\n",i,
            v->nodes[i].wifi.state,v->nodes[i].mqtt.state,(unsigned long long)v->nodes[i].wifi.associations,
            (unsigned long long)v->nodes[i].wifi.timeouts,v->nodes[i].tx.count);
        assert(v->nodes[i].wifi.state==WIFI_CONNECTED&&v->nodes[i].mqtt.state==MQTT_ONLINE);
        assert(v->broker_subscribed[i]);
    }
}
static void publish(fleet_t *v,unsigned node) {
    uint8_t b[128];size_t n;bmi270_sample_t sample={0};sample.acc_ms2[2]=9.80665f;
    host_node_t *s=&v->nodes[node];
    assert(fw_proto_data2(s->app.cfg.device_id,&sample,s->app.cfg.config_version,0,b,sizeof b,&n)==FW_OK);
    host_bind(s);assert(fw_send_bytes(b,n)==FW_OK);
}
static void codec_tests(void) {
    uint8_t b[512];size_t len=0;mqtt_packet_t p,before;
    const uint8_t puback[]={0x40,2,0x12,0x34};
    assert(mqtt_packet_decode(&p,puback,sizeof puback)==FW_OK&&p.type==4&&p.packet_id==0x1234);
    assert(mqtt_packet_encode(3,"a",0x1234,1,1,(const uint8_t *)"x",1,b,sizeof b,&len)==FW_OK);
    const uint8_t expected[]={0x3a,6,0,1,'a',0x12,0x34,'x'};assert(len==sizeof expected&&!memcmp(b,expected,len));
    assert(mqtt_packet_decode(&p,b,len)==FW_OK&&p.dup&&p.qos==1&&p.packet_id==0x1234&&p.payload[0]=='x');
    before=p;b[1]++;assert(mqtt_packet_decode(&p,b,len)==FW_E_ARG&&!memcmp(&p,&before,sizeof p));
    const uint8_t invalid[][4]={{0x40,2,0,0},{0xc1,0,0,0},{0x36,0,0,0},{0x20,2,0,5}};
    for(unsigned i=0;i<4;i++)assert(mqtt_packet_decode(&p,invalid[i],i==1?2:4)==FW_E_ARG);
    uint32_t seed=71;uint8_t malformed[96];
    for(unsigned run=0;run<10000;run++) {
        for(unsigned j=0;j<sizeof malformed;j++){seed=seed*1664525u+1013904223u;malformed[j]=(uint8_t)(seed>>24);}
        memset(&p,0x55,sizeof p);before=p;
        if(mqtt_packet_decode(&p,malformed,2+run%94)!=FW_OK)assert(!memcmp(&p,&before,sizeof p));
    }
    puts("PASS MQTT 3.1.1 golden bytes, big-endian packet IDs, DUP/QoS and bounded malformed packets");
}
static void scale_tests(void) {
    const unsigned sizes[]={1,4,8,16,32};
    for(unsigned k=0;k<sizeof sizes/sizeof sizes[0];k++) {
        unsigned count=sizes[k];if(count>HOST_NODES)continue;ready(&f,count,1);
        for(unsigned i=0;i<count;i++) {
            for(unsigned j=0;j<i;j++){assert(memcmp(f.nodes[i].wifi.mac,f.nodes[j].wifi.mac,6));assert(strcmp(f.nodes[i].mqtt.client_id,f.nodes[j].mqtt.client_id));}
            publish(&f,i);
        }
        fleet_advance(&f,3500000);
        for(unsigned i=0;i<count;i++) {
            if(f.nodes[i].mqtt.pubacks!=1||f.nodes[i].mqtt.broker_receipts!=1)fprintf(stderr,"publish count=%u node=%u pubacks=%llu receipts=%llu state=%u timeout=%llu inflight=%u outbox=%u tx=%u generation=%u\n",count,i,
                (unsigned long long)f.nodes[i].mqtt.pubacks,(unsigned long long)f.nodes[i].mqtt.broker_receipts,f.nodes[i].mqtt.state,
                (unsigned long long)f.nodes[i].mqtt.timeouts,f.nodes[i].mqtt.inflight_id,f.nodes[i].mqtt.outbox.count,f.nodes[i].tx.count,f.session_generation[i]);
            if(f.nodes[i].mqtt.pubacks!=1||f.nodes[i].mqtt.broker_receipts!=1) {
                fprintf(stderr,"wifi=%u apassoc=%u broker=%u vm attempts=%llu receiverbusy=%llu collisions=%llu drops=%llu apq=%u\n",f.nodes[i].wifi.state,
                    f.ap_associated[i],f.broker_connected[i],(unsigned long long)f.medium.actor[i].attempts,(unsigned long long)f.medium.actor[i].receiver_busy,
                    (unsigned long long)f.medium.actor[i].collisions,(unsigned long long)f.nodes[i].drops,f.downlink.count);
                (void)fleet_trace_csv(&f,"/tmp/nebula_network_failure.csv");
            }
            assert(f.nodes[i].mqtt.pubacks==1&&f.nodes[i].mqtt.broker_receipts==1);
        }
        printf("PASS %u stations: association + MQTT CONNECT/SUBSCRIBE + simultaneous node-specific protobuf/PUBACK\n",count);
    }
    ready(&f,4,1);ready(&g,4,1);assert(!memcmp(&f,&g,sizeof f));
    puts("PASS deterministic replay with private Wi-Fi and MQTT state");
}
static void loss_and_session_tests(void) {
    ready(&f,2,1);f.puback_loss_per_mille=1000;publish(&f,0);
    fleet_advance(&f,1510000);
    assert(f.nodes[0].link.acknowledged>0&&f.nodes[0].mqtt.broker_receipts==1&&!f.nodes[0].mqtt.pubacks);
    assert(f.nodes[0].mqtt.waiting_puback&&f.broker_puback_drops==1);
    f.puback_loss_per_mille=0;fleet_advance(&f,2300000);
    assert(f.nodes[0].mqtt.pubacks==1&&f.nodes[0].mqtt.broker_receipts==1&&f.nodes[0].mqtt.reconnects>=1&&f.broker_duplicates==1);
    assert(f.nodes[1].mqtt.reconnects==0);
    puts("PASS MAC ACK is not PUBACK; missing PUBACK reconnects and redelivers DUP with stable ID, isolated from peer");
    ready(&f,2,1);wifi_link_profile_t bad={-95,2,1,1000,0};assert(fleet_set_link(&f,0,&bad)==FW_OK);
    publish(&f,0);publish(&f,1);fleet_advance(&f,1600000);
    assert(f.nodes[0].mqtt.pubacks==0&&f.nodes[1].mqtt.pubacks==1&&f.medium.actor[0].phy_errors>0);
    assert(vm_actor_airtime_us(&f.medium,0,100)>vm_actor_airtime_us(&f.medium,1,100));
    wifi_link_profile_t good={-45,35,6,0,0};assert(fleet_set_link(&f,0,&good)==FW_OK);
    fleet_advance(&f,2500000);assert(f.nodes[0].mqtt.pubacks==1);
    puts("PASS per-station rate/PER and independent degradation/recovery");
    ready(&f,2,1);f.broker_online=0;publish(&f,0);fleet_advance(&f,1510000);
    assert(f.nodes[0].mqtt.waiting_puback&&!f.nodes[0].mqtt.broker_receipts);
    uint64_t mac=f.nodes[0].link.acknowledged;assert(mac>0);
    f.broker_online=1;fleet_advance(&f,2300000);assert(f.nodes[0].mqtt.pubacks==1);
    puts("PASS upstream broker outage preserves distinction from Wi-Fi MAC delivery");
    ready(&f,1,1);f.puback_loss_per_mille=1000;
    for(unsigned i=0;i<FW_RADIO_QUEUE;i++)publish(&f,0);
    host_bind(&f.nodes[0]);uint8_t extra[]={4,'d','s'};
    assert(fw_send_bytes(extra,sizeof extra)==FW_E_OVERFLOW);
    assert(f.nodes[0].queue_full==1&&f.nodes[0].mqtt.queue_full==1);
    fleet_advance(&f,1510000);assert(f.nodes[0].mqtt.waiting_puback&&f.nodes[0].mqtt.outbox.count==4);
    f.puback_loss_per_mille=0;fleet_advance(&f,2400000);assert(f.nodes[0].mqtt.pubacks==4);
    puts("PASS QoS 1 outbox backpressure reaches MCU and recovers after missing response");
    ready(&f,1,1);f.nodes[0].mqtt.keepalive_us=10000;fleet_advance(&f,1550000);
    assert(f.nodes[0].mqtt.pings>0&&!f.nodes[0].mqtt.timeouts);
    f.broker_online=0;fleet_advance(&f,2200000);assert(f.nodes[0].mqtt.timeouts>0);
    puts("PASS PINGREQ/PINGRESP and keepalive response timeout");
}
static void ap_tests(void) {
    ready(&f,2,0);f.ap_online=0;fleet_advance(&f,1900000);
    assert(f.nodes[0].wifi.state!=WIFI_CONNECTED&&f.nodes[1].wifi.state!=WIFI_CONNECTED);
    f.ap_online=1;fleet_advance(&f,2600000);
    for(unsigned i=0;i<2;i++)assert(f.nodes[i].wifi.associations>=2&&f.nodes[i].mqtt.state==MQTT_ONLINE);
    puts("PASS missed beacons disconnect stations and AP recovery reassociates clients");
    init(&f,4,0);f.ap_capacity=2;fleet_advance(&f,1500000);
    unsigned connected=0;for(unsigned i=0;i<4;i++)connected+=f.nodes[i].wifi.state==WIFI_CONNECTED;
    assert(connected==2&&f.ap_rejections>0);
    f.ap_capacity=4;fleet_advance(&f,2500000);
    for(unsigned i=0;i<4;i++)assert(f.nodes[i].mqtt.state==MQTT_ONLINE);
    puts("PASS AP association capacity, explicit rejection, retry and recovery");
    fleet_t *cases[]={&f,&g};
    for(unsigned k=0;k<2;k++) {
        fleet_t *v=cases[k];fleet_init(v,2,42);
        for(unsigned i=0;i<2;i++) {
            v->nodes[i].app.cfg.stream_samples=0;v->nodes[i].app.cfg.features_mode=0;
            uint8_t packet[100]={4};host_bind(&v->nodes[i]);assert(fw_send_bytes(packet,sizeof packet)==FW_OK);
        }
        v->medium.profile.cw_min=0;v->medium.profile.cw_max=0;
        assert(fleet_set_hidden(v,0,1,k==0)==FW_OK);
        fleet_advance(v,125);v->medium.actor[0].slots=0;v->medium.actor[1].slots=10;
        fleet_advance(v,1000);
    }
    assert(f.medium.actor[0].collisions&&f.medium.actor[1].collisions);
    assert(fleet_trace_csv(&f,"results/hidden_station_trace.csv")==FW_OK);
    assert(g.medium.actor[0].collisions==0&&g.medium.actor[1].collisions==0);
    puts("PASS staggered hidden-node overlap collides; visible stations defer");
}
static void fresh_gyro_test(void) {
    fleet_init(&f,1,42);host_node_t *n=&f.nodes[0];n->now=2500;sensor_advance(&n->sensor,2500);host_bind(n);
    bmi270_sample_t sample;assert(bmi270_min_read(&n->app.imu,&sample)==FW_OK);
    bmi270_settings_t settings=n->app.imu.settings;settings.acc_odr_x10=16000;settings.gyr_range_dps=125;
    assert(bmi270_min_reconfigure(&n->app.imu,&settings)==FW_OK);
    n->now=3125;sensor_advance(&n->sensor,n->now);memset(&sample,0x55,sizeof sample);bmi270_sample_t before=sample;
    assert(bmi270_min_read(&n->app.imu,&sample)==FW_NO_DATA&&!memcmp(&sample,&before,sizeof sample));
    n->now=5000;sensor_advance(&n->sensor,n->now);assert(bmi270_min_read(&n->app.imu,&sample)==FW_OK);
    assert(n->app.imu.gyro_ready_seen);
    n->now=5625;sensor_advance(&n->sensor,n->now);assert(bmi270_min_read(&n->app.imu,&sample)==FW_OK);
    puts("PASS live range/ODR change waits for first fresh gyro, then permits independent slower-gyro reuse");
}
static void config_and_sleep(void) {
    ready(&f,2,1);uint8_t oversized[FW_RADIO_MTU]={0};
    assert(gateway_protobuf_config(&f,0,oversized,sizeof oversized,1)!=FW_OK&&!f.retained_valid[0]);
    uint8_t config[]={0x0a,9,'v','i','r','t','u','a','l','-','1',0x10,1,0x20,0x90,3,0x28,0xfa,1};
    assert(gateway_protobuf_config(&f,0,config,sizeof config,0)==FW_OK);fleet_advance(&f,1550000);
    assert(f.nodes[0].app.cfg.config_version==1&&f.nodes[1].app.cfg.config_version==0&&f.nodes[0].last_config_ack.len);
    host_bind(&f.nodes[0]);uint8_t features[80]={0};
    uint64_t receipts=f.nodes[0].mqtt.broker_receipts;
    assert(fw_packet_emit(FW_TYPE_FEATURES,1,0,0,features,sizeof features)==FW_OK);
    assert(f.nodes[0].diagnostics.count==1&&f.nodes[0].diagnostic_frames==1);
    fleet_advance(&f,1560000);assert(f.nodes[0].mqtt.broker_receipts==receipts);
    puts("PASS internal DSP diagnostic retained locally without masquerading as original MQTT Data_2");
    puts("PASS subscribed MQTT Config routed to one MCU, real I2C configuration and MCU protobuf ACK returned");
    ready(&f,2,1);host_node_t *n=&f.nodes[0];host_bind(n);
    fw_node_command_t c={0};c.sensor=(fw_control_cmd_t){1,4000,4000,4,250,4,1,1,1800000,10};c.sleep_time_s=1;c.sleep_window_size=1;
    assert(fw_config_service_apply(&n->services,&n->app,&n->acquisition,&c,f.now)==FW_OK);
    fleet_advance(&f,1550000);assert(n->services.power.state==FW_POWER_SLEEP&&n->sensor.regs[0x7d]==0);
    config[12]=2;assert(gateway_protobuf_config(&f,0,config,sizeof config,1)==FW_OK);
    assert(f.retained_pending[0]);uint64_t wake=n->wake_at_us;
    fleet_advance(&f,wake+500000);assert(n->services.power.wakes==1&&n->wifi.associations>=2);
    assert(n->app.cfg.config_version==2&&n->services.power.sleep_us==0&&f.nodes[1].mqtt.state==MQTT_ONLINE);
    assert(fleet_trace_csv(&f,"results/wifi_mqtt_sleep_trace.csv")==FW_OK);
    puts("PASS sleep notice/drain, sensor suspend, reassociation/MQTT resubscribe and deferred retained Config after wake");
}
int main(void){setbuf(stdout,NULL);codec_tests();scale_tests();loss_and_session_tests();ap_tests();fresh_gyro_test();config_and_sleep();return 0;}
