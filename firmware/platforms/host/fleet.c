#include <string.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "fleet.h"
static void init_profile(fleet_t *f,unsigned count,uint32_t seed,unsigned wire) {
    assert(count>=1&&count<=HOST_NODES);memset(f,0,sizeof(*f));
    f->count=count;f->active=-1;f->max_retries=3;f->next_cpu_us=125;vm_init(&f->medium,count+1,seed);
    for(unsigned i=0;i<count;i++) {
        host_node_t *n=&f->nodes[i];sensor_init(&n->sensor,seed+i);
        n->services.power.timing=fw_timing_fast();
        n->rng=seed+i;n->acquisition.period_us=2500;n->acquisition.next_us=2500;
        fw_config_t c={0};c.node_id=(uint16_t)(i+1);c.acc_range_g=8;c.gyr_range_dps=500;
        c.rpm=1800;c.stream_samples=1;c.send_interval_ms=10;c.wire_format=(uint8_t)wire;
        (void)snprintf(c.device_id,sizeof c.device_id,"virtual-%u",i+1);
        host_bind(n);
        if(fw_app_init(&n->app,&c)!=FW_OK)abort(); /* Initialization must run with NDEBUG too. */
    }
}
void fleet_init(fleet_t *f,unsigned n,uint32_t seed){init_profile(f,n,seed,FW_WIRE_PROTOBUF);}
void fleet_init_legacy(fleet_t *f,unsigned n,uint32_t seed){init_profile(f,n,seed,FW_WIRE_LEGACY);}
static int is_data(const frame_t *v) {
    if(v->kind==FW_PAYLOAD_MQTT) {
        mqtt_packet_t p;
        return mqtt_packet_decode(&p,v->data,v->len)==FW_OK&&p.type==3&&p.payload_len&&
            (p.payload[0]==2||p.payload[0]==0xa5);
    }
    return v->kind==FW_PAYLOAD_DATA2_PROTOBUF||v->data[0]==0xa5;
}
fw_status_t gateway_enqueue(fleet_t *f,unsigned node,const uint8_t *p,size_t len,fw_payload_kind_t kind,int retained) {
    if(!f||node>=f->count)return FW_E_ARG;
    if(f->network_enabled&&kind==FW_PAYLOAD_CONFIG_PROTOBUF) {
        uint8_t wrapped[FW_RADIO_MTU];size_t wrapped_len;
        fw_status_t st=mqtt_packet_encode(3,f->nodes[node].mqtt.config_topic,0,0,0,p,len,wrapped,sizeof wrapped,&wrapped_len);
        if(st!=FW_OK)return st;
    }
    if(retained) {
        if(!p||!len||len>FW_RADIO_MTU)return FW_E_ARG;
        frame_t *r=&f->retained[node];memset(r,0,sizeof(*r));memcpy(r->data,p,len);r->len=len;r->kind=kind;r->retained=1;
        f->retained_valid[node]=1;f->retained_pending[node]=1;
        if(f->nodes[node].services.power.state>=FW_POWER_SLEEP||
           (f->network_enabled&&f->nodes[node].mqtt.state!=MQTT_ONLINE))return FW_OK;
    }
    if(f->network_enabled&&kind==FW_PAYLOAD_CONFIG_PROTOBUF) {
        fw_status_t network_status=fleet_network_config(f,node,p,len,retained);
        if(retained&&network_status!=FW_OK)return FW_OK;
        if(retained)f->retained_pending[node]=0;
        return network_status;
    }
    fw_status_t st=radio_push(&f->downlink,p,len,f->now);
    if(st==FW_OK) {
        frame_t *v=&f->downlink.frames[(f->downlink.head+f->downlink.count-1)%HOST_QUEUE];
        v->kind=kind;v->retained=(uint8_t)retained;v->destination=(uint16_t)node;
        if(retained)f->retained_pending[node]=0;
        v->packet_id=++f->next_packet_id;v->deadline_us=f->now+1000000u;
    }
    return retained&&st==FW_E_OVERFLOW?FW_OK:st;
}
static frame_t *head(void *ctx,unsigned i) {
    fleet_t *f=ctx;frame_queue_t *q=i==f->count?&f->downlink:&f->nodes[i].tx;
    return q->count?&q->frames[q->head]:NULL;
}
static int enabled(void *ctx,unsigned i) {
    fleet_t *f=ctx;if(i==f->count)return !f->network_enabled||f->ap_online;
    host_node_t *n=&f->nodes[i];
    if(!host_radio_requested(n))return 0;
    if(n->config_ready_us&&n->now>=n->config_close_us)return 0;
    if(f->network_enabled) {
        if(n->services.power.state>=FW_POWER_SLEEP||n->now<n->sleep_until)return 0;
        frame_t *v=head(f,i);
        return v&&(v->kind==FW_PAYLOAD_WIFI||n->wifi.state==WIFI_CONNECTED);
    }
    return n->services.power.state<=FW_POWER_DRAIN&&n->now>=n->sleep_until&&n->link.state!=FW_RADIO_DISCONNECTED;
}
static fw_status_t receive(void *ctx,unsigned i,frame_t *v,uint64_t now) {
    fleet_t *f=ctx;
    if(f->network_enabled&&(v->kind==FW_PAYLOAD_WIFI||v->kind==FW_PAYLOAD_MQTT))return fleet_network_receive(f,i,v,now);
    if(i==f->count) {
        host_node_t *n=&f->nodes[v->destination];
        if(!enabled(ctx,v->destination))return FW_E_IO;
        if(v->delivered_once)return FW_OK;
        fw_status_t st=radio_push(&n->rx,v->data,v->len,now);
        if(st==FW_OK){n->rx.frames[(n->rx.head+n->rx.count-1)%HOST_QUEUE]=*v;f->downlink_delivered++;}
        return st;
    }
    if(v->delivered_once)return FW_OK;
    if(f->concentrator_manual) {
        fw_status_t st=radio_push(&f->concentrator,v->data,v->len,now);
        if(st!=FW_OK)return st;
        f->concentrator.frames[(f->concentrator.head+f->concentrator.count-1)%HOST_QUEUE]=*v;
    }
    host_node_t *n=&f->nodes[i];n->last_delivered=*v;n->delivered++;
    if(v->data[0]==0xac||v->kind==FW_PAYLOAD_ACK_PROTOBUF)n->last_config_ack=*v;
    if(v->kind==FW_PAYLOAD_INFER_PROTOBUF)n->last_inference=*v;
    if(v->kind==FW_PAYLOAD_DATA2_PROTOBUF||(v->len>=18&&v->data[0]==0xa5&&v->data[2]==1))n->last_sample=*v;
    n->latency_sum+=now-v->created;return FW_OK;
}
static void state(void *ctx,unsigned i,fw_radio_state_t s,uint64_t now) {
    fleet_t *f=ctx;
    if(i<f->count) {
        fw_radio_state(&f->nodes[i].link,s,now);
        if(s==FW_RADIO_TX)f->nodes[i].link.attempts++;
    } else if(f->downlink.count) {
        unsigned target=f->downlink.frames[f->downlink.head].destination;
        for(unsigned j=0;j<f->count;j++) {
            if(target<f->count&&target!=j)continue;
            host_node_t *n=&f->nodes[j];
            int awake=f->network_enabled?n->wifi.state!=WIFI_OFF:enabled(ctx,j);
            if(awake&&!(f->medium.tx_mask&(UINT64_C(1)<<j)))
                fw_radio_state(&n->link,s==FW_RADIO_TX?FW_RADIO_RX:FW_RADIO_IDLE,now);
        }
    }
}
static void event(void *ctx,unsigned i,const frame_t *v,vm_reason_t why,const char *name,uint64_t now) {
    fleet_t *f=ctx;
    if(f->trace_count==HOST_TRACE_EVENTS){f->trace_overflows++;return;}
    host_radio_event_t *e=&f->trace[f->trace_count++];
    e->time_us=now;e->packet_id=v->packet_id;e->actor=i;e->reason=why;
    (void)snprintf(e->event,sizeof e->event,"%s",name);
}
static void complete(void *ctx,unsigned i,frame_t *v,fw_status_t st,vm_reason_t why,uint64_t now) {
    fleet_t *f=ctx;(void)why;
    if(i==f->count){frame_t discarded;
        unsigned target=v->destination;
        for(unsigned j=0;j<f->count;j++)if((target>=f->count||target==j)&&f->nodes[j].link.state==FW_RADIO_RX)
            fw_radio_state(&f->nodes[j].link,FW_RADIO_IDLE,now);
        f->downlink_drops+=st!=FW_OK;(void)radio_pop(&f->downlink,&discarded);return;}
    host_node_t *n=&f->nodes[i];
    fw_radio_completion_t c={v->packet_id,now,st,v->delivered_once,v->tries+(st==FW_OK)};
    fw_radio_complete(&n->completions,&c);
    n->retries+=c.attempts?c.attempts-1:0;
    if(st==FW_OK)n->link.acknowledged++;else {n->drops++;n->link.terminal_failures++;}
    if(n->app.cfg.policy.telemetry==FW_TELEMETRY_LEGACY&&is_data(v)&&n->services.power.timing.send_count==FW_COUNT_MAC_RESULT)fw_power_sent(&n->services.power,now);
    if(st==FW_OK&&n->sleep_us&&++n->sent_since_sleep>=n->sleep_window) {
        n->sleep_until=now+n->sleep_us;n->sent_since_sleep=0;n->app.window_fill=0;
        fw_acquisition_reset(&n->acquisition,n->sleep_until);
    }
    frame_t discarded;(void)radio_pop(&n->tx,&discarded);
}
static const vm_callbacks_t callbacks={head,enabled,receive,state,event,complete};
static void sleep_poll(fleet_t *f,unsigned i) {
    host_node_t *n=&f->nodes[i];fw_power_t *p=&n->services.power;
    if(p->state!=FW_POWER_DRAIN||(f->medium.tx_mask&(UINT64_C(1)<<i)))return;
    int drained=!n->tx.count&&(!n->network_enabled||!n->mqtt.outbox.count)&&p->notice_copies>=p->timing.control_repeats&&n->now>=p->notice_due_us;
    if(!drained&&n->now<p->deadline_us)return;
    if(!drained)p->drain_timeouts++;
    /* Complete discarded admissions explicitly; the medium owns no descriptor. */
    while(n->tx.count)complete(f,i,head(f,i),FW_E_TIMEOUT,VM_EXPIRED,n->now);
    f->medium.actor[i].phase=0;f->medium.actor[i].due_us=VM_NEVER;
    if(n->now<n->suspend_retry_us)return;
    host_bind(n);
    fw_status_t sd_status=host_sd_prepare_sleep(n);
    if(sd_status!=FW_OK) {
        n->persistence_error=sd_status;fw_power_transition(p,FW_POWER_FAULT,n->now);
        fw_radio_state(&n->link,FW_RADIO_DISCONNECTED,n->now);return;
    }
    fw_status_t suspended=bmi270_min_suspend(&n->app.imu);
    if(suspended!=FW_OK) {
        n->suspend_retry_us=n->now+10000u;
        if(++n->suspend_failures>=8) {
            n->persistence_error=suspended;fw_power_transition(p,FW_POWER_FAULT,n->now);
            fw_radio_state(&n->link,FW_RADIO_DISCONNECTED,n->now);
        }
        return;
    }
    n->suspend_failures=0;n->suspend_retry_us=0;
    n->app.imu.configured=0;n->app.window_fill=0;n->rx.count=0;n->rx.head=0;
    n->sleep_at_us=n->now+p->timing.settle_us;n->wake_at_us=n->sleep_at_us+p->sleep_us;
    if(host_checkpoint_save(n)!=FW_OK){fw_power_transition(p,FW_POWER_FAULT,n->now);fw_radio_state(&n->link,FW_RADIO_DISCONNECTED,n->now);return;}
    p->deadline_us=n->wake_at_us;
    fw_power_transition(p,p->timing.settle_us?FW_POWER_SETTLE:FW_POWER_SLEEP,n->now);
    fw_radio_state(&n->link,p->timing.settle_us?FW_RADIO_DISCONNECTED:FW_RADIO_SLEEP,n->now);
}
void fleet_advance(fleet_t *f,uint64_t until) {
    if(until<f->now)return;
    f->medium.loss_per_mille=f->loss_per_mille;f->medium.ack_loss_per_mille=f->ack_loss_per_mille;f->medium.max_retries=f->max_retries;
    while(f->now<until) {
        uint64_t next=vm_next_event(&f->medium);
        if(f->next_cpu_us<next)next=f->next_cpu_us;
        if(next>until)next=until;
        assert(next>f->now);f->now=next;
        for(unsigned i=0;i<f->count;i++) {
            host_node_t *n=&f->nodes[i];uint64_t dt=next-n->now;
            if(n->link.state==FW_RADIO_TX)n->radio_tx_us+=dt;else n->radio_idle_us+=dt;
            n->now=next;sensor_advance(&n->sensor,next);fw_power_account(&n->services.power,next);
            fw_radio_state(&n->link,n->link.state,next);
        }
        if(next==f->next_cpu_us) {
            f->next_cpu_us+=125;
            fleet_network_tick(f);
            for(unsigned i=0;i<f->count;i++) {
                fw_power_state_t before=f->nodes[i].services.power.state;
                /* Sleeping firmware performs no instruction/I2C/model work.
                 * External RTC and physical stimulus continue independently. */
                if(before==FW_POWER_SLEEP&&f->now<f->nodes[i].wake_at_us)continue;
                if(before==FW_POWER_SETTLE&&f->now<f->nodes[i].sleep_at_us)continue;
                host_tick(&f->nodes[i]);
                if(before==FW_POWER_WAKE&&f->nodes[i].services.power.state==FW_POWER_ACTIVE&&f->retained_valid[i])f->retained_pending[i]=1;
                if(f->retained_pending[i]&&f->nodes[i].services.power.state==FW_POWER_ACTIVE&&f->downlink.count<HOST_QUEUE&&
                   (!f->network_enabled||f->nodes[i].mqtt.state==MQTT_ONLINE)) {
                    frame_t r=f->retained[i];(void)gateway_enqueue(f,i,r.data,r.len,r.kind,1);
                }
            }
        }
        if(f->network_enabled&&f->downlink.count&&!(f->medium.tx_mask&(UINT64_C(1)<<f->count))) {
            unsigned target=f->downlink.frames[f->downlink.head].destination;
            vm_actor_t *a=&f->medium.actor[f->count];
            wifi_link_profile_t profile=target<f->count?f->nodes[target].wifi.link:(wifi_link_profile_t){-45,35,6,0,0};
            a->rate_mbps=profile.rate_mbps;a->loss_per_mille=profile.loss_per_mille;a->ack_loss_per_mille=profile.ack_loss_per_mille;
        }
        vm_step(&f->medium,&callbacks,f,next);
        for(unsigned i=0;i<f->count;i++)sleep_poll(f,i);
        f->active=-1;
        for(unsigned i=0;i<f->count;i++)if(f->medium.tx_mask&(UINT64_C(1)<<i)){f->active=(int)i;break;}
        f->busy_until=f->medium.air_due_us;
    }
}

fw_status_t fleet_trace_csv(const fleet_t *f,const char *path) {
    FILE *out=fopen(path,"w");if(!out)return FW_E_IO;
    int ok=fprintf(out,"virtual_us,actor,packet_id,event,reason,origin\n")>=0;
    for(unsigned i=0;i<f->trace_count;i++) {
        const host_radio_event_t *e=&f->trace[i];
        if(fprintf(out,"%llu,%u,%llu,%s,%u,HOST_MODEL_UNCALIBRATED\n",(unsigned long long)e->time_us,e->actor,
            (unsigned long long)e->packet_id,e->event,e->reason)<0)ok=0;
    }
    if(fclose(out))ok=0;
    return ok?FW_OK:FW_E_IO;
}

void fleet_record_event(fleet_t *f,unsigned actor,uint64_t id,const char *name,vm_reason_t reason) {
    frame_t descriptor={0};descriptor.packet_id=id;event(f,actor,&descriptor,reason,name,f->now);
}
