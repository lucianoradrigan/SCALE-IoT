#include <string.h>
#include "fleet.h"
fw_status_t fleet_sd_spool_enable(fleet_t *f,unsigned i,int format) {
    if(!f||i>=f->count||(format!=0&&format!=1))return FW_E_ARG;
    host_node_t *n=&f->nodes[i];
    if(!n->sd_enabled||!n->sd.ready||n->spool_enabled||!n->network_enabled||n->mqtt.qos!=1)return FW_E_UNAVAILABLE;
    fw_status_t st=format?fw_sd_spool_format(&n->spool,&n->sd,n->sd_card.sectors,n->app.cfg.node_id):
        fw_sd_spool_mount(&n->spool,&n->sd,n->sd_card.sectors,n->app.cfg.node_id);
    if(st==FW_OK){n->spool_enabled=1;n->app.cfg.storage_ready=1;}
    return st;
}
int host_radio_requested(const host_node_t *n) {
    if(!n->spool_enabled||!n->communication_initialized||!n->communication_armed)return 1;
    if(n->communication_policy.communication==FW_COMM_LIVE)return 1;
    return n->communication.phase==FW_COMM_UPLOAD;
}
int host_spool_can_capture(host_node_t *n) {
    if(!n->spool_enabled)return 1;
    if(!n->spool.mounted){n->spool_blocked_ticks++;return 0;}
    if(n->app.cfg.policy.communication==FW_COMM_LIVE&&!fw_sd_spool_count(&n->spool))return 1;
    if(!n->spool.mounted||fw_sd_spool_count(&n->spool)>=n->spool.sectors-2){n->spool_blocked_ticks++;return 0;}
    return 1;
}
void host_store_forward_ack(host_node_t *n,uint16_t id) {
    if(n->spool_inflight&&id==n->spool_mqtt_id)n->spool_acked=1;
}
static void close_radio(fleet_t *f,unsigned i) {
    host_node_t *n=&f->nodes[i];frame_t frame;
    /* The caller waits until the medium owns no node TX descriptor. */
    while(radio_pop(&n->tx,&frame)==FW_OK) {
        fw_radio_completion_t completion={frame.packet_id,n->now,FW_E_TIMEOUT,frame.delivered_once,frame.tries};
        fw_radio_complete(&n->completions,&completion);
    }
    f->medium.actor[i].phase=0;f->medium.actor[i].due_us=VM_NEVER;
    n->mqtt.abandoned+=n->mqtt.outbox.count;n->mqtt.outbox.count=0;n->mqtt.outbox.head=0;
    n->mqtt.waiting_puback=0;n->mqtt.inflight_id=0;
    mqtt_session_disconnect(&n->mqtt,n->now);
    n->spool_inflight=n->spool_acked=0;
    fw_radio_state(&n->link,FW_RADIO_SLEEP,n->now);
}
void host_store_forward_tick(fleet_t *f,unsigned i) {
    host_node_t *n=&f->nodes[i];if(!n->spool_enabled)return;
    int busy=(f->medium.tx_mask&(UINT64_C(1)<<i))!=0;
    int idle=!busy&&!n->tx.count&&!n->mqtt.outbox.count&&!n->ack_pending;
    if(n->spool_acked) {
        fw_status_t st=fw_sd_spool_retire(&n->spool);
        if(st!=FW_OK) {
            n->spool_errors++;
            if(n->now>=n->communication.deadline_us&&!busy&&n->communication_policy.communication!=FW_COMM_LIVE) {
                close_radio(f,i);n->communication.phase=FW_COMM_CAPTURE;
                n->communication.next_us=n->now+(uint64_t)n->communication_policy.upload_interval_ms*1000;
            }
            return;
        }
        n->spool_inflight=n->spool_acked=0;fw_communications_delivered(&n->communication);
    }
    if((!n->communication_initialized||n->communication_version!=n->app.cfg.config_version)&&!n->spool_inflight) {
        n->communication_policy=n->app.cfg.policy;n->communication_version=n->app.cfg.config_version;
        fw_communications_init(&n->communication,&n->communication_policy,n->now);
        n->communication_initialized=1;n->communication_armed=0;
        n->communication_arm_deadline=n->now+(uint64_t)(n->communication_policy.upload_window_ms?
            n->communication_policy.upload_window_ms:10000)*1000;
    }
    if(!n->communication_armed) {
        if(!idle&&n->now<n->communication_arm_deadline)return;
        if(busy)return;
        n->communication_armed=1;
        n->communication.next_us=n->now+(uint64_t)n->communication_policy.upload_interval_ms*1000;
        if(n->communication_policy.communication!=FW_COMM_LIVE)close_radio(f,i);
    }
    if(n->services.power.state!=FW_POWER_ACTIVE)return;
    if(!n->spool.mounted) {
        if(!busy&&n->communication_policy.communication!=FW_COMM_LIVE) {
            close_radio(f,i);n->communication.phase=FW_COMM_CAPTURE;
        }
        return;
    }
    fw_comm_phase_t before=n->communication.phase;
    /* Closing at a deadline must not invalidate an in-flight descriptor. */
    if(n->communication.phase==FW_COMM_UPLOAD&&n->now>=n->communication.deadline_us&&busy)return;
    fw_communications_tick(&n->communication,&n->communication_policy,n->now,
        fw_sd_spool_count(&n->spool),n->spool_inflight,idle);
    if(before==FW_COMM_UPLOAD&&n->communication.phase==FW_COMM_CAPTURE&&n->communication_policy.communication!=FW_COMM_LIVE)
        close_radio(f,i);
    if(n->communication.phase!=FW_COMM_UPLOAD||n->spool_inflight||n->mqtt.state!=MQTT_ONLINE||!n->communication.remaining)return;
    uint8_t payload[FW_SD_RECORD_MAX];size_t length=0;
    uint64_t captured_us=0;
    fw_status_t st=fw_sd_spool_peek_time(&n->spool,payload,sizeof payload,&length,&captured_us);
    if(st!=FW_OK){n->spool_errors++;return;}
    fw_payload_kind_t kind=payload[0]==2?FW_PAYLOAD_DATA2_PROTOBUF:payload[0]==7?FW_PAYLOAD_INFER_PROTOBUF:FW_PAYLOAD_INTERNAL;
    if(kind==FW_PAYLOAD_INTERNAL){n->spool_errors++;return;}
    uint16_t id=n->mqtt.next_id;
    st=mqtt_session_publish(&n->mqtt,payload,length,kind,n->now);
    if(st==FW_OK) {
        frame_t *frame=&n->mqtt.outbox.frames[(n->mqtt.outbox.head+n->mqtt.outbox.count-1)%HOST_QUEUE];
        frame->created=captured_us; /* End-to-end latency includes SD residence. */
        n->spool_mqtt_id=id;n->spool_inflight=1;
    }
}
