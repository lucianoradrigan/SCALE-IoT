#include <string.h>
#include "fleet.h"
#include "mcu_controller.h"
/* P0 control payload: 10 little-endian u32 words, never a C struct on wire. */
static void put32(uint8_t *p,uint32_t v) {for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
fw_status_t gateway_config(fleet_t *f,unsigned node,const fw_control_cmd_t *c) {
    if(node>=f->count||!c)return FW_E_ARG;
    uint32_t words[]={c->version,c->acc_odr_x10,c->gyr_odr_x10,c->acc_range_g,
        c->gyr_range_dps,c->acc_avg,c->stream_samples,c->features_mode,c->rpm_milli,c->send_interval_ms};
    uint8_t b[42];for(unsigned i=0;i<10;i++)put32(b+4*i,words[i]);
    uint16_t crc=fw_crc16(b,40);b[40]=(uint8_t)crc;b[41]=(uint8_t)(crc>>8);
    return gateway_enqueue(f,node,b,sizeof b,FW_PAYLOAD_INTERNAL,0);
}
fw_status_t gateway_node_config(fleet_t *f,unsigned node,const fw_node_command_t *c) {
    if(!f||node>=f->count)return FW_E_ARG;
    uint8_t b[FW_NODE_COMMAND_SIZE];fw_status_t st=fw_node_command_encode(c,b);
    return st==FW_OK?gateway_enqueue(f,node,b,sizeof b,FW_PAYLOAD_INTERNAL,0):st;
}
fw_status_t gateway_protobuf_config(fleet_t *f,unsigned node,const uint8_t *bytes,size_t len,int retained) {
    if(!f||node>=f->count||(retained!=0&&retained!=1))return FW_E_ARG;
    return gateway_enqueue(f,node,bytes,len,FW_PAYLOAD_CONFIG_PROTOBUF,retained);
}
static void control_poll(host_node_t *n) {
    if(n->ack_pending) {
        if(n->now<n->ack_due_us)return;
        if(fw_send_bytes(n->pending_ack,n->pending_ack_len)==FW_OK) {
            n->ack_copies++;
            n->ack_due_us=n->now+n->services.power.timing.control_spacing_us;
            if(n->ack_copies>=n->services.power.timing.control_repeats){n->ack_pending=0;n->ack_copies=0;}
        }
        return;
    }
    if(n->now<n->ack_due_us)return;
    uint32_t accepted_before=n->services.accepted;
    frame_t frame;if(radio_pop(&n->rx,&frame)!=FW_OK)return;
    n->link.rx_commands++;
    if(frame.kind==FW_PAYLOAD_CONFIG_PROTOBUF) {
        n->config_sync_until_us=0;
        size_t len=0;
        (void)fw_config_service_protobuf(&n->services,&n->app,&n->acquisition,
            frame.data,frame.len,frame.retained,n->now,n->pending_ack,sizeof n->pending_ack,&len);
        n->pending_ack_len=len;n->ack_pending=len!=0;
        if(n->services.accepted!=accepted_before&&n->services.power.timing.ack_drain_us)n->config_restart_pending=1;
        return;
    }
    fw_status_t st=FW_E_ARG;uint32_t w[10]={0};
    if(frame.len==FW_NODE_COMMAND_SIZE) {
        fw_node_command_t c;
        st=fw_node_command_decode(&c,frame.data,frame.len);
        if(st==FW_OK){w[0]=c.sensor.version;st=fw_config_service_apply(&n->services,&n->app,&n->acquisition,&c,n->now);}
    } else if(frame.len==42&&fw_crc16(frame.data,40)==(uint16_t)(frame.data[40]|frame.data[41]<<8)) {
        for(unsigned i=0;i<10;i++)w[i]=get32(frame.data+4*i);
        if(w[1]<=65535&&w[2]<=65535&&w[3]<=65535&&w[4]<=65535&&w[5]<=255&&w[6]<=1&&w[7]<=2) {
            fw_control_cmd_t c={w[0],(uint16_t)w[1],(uint16_t)w[2],(uint16_t)w[3],(uint16_t)w[4],
                (uint8_t)w[5],(uint8_t)w[6],(uint8_t)w[7],w[8],w[9]};
            fw_node_command_t command={0};
            command.sensor=c;
            command.sleep_time_s=(uint32_t)(n->services.power.sleep_us/1000000u);
            command.sleep_window_size=n->services.power.window_size;
            st=fw_config_service_apply(&n->services,&n->app,&n->acquisition,&command,n->now);
        }
    }
    if(n->services.accepted!=accepted_before&&n->services.power.timing.ack_drain_us)n->config_restart_pending=1;
    if(n->app.cfg.wire_format==FW_WIRE_PROTOBUF) {
        size_t length=0;
        if(fw_proto_config_ack(n->app.cfg.device_id,w[0],st==FW_OK,
            fw_clock_epoch(&n->services.clock,n->now),n->pending_ack,sizeof n->pending_ack,&length)==FW_OK) {
            n->pending_ack_len=length;n->ack_pending=1;
        }
        return;
    }
    memset(n->pending_ack,0,18);n->pending_ack[0]=0xac;n->pending_ack[1]=1;
    put32(n->pending_ack+2,w[0]);put32(n->pending_ack+6,(uint32_t)(int32_t)st);
    put32(n->pending_ack+10,n->app.cfg.config_version);
    uint16_t crc=fw_crc16(n->pending_ack,16);n->pending_ack[16]=(uint8_t)crc;n->pending_ack[17]=(uint8_t)(crc>>8);
    n->pending_ack_len=18;n->ack_pending=1;
}
void host_tick(host_node_t *n) {
    host_bind(n);fw_power_t *power=&n->services.power;
    fw_mcu_controller_poll(&n->app,power,n->now);
    fw_power_account(power,n->now);
    fw_radio_completion_t completion;
    while(fw_radio_completion_pop(&n->completions,&completion)==FW_OK) {
        n->last_completion=completion;n->completion_count++;
        n->completion_failures+=completion.status!=FW_OK;
    }
    if(n->now<n->sleep_until)return;
    if(power->state==FW_POWER_FAULT)return;
    if(power->state==FW_POWER_SETTLE) {
        if(n->now<n->sleep_at_us)return;
        fw_power_transition(power,FW_POWER_SLEEP,n->now);
        fw_radio_state(&n->link,FW_RADIO_SLEEP,n->now);
    }
    if(power->state==FW_POWER_SLEEP) {
        if(n->now<n->wake_at_us)return;
        if(n->checkpoint_path[0]&&host_checkpoint_load(n,n->checkpoint_path)!=FW_OK) {
            fw_power_transition(power,FW_POWER_FAULT,n->now);
            fw_radio_state(&n->link,FW_RADIO_DISCONNECTED,n->now);return;
        }
        fw_power_transition(power,FW_POWER_WAKE,n->now);
        fw_radio_state(&n->link,FW_RADIO_WAKE,n->now);
        power->deadline_us=n->now+power->timing.wake_us;n->wake_restored=0;
    }
    if(power->state==FW_POWER_WAKE) {
        if(!n->wake_restored) {
            fw_status_t st=fw_config_restore(&n->services,&n->app,&n->acquisition,n->now);
            if(st!=FW_OK) {
                if(st!=FW_NO_DATA&&++n->wake_failures>=8) {
                    n->persistence_error=st;fw_power_transition(power,FW_POWER_FAULT,n->now);
                    fw_radio_state(&n->link,FW_RADIO_DISCONNECTED,n->now);
                }
                return;
            }
            /* Optional SD failure is observable but does not stop sensing,
             * matching the source's continue-without-local-storage policy. */
            (void)host_sd_wake(n);
            n->wake_failures=0;n->wake_restored=1;
        }
        if(n->now<power->deadline_us)return;
        power->wakes++;power->attempts=0;power->notice_sent=0;
        fw_power_transition(power,FW_POWER_ACTIVE,n->now);fw_radio_state(&n->link,FW_RADIO_IDLE,n->now);
        fw_acquisition_reset(&n->acquisition,n->now+n->acquisition.period_us);
    }
    if(power->state==FW_POWER_DRAIN) {
        static const uint8_t notice[]={4,'d','s'};
        /* Never invalidate the medium's in-flight queue descriptor. Drain
         * accepted data before appending each repeated control notice. */
        if(!n->tx.count&&(!n->network_enabled||!n->mqtt.outbox.count)&&n->now>=power->notice_due_us&&power->notice_copies<power->timing.control_repeats) {
            if(fw_send_bytes(notice,sizeof notice)==FW_OK) {
                power->notice_copies++;power->notice_sent=1;
                power->notice_due_us=n->now+power->timing.control_spacing_us;
            }
        }
        return;
    }
    if(n->config_restart_pending&&!n->ack_pending&&n->now>=n->ack_due_us) {
        n->config_restart_pending=0;
        n->config_close_us=n->now+power->timing.ack_drain_us;
        n->config_ready_us=n->config_close_us+power->timing.wake_us;
    }
    if(n->config_ready_us) {
        if(n->now>=n->config_close_us&&n->link.state!=FW_RADIO_TX&&n->link.state!=FW_RADIO_WAIT_ACK)
            fw_radio_state(&n->link,FW_RADIO_DISCONNECTED,n->now);
        if(n->now<n->config_ready_us)return;
        n->config_ready_us=0;fw_radio_state(&n->link,FW_RADIO_IDLE,n->now);
        n->app.window_fill=0;fw_acquisition_reset(&n->acquisition,n->now+n->acquisition.period_us);
    }
    if(host_radio_requested(n)) {
        control_poll(n);
        int continuous_storage=n->app.cfg.policy.communication!=FW_COMM_LIVE&&
            n->app.cfg.policy.operation==FW_RUN_CONTINUOUS;
        if(n->config_restart_pending)return;
        /* Retained duplicate ACK and subscription synchronization must not
         * interrupt offline acquisition/DSP. Deep-sleep/live profiles retain
         * their control-before-producer gate. Fresh config still resets work. */
        if(!continuous_storage&&(n->ack_pending||n->now<n->config_sync_until_us))return;
    }
    if(!host_spool_can_capture(n))return;
    if(!n->app.imu.configured) {
        if(fw_sensor_recover(&n->services,&n->app,n->now)!=FW_OK)return;
        fw_acquisition_reset(&n->acquisition,n->now+n->acquisition.period_us);
    }
    (void)fw_mcu_tick(&n->app,power,&n->acquisition,n->now,n->sensor.acc_id,n->sensor.acc_commit_us);
}
