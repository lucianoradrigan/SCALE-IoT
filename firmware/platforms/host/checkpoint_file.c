#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "fleet.h"
#include "checkpoint.h"
static fw_status_t atomic_write(const char *path,const uint8_t *b) {
    char tmp[560];int size=snprintf(tmp,sizeof tmp,"%s.tmp.%ld",path,(long)getpid());
    if(size<0||(size_t)size>=sizeof tmp)return FW_E_ARG;
    int fd=open(tmp,O_WRONLY|O_CREAT|O_EXCL,0600);if(fd<0)return FW_E_IO;
    size_t done=0;int ok=1;
    while(done<256){ssize_t n=write(fd,b+done,256-done);if(n<0&&errno==EINTR)continue;if(n<=0){ok=0;break;}done+=(size_t)n;}
    if(ok&&fsync(fd))ok=0;
    if(close(fd))ok=0;
    if(ok&&rename(tmp,path))ok=0;
    if(!ok){(void)unlink(tmp);return FW_E_IO;}
    char parent[512];strcpy(parent,path);char *slash=strrchr(parent,'/');
    if(slash){if(slash==parent)slash[1]=0;else *slash=0;}else strcpy(parent,".");
    fd=open(parent,O_RDONLY);if(fd<0)return FW_E_IO;
    ok=fsync(fd)==0;if(close(fd))ok=0;
    return ok?FW_OK:FW_E_IO;
}
fw_status_t fleet_checkpoint_path(fleet_t *f,unsigned i,const char *path) {
    if(!f||i>=f->count||!path||strlen(path)>=sizeof f->nodes[i].checkpoint_path)return FW_E_ARG;
    strcpy(f->nodes[i].checkpoint_path,path);return FW_OK;
}
fw_status_t host_checkpoint_save(host_node_t *n) {
    fw_checkpoint_t c={0};c.node_id=n->app.cfg.node_id;c.wire_format=n->app.cfg.wire_format;
    memcpy(c.device_id,n->app.cfg.device_id,64);c.saved_at_us=n->now;
    c.sleep_at_us=n->sleep_at_us;c.wake_at_us=n->wake_at_us;c.clock=n->services.clock;
    c.command=n->services.saved;c.timing=n->services.power.timing;c.policy=n->app.cfg.policy;
    if(c.policy.telemetry!=FW_TELEMETRY_LEGACY) {
        c.command.sleep_time_s=(uint32_t)(n->services.power.sleep_us/1000000u);
        c.command.sleep_window_size=c.policy.cycles_per_wake;
    }
    uint8_t command[FW_NODE_COMMAND_SIZE];
    (void)fw_node_command_encode(&n->services.saved,command);
    fw_status_t st=FW_E_INIT;
    if(n->services.saved_valid) {
        st=n->services.saved_crc==fw_crc16(command,sizeof command)?
            fw_checkpoint_encode(&c,n->checkpoint):FW_E_IO;
    }
    if(st==FW_OK&&n->checkpoint_path[0])st=atomic_write(n->checkpoint_path,n->checkpoint);
    n->persistence_error=st;
    if(st!=FW_OK){n->persist_errors++;return st;}
    n->checkpoint_valid=1;n->persist_writes++;return FW_OK;
}
fw_status_t host_checkpoint_load(host_node_t *n,const char *path) {
    uint8_t b[257];size_t len=0;FILE *file=fopen(path,"rb");
    if(file){len=fread(b,1,sizeof b,file);int bad=ferror(file);if(fclose(file)||bad)len=0;}
    fw_checkpoint_t c;fw_status_t st=fw_checkpoint_decode(&c,b,len);
    if(st==FW_OK&&c.saved_at_us>n->now)st=FW_E_ARG;
    if(st==FW_OK&&(c.node_id!=n->app.cfg.node_id||strcmp(c.device_id,n->app.cfg.device_id)))st=FW_E_ID;
    if(st!=FW_OK){n->persistence_error=st;n->persist_errors++;return st;}
    n->services.saved=c.command;n->services.saved_valid=1;
    uint8_t command[66];(void)fw_node_command_encode(&c.command,command);
    n->services.saved_crc=fw_crc16(command,66);n->services.clock=c.clock;
    n->services.power.timing=c.timing;n->services.power.sleep_us=(uint64_t)c.command.sleep_time_s*1000000;
    n->services.power.window_size=c.command.sleep_window_size?c.command.sleep_window_size:1;
    n->app.cfg.policy=c.policy;
    n->app.cfg.wire_format=c.wire_format;n->sleep_at_us=c.sleep_at_us;n->wake_at_us=c.wake_at_us;
    memcpy(n->checkpoint,b,256);n->checkpoint_valid=1;n->persistence_error=FW_OK;return FW_OK;
}
void fleet_init_at(fleet_t *f,unsigned count,uint32_t seed,uint64_t rtc_us) {
    fleet_init(f,count,seed);
    for(unsigned i=0;i<count;i++) {
        host_node_t *n=&f->nodes[i];host_bind(n);uint8_t off=0;(void)fw_i2c_write(0x68,0x7d,&off,1);
        n->app.imu.configured=0;sensor_advance(&n->sensor,rtc_us);n->now=rtc_us;
        n->services.power.last_us=rtc_us;n->services.power.state=FW_POWER_SLEEP;
        n->wake_at_us=UINT64_MAX;n->link.last_us=rtc_us;n->link.state=FW_RADIO_SLEEP;
    }
    f->now=rtc_us;f->next_cpu_us=(rtc_us/125+1)*125;f->medium.last_us=rtc_us;
}
fw_status_t fleet_resume_file(fleet_t *f,unsigned i,const char *path) {
    if(!f||i>=f->count||!path||strlen(path)>=sizeof f->nodes[i].checkpoint_path)return FW_E_ARG;
    host_node_t *n=&f->nodes[i];
    if(n->tx.count||(f->medium.tx_mask&(UINT64_C(1)<<i)))return FW_E_ARG;
    fw_status_t st=host_checkpoint_load(n,path);
    if(st!=FW_OK){fw_power_transition(&n->services.power,FW_POWER_FAULT,n->now);return st;}
    strcpy(n->checkpoint_path,path);
    fw_power_transition(&n->services.power,n->now<n->sleep_at_us?FW_POWER_SETTLE:FW_POWER_SLEEP,n->now);
    fw_radio_state(&n->link,n->now<n->sleep_at_us?FW_RADIO_DISCONNECTED:FW_RADIO_SLEEP,n->now);
    return FW_OK;
}
