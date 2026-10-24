#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fleet.h"
#include "mcu_controller.h"
#include "checkpoint.h"
static fleet_t f;
static uint8_t image[64*512],saved[490],received[490];
static void setup(uint32_t sectors,fw_comm_mode_t mode,uint32_t interval_ms,uint32_t window_ms) {
    fleet_init(&f,2,519);for(unsigned i=0;i<2;i++)f.nodes[i].app.cfg.stream_samples=0;
    assert(fleet_enable_network(&f,1)==FW_OK);fleet_advance(&f,50000);
    memset(image,0xff,sizeof image);
    assert(fleet_sd_attach(&f,0,image,sectors,0)==FW_OK);
    assert(fleet_sd_spool_enable(&f,0,1)==FW_OK);
    fw_proto_config_t c={0};strcpy(c.id_device,"virtual-1");
    c.config_version=1;c.acc_sampling=1600;c.gyro_sensibility=500;c.send_interval_s=1;
    c.has_policy=1;c.policy_version=2;c.policy.telemetry=FW_TELEMETRY_RAW;
    c.policy.communication=mode;c.policy.upload_interval_ms=interval_ms;c.policy.upload_window_ms=window_ms;
    uint8_t wire[FW_PROTOBUF_MAX];size_t n=0;
    assert(fw_proto_config_encode(&c,wire,sizeof wire,&n)==FW_OK);
    assert(gateway_protobuf_config(&f,0,wire,n,0)==FW_OK);fleet_advance(&f,100000);
    assert(f.nodes[0].app.cfg.config_version==1&&f.nodes[0].communication_armed);
}
static void trace(FILE *file,const char *event) {
    host_node_t *n=&f.nodes[0];
    fprintf(file,"%s,%llu,%u,%u,%d,%u,%llu\n",event,(unsigned long long)f.now,n->app.sample_seq,
        fw_sd_spool_count(&n->spool),host_radio_requested(n),n->communication.delivered,
        (unsigned long long)n->mqtt.pubacks);
}
static void scheduled_upload(void) {
    setup(32,FW_COMM_STORE_FORWARD,200,100);
    FILE *file=fopen("results/store_forward_cycle.csv","w");assert(file);
    fputs("event,virtual_us,acquired_samples,sd_pending,radio_requested_on,sd_retired_after_puback,mqtt_pubacks\n",file);
    trace(file,"CAPTURE_RADIO_OFF");
    host_node_t *n=&f.nodes[0];assert(!host_radio_requested(n)&&n->wifi.state==WIFI_OFF);
    assert(n->link.state==FW_RADIO_SLEEP&&n->services.power.state==FW_POWER_ACTIVE);
    assert(fw_sd_spool_count(&n->spool)==1);
    size_t size=0;assert(fw_sd_spool_peek(&n->spool,saved,sizeof saved,&size)==FW_OK);
    uint32_t reads=n->app.sample_seq;uint64_t bytes=n->sd_card.bytes;
    fleet_advance(&f,200000);
    assert(n->app.sample_seq>reads&&n->sd_card.bytes==bytes);
    assert(n->communication.delivered==0&&!host_radio_requested(n));
    trace(file,"CAPTURE_CONTINUES");
    fleet_advance(&f,n->communication.next_us+125);
    assert(host_radio_requested(n)&&n->communication.phase==FW_COMM_UPLOAD);
    trace(file,"SCHEDULED_RADIO_ON");
    fleet_advance(&f,450000);
    trace(file,"DELIVERED_AND_RADIO_OFF");assert(!fclose(file));
    if(n->communication.delivered!=1)fprintf(stderr,"delivery=%u queue=%u phase=%u wifi=%u mqtt=%u pending=%u timeouts=%u\n",n->communication.delivered,fw_sd_spool_count(&n->spool),n->communication.phase,n->wifi.state,n->mqtt.state,n->spool_inflight,n->communication.timeouts);
    assert(n->communication.delivered==1&&fw_sd_spool_count(&n->spool)==0);
    assert(n->last_sample.len==size&&!memcmp(saved,n->last_sample.data,size));
    assert(!host_radio_requested(n)&&n->link.state==FW_RADIO_SLEEP);
    assert(f.nodes[1].app.cfg.policy.communication==FW_COMM_LIVE&&f.nodes[1].wifi.state==WIFI_CONNECTED);
    puts("PASS protobuf scheduled capture with radio OFF: sensor/DSP MCU remains active, SD bytes replay unchanged, PUBACK retires record and peer remains independent");
}
static void lost_ack_and_outage(void) {
    setup(32,FW_COMM_STORE_FORWARD,200,80);host_node_t *n=&f.nodes[0];
    f.puback_loss_per_mille=1000;fleet_advance(&f,450000);
    assert(!n->communication.delivered&&fw_sd_spool_count(&n->spool)==1&&n->communication.timeouts);
    assert(n->mqtt.broker_receipts>=2); /* Config ACK plus unacknowledged data. */
    f.puback_loss_per_mille=0;fleet_advance(&f,800000);
    assert(n->communication.delivered==1&&fw_sd_spool_count(&n->spool)==0);
    setup(32,FW_COMM_STORE_FORWARD,200,80);n=&f.nodes[0];f.broker_online=0;
    fleet_advance(&f,450000);assert(fw_sd_spool_count(&n->spool)==1&&n->communication.timeouts);
    f.broker_online=1;fleet_advance(&f,1000000);assert(n->communication.delivered>=1);
    puts("PASS broker outage and lost PUBACK preserve records; bounded upload window closes radio and later retry succeeds (at-least-once)");
}
static void failed_retirement(void) {
    setup(32,FW_COMM_STORE_FORWARD,200,100);host_node_t *n=&f.nodes[0];
    while(!n->spool_inflight&&f.now<350000)fleet_advance(&f,f.now+125);
    assert(n->spool_inflight);n->sd_card.write_protected=1;
    fleet_advance(&f,450000);
    assert(!n->spool.mounted&&!n->communication.delivered&&n->spool_errors);
    assert(!host_radio_requested(n));
    n->sd_card.write_protected=0;
    assert(fw_sd_spool_mount(&n->spool,&n->sd,32,n->app.cfg.node_id)==FW_OK);
    assert(fw_sd_spool_count(&n->spool)==1);
    fleet_advance(&f,900000);assert(n->communication.delivered==1&&!fw_sd_spool_count(&n->spool));
    puts("PASS PUBACK plus failed SD retirement preserves recoverable metadata; radio closes, remount/retry completes without false deletion");
}
static void full_and_local_only(void) {
    setup(4,FW_COMM_SD_ONLY,0,0);host_node_t *n=&f.nodes[0];
    n->app.cfg.send_interval_ms=0;fleet_advance(&f,150000);
    assert(fw_sd_spool_count(&n->spool)==2&&n->spool_blocked_ticks);
    assert(!host_radio_requested(n)&&!n->communication.delivered);
    uint32_t sample=n->app.sample_seq;uint64_t writes=n->sd_card.writes;
    fleet_advance(&f,250000);assert(sample==n->app.sample_seq&&writes==n->sd_card.writes);
    fw_mcu_policy_t invalid=n->app.cfg.policy;invalid.operation=FW_RUN_DUTY_CYCLED;
    fw_config_t c=n->app.cfg;c.policy=invalid;assert(fw_mcu_policy_validate(&c)==FW_E_ARG);
    c.policy.operation=FW_RUN_CONTINUOUS;c.storage_ready=0;assert(fw_mcu_policy_validate(&c)==FW_E_UNAVAILABLE);
    puts("PASS SD-only policy, full-card backpressure pauses capture without overwrite, unavailable media and incompatible policy rejection");
}
static void persistent_fifo(void) {
    setup(8,FW_COMM_SD_ONLY,0,0);host_node_t *n=&f.nodes[0];
    size_t size=0;assert(fw_sd_spool_peek(&n->spool,saved,sizeof saved,&size)==FW_OK);
    uint32_t head=n->spool.head,tail=n->spool.tail;
    sd_spi_model_power(&n->sd_card,0);sd_spi_model_power(&n->sd_card,1);
    assert(fw_sd_spi_init(&n->sd,&n->sd.bus)==FW_OK);
    memset(&n->spool,0,sizeof n->spool);
    assert(fw_sd_spool_mount(&n->spool,&n->sd,8,n->app.cfg.node_id)==FW_OK);
    assert(n->spool.head==head&&n->spool.tail==tail);
    size_t loaded=0;assert(fw_sd_spool_peek(&n->spool,received,sizeof received,&loaded)==FW_OK);
    assert(loaded==size&&!memcmp(saved,received,size));
    assert(fw_sd_spool_retire(&n->spool)==FW_OK);
    for(unsigned i=0;i<20;i++) {
        uint8_t packet[]={2,(uint8_t)i};assert(fw_sd_spool_append(&n->spool,i,packet,sizeof packet)==FW_OK);
        assert(fw_sd_spool_peek(&n->spool,received,sizeof received,&loaded)==FW_OK&&received[1]==i);
        assert(fw_sd_spool_retire(&n->spool)==FW_OK);
    }
    assert(!fw_sd_spool_count(&n->spool));
    n->sd_card.write_protected=1;
    assert(fw_sd_spool_append(&n->spool,99,(const uint8_t[]){2,1},2)==FW_E_IO&&!n->spool.mounted);
    n->sd_card.write_protected=0;
    assert(fw_sd_spool_mount(&n->spool,&n->sd,8,n->app.cfg.node_id)==FW_OK&&!fw_sd_spool_count(&n->spool));
    /* Persistent policy extension has enough room inside the existing CRC. */
    fw_checkpoint_t checkpoint={0},decoded;
    checkpoint.node_id=n->app.cfg.node_id;strcpy(checkpoint.device_id,"virtual-1");
    checkpoint.command=n->services.saved;checkpoint.timing=n->services.power.timing;
    checkpoint.policy=n->app.cfg.policy;checkpoint.policy.communication=FW_COMM_STORE_FORWARD;
    checkpoint.policy.upload_interval_ms=200;checkpoint.policy.upload_window_ms=100;
    uint8_t bytes[FW_CHECKPOINT_SIZE];
    assert(fw_checkpoint_encode(&checkpoint,bytes)==FW_OK);
    assert(fw_checkpoint_decode(&decoded,bytes,sizeof bytes)==FW_OK&&decoded.policy.upload_interval_ms==200);
    assert(decoded.policy.communication==FW_COMM_STORE_FORWARD);
    fw_sd_spool_t other={0};assert(fw_sd_spool_mount(&other,&n->sd,8,999)==FW_E_INIT);
    puts("PASS persistent SD FIFO after driver/RAM reset, CRC metadata, ring reuse and node identity binding");
}
static int gateway_roundtrip(const char *input,const char *output) {
    fleet_init(&f,1,177);f.nodes[0].app.cfg.stream_samples=0;
    assert(fleet_enable_network(&f,1)==FW_OK);fleet_advance(&f,50000);
    memset(image,0xff,sizeof image);assert(fleet_sd_attach(&f,0,image,64,0)==FW_OK);
    assert(fleet_sd_spool_enable(&f,0,1)==FW_OK);
    uint8_t bytes[513];FILE *file=fopen(input,"rb");if(!file)return 2;
    size_t n=fread(bytes,1,sizeof bytes,file);fclose(file);
    assert(gateway_protobuf_config(&f,0,bytes,n,0)==FW_OK);fleet_advance(&f,100000);
    frame_t *ack=&f.nodes[0].last_config_ack;if(!ack->len)return 3;
    file=fopen(output,"wb");if(!file)return 4;
    int valid=fwrite(ack->data,1,ack->len,file)==ack->len;
    if(fclose(file))valid=0;
    return valid?0:5;
}
int main(int argc,char **argv) {
    if(argc==3)return gateway_roundtrip(argv[1],argv[2]);
    assert(argc==1);scheduled_upload();lost_ack_and_outage();failed_retirement();full_and_local_only();persistent_fifo();return 0;
}
