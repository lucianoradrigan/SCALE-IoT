#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fleet.h"
#include "mcu_controller.h"
static fw_fleet_gateway_t gateway;
static fleet_t fleet;
static void core(void) {
    fw_fleet_gateway_init(&gateway,19);
    uint8_t packets[2][128];size_t lengths[2];bmi270_sample_t sample={0};
    for(unsigned i=0;i<2;i++) {
        char id[16];snprintf(id,sizeof id,"virtual-%u",i+1);
        assert(fw_fleet_gateway_register(&gateway,i,id)==FW_OK);
        assert(fw_proto_data2(id,&sample,0,0,packets[i],128,&lengths[i])==FW_OK);
    }
    assert(fw_fleet_gateway_register(&gateway,2,"virtual-1")==FW_E_ID);
    int done=0;
    for(unsigned i=0;i<4;i++)assert(fw_fleet_gateway_offer(&gateway,0,(uint16_t)(i+1),0,FW_GATEWAY_DATA,packets[0],lengths[0],0,10,&done)==FW_OK);
    assert(fw_fleet_gateway_offer(&gateway,0,7,0,FW_GATEWAY_DATA,packets[0],lengths[0],0,10,&done)==FW_E_OVERFLOW);
    assert(fw_fleet_gateway_offer(&gateway,1,1,0,FW_GATEWAY_DATA,packets[1],lengths[1],0,10,&done)==FW_OK);
    assert(fw_fleet_gateway_offer(&gateway,1,2,0,FW_GATEWAY_DATA,packets[0],lengths[0],0,10,&done)==FW_E_ID);
    fw_bridge_message_t first,next;fw_gateway_event_t event;
    assert(fw_fleet_gateway_peek(&gateway,&first)==FW_OK&&first.node==0);
    assert(fw_fleet_gateway_peek(&gateway,&next)==FW_OK&&first.token==next.token);
    assert(fw_fleet_gateway_confirm(&gateway,18,first.token,&event)==FW_E_VERSION);
    assert(fw_fleet_gateway_confirm(&gateway,19,first.token,&event)==FW_OK);
    assert(fw_fleet_gateway_offer(&gateway,0,1,1,FW_GATEWAY_DATA,packets[0],lengths[0],0,10,&done)==FW_OK&&done);
    assert(fw_fleet_gateway_peek(&gateway,&next)==FW_OK&&next.node==1);
    uint8_t wire[640];size_t n=0;assert(fw_bridge_encode(&next,wire,sizeof wire,&n)==FW_OK);
    fw_bridge_message_t decoded;assert(fw_bridge_decode(&decoded,wire,n)==FW_OK&&decoded.token==next.token&&!memcmp(decoded.payload,next.payload,next.length));
    wire[n-1]^=1;assert(fw_bridge_decode(&decoded,wire,n)==FW_E_IO);
    puts("PASS private bounded queues, sender/protobuf identity, stable lease, round-robin fairness, upstream dedup and epoch/CRC rejection");
}
static void integrated(void) {
    fleet_init(&fleet,4,377);for(unsigned i=0;i<4;i++)fleet.nodes[i].app.cfg.send_interval_ms=100;
    assert(fleet_enable_network(&fleet,1)==FW_OK);assert(fleet_gateway_enable(&fleet,71)==FW_OK);
    fleet_advance(&fleet,100000);
    for(unsigned i=0;i<4;i++)assert(fleet.gateway.nodes[i].count&&fleet.nodes[i].mqtt.pubacks==0);
    fw_bridge_message_t m;unsigned seen=0;
    for(unsigned i=0;i<4;i++) {
        assert(fw_fleet_gateway_peek(&fleet.gateway,&m)==FW_OK);seen|=1u<<m.node;
        assert(fleet_gateway_confirm(&fleet,m.epoch,m.token)==FW_OK);
        fleet_advance(&fleet,fleet.now+2000);
    }
    assert(seen==15);
    fw_proto_config_t cfg={0};strcpy(cfg.id_device,"virtual-3");cfg.config_version=1;cfg.acc_sampling=800;cfg.gyro_sensibility=250;cfg.send_interval_s=1;
    fw_bridge_message_t command={0};command.epoch=71;command.type=FW_BRIDGE_CONFIG;command.flags=1;
    strcpy(command.identity,"virtual-3");size_t len=0;
    assert(fw_proto_config_encode(&cfg,command.payload,sizeof command.payload,&len)==FW_OK);command.length=(uint16_t)len;
    assert(fleet_gateway_config(&fleet,&command)==FW_OK);fleet_advance(&fleet,fleet.now+30000);
    assert(fleet.nodes[2].app.cfg.config_version==1&&fleet.nodes[1].app.cfg.config_version==0);
    strcpy(command.identity,"virtual-2");assert(fleet_gateway_config(&fleet,&command)==FW_E_ID);
    strcpy(command.identity,"virtual-3");fleet.nodes[2].sleep_until=fleet.now+50000;
    fleet_advance(&fleet,fleet.now+1000);cfg.config_version=2;
    assert(fw_proto_config_encode(&cfg,command.payload,sizeof command.payload,&len)==FW_OK);command.length=(uint16_t)len;
    assert(fleet_gateway_config(&fleet,&command)==FW_OK&&fleet.nodes[2].app.cfg.config_version==1);
    fleet_advance(&fleet,fleet.now+300000);assert(fleet.nodes[2].app.cfg.config_version==2);
    assert(fleet.nodes[1].app.cfg.config_version==0);
    puts("PASS four-node real acquisition -> concentrator; no early virtual PUBACK; external completion -> node ACK; targeted unchanged Config downlink");
}
static void scaling(void) {
    fw_fleet_gateway_init(&gateway,7);bmi270_sample_t sample={0};
    for(unsigned node=0;node<NEBULA_MAX_NODES;node++) {
        char identity[32];snprintf(identity,sizeof identity,"virtual-%u",node+1);
        assert(fw_fleet_gateway_register(&gateway,node,identity)==FW_OK);
        uint8_t bytes[128];size_t len=0;int completed;
        assert(fw_proto_data2(identity,&sample,0,0,bytes,sizeof bytes,&len)==FW_OK);
        for(unsigned j=0;j<FW_GATEWAY_DEPTH;j++)assert(fw_fleet_gateway_offer(&gateway,node,(uint16_t)(j+1),0,FW_GATEWAY_DATA,bytes,len,0,0,&completed)==FW_OK);
        assert(fw_fleet_gateway_offer(&gateway,node,99,0,FW_GATEWAY_DATA,bytes,len,0,0,&completed)==FW_E_OVERFLOW);
    }
    for(unsigned i=0;i<NEBULA_MAX_NODES*FW_GATEWAY_DEPTH;i++) {
        fw_bridge_message_t m;fw_gateway_event_t e;
        assert(fw_fleet_gateway_peek(&gateway,&m)==FW_OK&&m.node==i%NEBULA_MAX_NODES);
        assert(fw_fleet_gateway_confirm(&gateway,m.epoch,m.token,&e)==FW_OK);
    }
    fw_bridge_message_t m;assert(fw_fleet_gateway_peek(&gateway,&m)==FW_NO_DATA);
    printf("PASS %u independent full queues, bounded overflow and round-robin draining without starvation\n",NEBULA_MAX_NODES);
}
static void sd_ack_chain(void) {
    static uint8_t image[32*512];memset(image,0xff,sizeof image);
    fleet_init(&fleet,1,811);host_node_t *n=&fleet.nodes[0];n->app.cfg.stream_samples=0;
    assert(fleet_enable_network(&fleet,1)==FW_OK&&fleet_gateway_enable(&fleet,29)==FW_OK);
    assert(fleet_sd_attach(&fleet,0,image,32,0)==FW_OK&&fleet_sd_spool_enable(&fleet,0,1)==FW_OK);
    fw_node_command_t c={0};c.sensor=(fw_control_cmd_t){1,16000,4000,8,500,4,1,1,1800000,1000};
    fw_mcu_policy_t p={0};p.telemetry=FW_TELEMETRY_RAW;p.communication=FW_COMM_STORE_FORWARD;
    p.upload_interval_ms=200;p.upload_window_ms=1000;host_bind(n);
    assert(fw_mcu_configure(&n->app,&n->services,&n->acquisition,&c,&p,0)==FW_OK);
    fleet_advance(&fleet,150000);assert(fw_sd_spool_count(&n->spool)==1&&!fleet.gateway.nodes[0].count);
    fleet_advance(&fleet,350000);assert(fleet.gateway.nodes[0].count&&fw_sd_spool_count(&n->spool)==1&&!n->communication.delivered);
    fw_bridge_message_t m;assert(fw_fleet_gateway_peek(&fleet.gateway,&m)==FW_OK);
    fleet_advance(&fleet,450000);assert(fw_sd_spool_count(&n->spool)==1);
    assert(fleet_gateway_confirm(&fleet,m.epoch,m.token)==FW_OK);fleet_advance(&fleet,480000);
    assert(!fw_sd_spool_count(&n->spool)&&n->communication.delivered==1);
    puts("PASS SD -> virtual radio -> concentrator -> upstream PUBACK -> virtual PUBACK -> durable SD retirement; no early deletion");
}
int main(void){core();integrated();scaling();sd_ack_chain();return 0;}
