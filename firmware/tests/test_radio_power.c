#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "fleet.h"
#include "checkpoint.h"
static fleet_t f,g;
static void quiet(fleet_t *v,unsigned count) {
    fleet_init(v,count,42);
    for(unsigned i=0;i<count;i++){v->nodes[i].app.cfg.stream_samples=0;v->nodes[i].app.cfg.features_mode=0;}
}
static void send_packet(fleet_t *v,unsigned i) {
    static const uint8_t p[]={4,'t','x'};host_bind(&v->nodes[i]);assert(fw_send_bytes(p,sizeof p)==FW_OK);
}
static fw_node_command_t command(void) {
    fw_node_command_t c={0};c.sensor=(fw_control_cmd_t){1,4000,4000,4,250,4,1,1,1800000,10};
    c.sleep_time_s=1;c.sleep_window_size=1;c.time_client=1700000000;return c;
}
static void apply(fleet_t *v,fw_node_command_t *c) {
    host_node_t *n=&v->nodes[0];host_bind(n);
    assert(fw_config_service_apply(&n->services,&n->app,&n->acquisition,c,v->now)==FW_OK);
}
static unsigned events(const fleet_t *v,const char *name,unsigned actor) {
    unsigned count=0;for(unsigned i=0;i<v->trace_count;i++)count+=v->trace[i].actor==actor&&!strcmp(v->trace[i].event,name);return count;
}
static void radio_tests(void) {
    quiet(&f,1);f.medium.profile.cw_min=0;f.medium.profile.cw_max=0;
    send_packet(&f,0);uint64_t expected=125+f.medium.profile.difs_us+vm_airtime_us(&f.medium,3)+f.medium.profile.sifs_us+f.medium.profile.ack_us;
    fleet_advance(&f,expected-1);assert(!f.nodes[0].link.acknowledged&&f.nodes[0].delivered==1);
    fleet_advance(&f,expected);assert(f.nodes[0].link.acknowledged==1);
    assert(f.medium.busy_us==vm_airtime_us(&f.medium,3)+40);
    fleet_advance(&f,1000);assert(f.nodes[0].last_completion.status==FW_OK&&f.nodes[0].last_completion.attempts==1);
    puts("PASS analytical microsecond DIFS + airtime + SIFS + ACK; receiver delivery precedes completion");
    quiet(&f,1);f.ack_loss_per_mille=1000;send_packet(&f,0);fleet_advance(&f,10000);
    assert(f.nodes[0].delivered==1&&f.nodes[0].drops==1);
    assert(f.medium.actor[0].ack_losses==4&&f.medium.actor[0].duplicates==3);
    assert(f.nodes[0].last_completion.status==FW_E_IO&&f.nodes[0].last_completion.delivered);
    assert(f.nodes[0].last_completion.attempts==4&&f.nodes[0].completion_failures==1);
    puts("PASS lost ACK retries, receiver deduplication, terminal failure observable by MCU");
    quiet(&f,4);f.medium.profile.cw_min=0;f.medium.profile.cw_max=0;
    for(unsigned i=0;i<4;i++)send_packet(&f,i);
    fleet_advance(&f,10000);
    for(unsigned i=0;i<4;i++)assert(f.medium.actor[i].collisions==4&&f.nodes[i].drops==1&&!f.nodes[i].delivered);
    puts("PASS simultaneous four-node collision, retry bound, no index-priority winner");
    quiet(&f,4);quiet(&g,4);
    for(unsigned i=0;i<4;i++){send_packet(&f,i);send_packet(&g,i);}
    fleet_advance(&f,10000);fleet_advance(&g,10000);assert(!memcmp(&f,&g,sizeof f));
    for(unsigned i=0;i<4;i++)assert(f.nodes[i].delivered==1);
    puts("PASS deterministic seeded contention and four-node eventual delivery");
    quiet(&f,2);send_packet(&f,0);send_packet(&f,1);
    fleet_advance(&f,125);
    f.medium.actor[0].slots=0;f.medium.actor[1].slots=7;
    fleet_advance(&f,159);assert(f.medium.tx_mask==1);
    uint16_t frozen=f.medium.actor[1].slots;
    uint64_t end=f.medium.air_due_us;
    fleet_advance(&f,end);assert(f.medium.actor[1].slots==frozen);
    fleet_advance(&f,f.medium.air_due_us);assert(f.medium.actor[1].slots==frozen);
    assert(f.medium.actor[1].due_us==f.now+f.medium.profile.difs_us);
    puts("PASS busy-medium freezes remaining backoff slots and requires a new DIFS");
    quiet(&f,1);f.concentrator_manual=1;
    for(unsigned i=0;i<4;i++)send_packet(&f,0);
    host_bind(&f.nodes[0]);uint8_t x=4;assert(fw_send_bytes(&x,1)==FW_E_OVERFLOW);
    fleet_advance(&f,10000);assert(f.concentrator.count==4);
    send_packet(&f,0);fleet_advance(&f,20000);
    assert(f.medium.actor[0].receiver_busy==4&&f.nodes[0].drops==1);
    frame_t out;assert(radio_pop(&f.concentrator,&out)==FW_OK);
    send_packet(&f,0);fleet_advance(&f,30000);assert(f.nodes[0].delivered==5);
    puts("PASS TX admission overflow, bounded concentrator backpressure and recovery");
    quiet(&f,1);send_packet(&f,0);f.nodes[0].tx.frames[0].deadline_us=100;
    fleet_advance(&f,1000);assert(f.medium.actor[0].expired==1&&f.nodes[0].last_completion.status==FW_E_TIMEOUT);
    quiet(&f,1);fw_node_command_t c=command();c.sleep_time_s=0;
    assert(gateway_node_config(&f,0,&c)==FW_OK);assert(!f.nodes[0].rx.count&&!f.nodes[0].services.accepted);
    f.loss_per_mille=1000;fleet_advance(&f,10000);
    assert(f.downlink_drops==1&&!f.nodes[0].services.accepted);
    f.loss_per_mille=0;assert(gateway_node_config(&f,0,&c)==FW_OK);fleet_advance(&f,20000);
    assert(f.nodes[0].services.accepted==1&&f.downlink_delivered==1&&f.nodes[0].last_config_ack.len);
    assert(events(&f,"TX_START",f.count)>=5);
    assert(fleet_trace_csv(&f,"results/radio_bidirectional_trace.csv")==FW_OK);
    puts("PASS queue deadline and downlink PHY airtime/loss/config ACK; exported trace");
}
static void retained_test(void) {
    quiet(&f,1);fw_node_command_t c=command();apply(&f,&c);fleet_advance(&f,30000);
    assert(f.nodes[0].services.power.state==FW_POWER_SLEEP);
    uint8_t config[]={0x0a,9,'v','i','r','t','u','a','l','-','1',0x10,2,0x20,0x90,3,0x28,0xfa,1,0x80,1,1};
    uint64_t wake=f.nodes[0].wake_at_us;
    assert(gateway_protobuf_config(&f,0,config,sizeof config,1)==FW_OK);
    assert(f.retained_pending[0]&&!f.downlink.count&&!f.downlink_delivered);
    fleet_advance(&f,wake+30000);
    assert(f.nodes[0].app.cfg.config_version==2&&f.nodes[0].services.power.sleep_us==0);
    assert(fw_clock_epoch(&f.nodes[0].services.clock,f.now)>=1700000001);
    assert(f.downlink_delivered==1&&!f.retained_pending[0]);
    puts("PASS sleeping node receives broker-retained original protobuf after wake; retained time ignored");
}
static void power_tests(const char *path) {
    fw_node_command_t c=command();quiet(&f,2);host_node_t *n=&f.nodes[0];
    fw_timing_profile_t t=fw_timing_original_mqtt();assert(fw_power_set_timing(&n->services.power,&t)==FW_OK);
    assert(fleet_checkpoint_path(&f,0,path)==FW_OK);apply(&f,&c);
    fleet_advance(&f,200000);assert(n->services.power.state==FW_POWER_SETTLE);
    assert(events(&f,"RX_DELIVERY",0)==4); /* One data + three notices. */
    assert(n->services.power.notice_copies==3&&n->sensor.regs[0x7d]==0&&n->persist_writes==1);
    uint64_t sleep_at=n->sleep_at_us,wake_at=n->wake_at_us,commits=n->sensor.committed,other=f.nodes[1].sensor.committed;
    assert(wake_at-sleep_at==1000000&&sleep_at>=3000000);
    fleet_advance(&f,sleep_at-1);assert(n->services.power.state==FW_POWER_SETTLE&&n->sensor.committed==commits);
    fleet_advance(&f,sleep_at+125);assert(n->services.power.state==FW_POWER_SLEEP);
    assert(f.nodes[1].sensor.committed>other);
    fleet_advance(&f,wake_at+125);assert(n->services.power.state==FW_POWER_WAKE&&n->app.imu.configured);
    fleet_advance(&f,wake_at+4999999);assert(n->services.power.state==FW_POWER_WAKE);
    fleet_advance(&f,wake_at+5000250);assert(n->services.power.wakes==1&&n->app.cfg.acc_range_g==4&&n->app.cfg.gyr_range_dps==250);
    uint64_t sum=0;for(unsigned i=0;i<FW_POWER_STATES;i++)sum+=n->services.power.state_us[i];assert(sum==f.now);
    puts("PASS source timing: three spaced notices, 3 s settle, 1 s sleep, 5 s ready; sensor suspend and node isolation");
    fleet_init_at(&g,2,42,wake_at-10000);assert(fleet_resume_file(&g,0,path)==FW_OK);
    assert(g.nodes[0].services.power.state==FW_POWER_SLEEP);
    fleet_advance(&g,wake_at+5000250);assert(g.nodes[0].services.power.wakes==1);
    assert(g.nodes[0].app.cfg.config_version==1&&g.nodes[0].app.cfg.acc_range_g==4);
    assert(fw_clock_epoch(&g.nodes[0].services.clock,g.now)>=1700000009);
    puts("PASS fresh fleet restores serialized config, RTC clock, timing and sleep deadline from disk");
    uint8_t image[256];FILE *file=fopen(path,"rb");assert(file&&fread(image,1,256,file)==256);assert(!fclose(file));
    fw_checkpoint_t out,before;memset(&out,0x55,sizeof out);before=out;image[120]^=1;
    assert(fw_checkpoint_decode(&out,image,256)==FW_E_IO&&!memcmp(&before,&out,sizeof out));
    file=fopen(path,"wb");assert(file&&fwrite(image,1,256,file)==256);assert(!fclose(file));
    fleet_init_at(&g,1,42,wake_at-1000);assert(fleet_resume_file(&g,0,path)==FW_E_IO);
    assert(g.nodes[0].services.power.state==FW_POWER_FAULT&&!g.nodes[0].app.imu.configured);
    fleet_advance(&g,wake_at+10000);assert(!g.nodes[0].services.power.wakes);
    file=fopen(path,"wb");assert(file&&fwrite(image,1,128,file)==128);assert(!fclose(file));
    assert(fleet_resume_file(&g,0,path)==FW_E_IO);
    quiet(&g,1);apply(&g,&c);assert(fleet_checkpoint_path(&g,0,"/nonexistent-nebula-dir/state.bin")==FW_OK);
    fleet_advance(&g,30000);assert(g.nodes[0].services.power.state==FW_POWER_FAULT&&g.nodes[0].persist_errors==1);
    puts("PASS corruption/truncation rejected without output mutation; persistence I/O failure enters explicit FAULT");
    quiet(&g,1);apply(&g,&c);g.nodes[0].sleep_at_us=0;g.nodes[0].wake_at_us=1000000;
    assert(fleet_checkpoint_path(&g,0,path)==FW_OK);assert(host_checkpoint_save(&g.nodes[0])==FW_OK);
    file=fopen(path,"rb");assert(file&&fread(image,1,256,file)==256);assert(!fclose(file));
    char tmp[180];snprintf(tmp,sizeof tmp,"%s.tmp.%ld",path,(long)getpid());
    file=fopen(tmp,"wb");assert(file&&!fclose(file));
    assert(host_checkpoint_save(&g.nodes[0])==FW_E_IO);
    uint8_t preserved[256];file=fopen(path,"rb");assert(file&&fread(preserved,1,256,file)==256);assert(!fclose(file));
    assert(!memcmp(image,preserved,256));assert(!unlink(tmp));
    puts("PASS pre-rename write failure preserves previous durable checkpoint");
    g.nodes[0].services.saved.sensor.acc_range_g=8;
    assert(host_checkpoint_save(&g.nodes[0])==FW_E_IO);
    puts("PASS corrupted retained-command CRC rejected before writing a new checkpoint");
    quiet(&f,1);c.sleep_time_s=0;assert(fw_power_set_timing(&f.nodes[0].services.power,&t)==FW_OK);
    assert(gateway_node_config(&f,0,&c)==FW_OK);fleet_advance(&f,200000);
    assert(events(&f,"RX_DELIVERY",0)>=3&&f.nodes[0].config_ready_us);
    uint64_t ready=f.nodes[0].config_ready_us,reads=f.nodes[0].sensor.reads;
    fleet_advance(&f,ready-1);assert(f.nodes[0].sensor.reads==reads&&f.nodes[0].link.state==FW_RADIO_DISCONNECTED);
    fleet_advance(&f,ready+10000);assert(f.nodes[0].sensor.reads>reads);
    assert(gateway_node_config(&f,0,&c)==FW_OK);fleet_advance(&f,ready+250000);
    assert(f.nodes[0].services.duplicates==1&&!f.nodes[0].config_restart_pending&&!f.nodes[0].config_ready_us);
    puts("PASS repeated ConfigAck, 4 s drain + 5 s ready gate; duplicate config does not restart transport");
}
int main(void) {
    char path[128];snprintf(path,sizeof path,"/tmp/nebula-radio-power-%ld.bin",(long)getpid());
    radio_tests();retained_test();power_tests(path);assert(!unlink(path));return 0;
}
