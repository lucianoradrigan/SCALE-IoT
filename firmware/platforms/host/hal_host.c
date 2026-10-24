#include <string.h>
#include "fleet.h"
static host_node_t *bound;
void host_bind(host_node_t *n) {bound=n;}
uint64_t fw_time64_us(void) {return bound->now;}
uint32_t fw_time_us(void) {return (uint32_t)bound->now;}
uint32_t fw_cpu_cycles(void) {return (uint32_t)bound->cpu_ops++;}
static fw_status_t transfer(uint8_t addr,size_t n,int read) {
    if(n==0||n>16)return FW_E_ARG;
    if(bound->services.power.state==FW_POWER_SLEEP)return FW_E_UNAVAILABLE;
    bound->cpu_ops+=10; /* Synthetic operation proxy, NOT RV32 instructions. */
    if(bound->fault!=FW_OK) {
        fw_status_t st=bound->fault;bound->fault=FW_OK;
        if(st==FW_E_TIMEOUT) {bound->timeouts++;bound->bus_us+=1000;}
        else bound->nacks++;
        return st;
    }
    if(addr!=0x68) {bound->nacks++;return FW_E_IO;}
    bound->bus_bytes+=n+(read?3:2);
    bound->bus_us+=(9*(n+(read?3:2))*5+1)/2; /* 400 kHz budget only. */
    return FW_OK;
}
fw_status_t fw_i2c_read(uint8_t addr,uint8_t reg,uint8_t *p,size_t n) {
    if(!p)return FW_E_ARG;
    fw_status_t st=transfer(addr,n,1);
    if(st==FW_OK)st=sensor_read(&bound->sensor,reg,p,n);
    if(st==FW_OK&&reg==0x0c&&n==12){memcpy(bound->last_sensor_bytes,p,12);bound->last_sensor_id=bound->sensor.last_read_id;}
    return st;
}
fw_status_t fw_i2c_write(uint8_t addr,uint8_t reg,const uint8_t *p,size_t n) {
    if(!p)return FW_E_ARG;
    fw_status_t st=transfer(addr,n,0);
    return st==FW_OK?sensor_write(&bound->sensor,reg,p,n):st;
}
fw_status_t fw_send_bytes(const uint8_t *p,size_t n) {
    if(!p||!n||n>FW_RADIO_MTU)return FW_E_ARG;
    if(bound->network_enabled&&p[0]!=2&&p[0]!=0x0a&&p[0]!=4&&p[0]!=7) {
        fw_status_t diagnostic=radio_push(&bound->diagnostics,p,n,bound->now);
        if(diagnostic==FW_OK)bound->diagnostic_frames++;
        if(diagnostic==FW_E_OVERFLOW)bound->diagnostic_overflows++;
        return diagnostic; /* Local DSP diagnostics are not original MQTT Data_2. */
    }
    if((p[0]==2||p[0]==7)&&bound->spool_enabled&&
       (bound->app.cfg.policy.communication!=FW_COMM_LIVE||fw_sd_spool_count(&bound->spool)||bound->spool_inflight)) {
        fw_status_t stored=fw_sd_spool_append(&bound->spool,bound->now,p,n);
        if(stored!=FW_OK)bound->spool_errors++;
        return stored; /* Durable SD admission, not network acknowledgement. */
    }
    if(bound->link.state==FW_RADIO_DISCONNECTED) {
        if((p[0]==2||p[0]==0xa5)&&bound->services.power.timing.send_count==FW_COUNT_SEND_ADMISSION)
            {if(bound->app.cfg.policy.telemetry==FW_TELEMETRY_LEGACY)fw_power_sent(&bound->services.power,bound->now);}
        return FW_E_IO;
    }
    if(bound->services.power.state>=FW_POWER_SLEEP)return FW_E_IO;
    fw_payload_kind_t kind=p[0]==2?FW_PAYLOAD_DATA2_PROTOBUF:p[0]==0x0a?FW_PAYLOAD_ACK_PROTOBUF:p[0]==7?FW_PAYLOAD_INFER_PROTOBUF:FW_PAYLOAD_INTERNAL;
    fw_status_t st=bound->network_enabled?
        mqtt_session_publish(&bound->mqtt,p,n,kind,bound->now):radio_push(&bound->tx,p,n,bound->now);
    if(st==FW_OK) {
        frame_queue_t *q=bound->network_enabled?&bound->mqtt.outbox:&bound->tx;
        frame_t *frame=&q->frames[(q->head+q->count-1)%HOST_QUEUE];
        if(n&&p[0]==2){
            frame->kind=FW_PAYLOAD_DATA2_PROTOBUF;
            memcpy(bound->published_sensor_bytes,bound->last_sensor_bytes,12);
            bound->published_physical=bound->sensor.committed_physical;
        }
        else if(n&&p[0]==0x0a)frame->kind=FW_PAYLOAD_ACK_PROTOBUF;
        else if(n&&p[0]==7)frame->kind=FW_PAYLOAD_INFER_PROTOBUF;
        frame->packet_id=++bound->next_packet_id;frame->deadline_us=bound->now+1000000u;
        frame->config_version=bound->app.cfg.config_version;
        frame->acc_range_g=bound->app.cfg.acc_range_g;
        frame->gyr_range_dps=bound->app.cfg.gyr_range_dps;
    }
    if(st==FW_E_OVERFLOW)bound->queue_full++;
    if(n&&((p[0]==2)||(p[0]==0xa5))&&bound->services.power.timing.send_count==FW_COUNT_SEND_ADMISSION)
        {if(bound->app.cfg.policy.telemetry==FW_TELEMETRY_LEGACY)fw_power_sent(&bound->services.power,bound->now);}
    return st; /* Accepted into FIFO, NOT delivered or MQTT ACKed. */
}
