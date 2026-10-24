#include <string.h>
#include "fleet.h"
#define BROADCAST UINT16_MAX
static fw_status_t enqueue(fleet_t *f,unsigned actor,unsigned destination,fw_payload_kind_t kind,const uint8_t *p,size_t len) {
    frame_queue_t *q=actor==f->count?&f->downlink:&f->nodes[actor].tx;
    fw_status_t st=radio_push(q,p,len,f->now);
    if(st!=FW_OK){f->network_queue_full++;return st;}
    frame_t *v=&q->frames[(q->head+q->count-1)%HOST_QUEUE];
    v->kind=kind;v->destination=(uint16_t)destination;v->deadline_us=f->now+1000000;
    v->packet_id=actor==f->count?++f->next_packet_id:++f->nodes[actor].next_packet_id;
    if(destination<f->count)v->session_generation=f->session_generation[destination];
    if(actor<f->count)v->session_generation=f->session_generation[actor];
    return FW_OK;
}
static fw_status_t management(fleet_t *f,unsigned actor,unsigned destination,wifi_message_t message) {
    uint8_t bytes[]={'N','W',1,(uint8_t)message};return enqueue(f,actor,destination,FW_PAYLOAD_WIFI,bytes,sizeof bytes);
}
static fw_status_t mqtt_reply(fleet_t *f,unsigned node,uint8_t type,uint16_t id) {
    uint8_t b[FW_RADIO_MTU];size_t len;
    fw_status_t st=mqtt_packet_encode(type,NULL,id,f->nodes[node].mqtt.qos,0,NULL,0,b,sizeof b,&len);
    if(st==FW_OK&&type==2)b[2]=(uint8_t)(f->broker_subscribed[node]!=0);
    return st==FW_OK?enqueue(f,f->count,node,FW_PAYLOAD_MQTT,b,len):st;
}
fw_status_t fleet_enable_network(fleet_t *f,unsigned qos) {
    if(!f||qos>1||f->medium.tx_mask||f->downlink.count)return FW_E_ARG;
    for(unsigned i=0;i<f->count;i++) {
        if(f->nodes[i].tx.count)return FW_E_ARG;
        if(f->nodes[i].app.cfg.wire_format!=FW_WIRE_PROTOBUF)return FW_E_UNAVAILABLE;
    }
    f->network_enabled=1;f->ap_online=1;f->broker_online=1;f->ap_capacity=f->count;
    f->beacon_interval_us=100000;f->next_beacon_us=f->now+f->beacon_interval_us;f->broker_rng=42;
    for(unsigned i=0;i<f->count;i++) {
        host_node_t *n=&f->nodes[i];wifi_station_init(&n->wifi,i+1,f->now);
        fw_status_t st=mqtt_session_init(&n->mqtt,n->app.cfg.device_id,qos,f->now);if(st!=FW_OK)return st;
        n->network_enabled=1;
    }
    return FW_OK;
}
fw_status_t fleet_set_link(fleet_t *f,unsigned node,const wifi_link_profile_t *profile) {
    if(!f||node>=f->count||wifi_link_validate(profile)!=FW_OK)return FW_E_ARG;
    f->nodes[node].wifi.link=*profile;vm_actor_t *a=&f->medium.actor[node];
    a->rate_mbps=profile->rate_mbps;a->loss_per_mille=profile->loss_per_mille;a->ack_loss_per_mille=profile->ack_loss_per_mille;
    return FW_OK;
}
fw_status_t fleet_set_hidden(fleet_t *f,unsigned a,unsigned b,int hidden) {
    if(!f||a>=f->count||b>=f->count||a==b||(hidden!=0&&hidden!=1))return FW_E_ARG;
    if(hidden){f->medium.actor[a].hidden_from|=UINT64_C(1)<<b;f->medium.actor[b].hidden_from|=UINT64_C(1)<<a;}
    else {f->medium.actor[a].hidden_from&=~(UINT64_C(1)<<b);f->medium.actor[b].hidden_from&=~(UINT64_C(1)<<a);}
    return FW_OK;
}
fw_status_t fleet_network_config(fleet_t *f,unsigned node,const uint8_t *data,size_t len,int retained) {
    if(!f||!f->network_enabled||node>=f->count||(retained!=0&&retained!=1))return FW_E_ARG;
    if(!f->broker_online||!f->broker_subscribed[node]||f->nodes[node].mqtt.state!=MQTT_ONLINE)return FW_E_IO;
    uint8_t b[FW_RADIO_MTU];size_t n;
    fw_status_t st=mqtt_packet_encode(3,f->nodes[node].mqtt.config_topic,0,0,0,data,len,b,sizeof b,&n);
    if(st!=FW_OK)return st;
    if(retained)b[0]|=1;
    st=enqueue(f,f->count,node,FW_PAYLOAD_MQTT,b,n);
    if(st==FW_OK)f->downlink.frames[(f->downlink.head+f->downlink.count-1)%HOST_QUEUE].retained=(uint8_t)retained;
    return st;
}
static fw_status_t uplink_wifi(fleet_t *f,unsigned node,frame_t *v) {
    if(!f->ap_online)return FW_E_IO;
    if(v->delivered_once)return FW_OK;
    if(v->len!=4||memcmp(v->data,"NW\1",3))return FW_E_ARG;
    wifi_message_t message=(wifi_message_t)v->data[3],reply;
    if(message==WIFI_PROBE)reply=WIFI_BEACON;
    else if(message==WIFI_AUTH_REQ)reply=WIFI_AUTH_OK;
    else if(message==WIFI_ASSOC_REQ) {
        if(!f->ap_authenticated[node])return FW_E_IO;
        unsigned count=0;for(unsigned i=0;i<f->count;i++)count+=f->ap_associated[i]!=0;
        if(!f->ap_associated[node]&&count>=f->ap_capacity){reply=WIFI_ASSOC_DENIED;f->ap_rejections++;}
        else reply=WIFI_ASSOC_OK;
    } else return FW_E_ARG;
    fw_status_t st=management(f,f->count,node,reply);
    if(st==FW_OK&&reply==WIFI_AUTH_OK)f->ap_authenticated[node]=1;
    if(st==FW_OK&&reply==WIFI_ASSOC_OK){f->ap_associated[node]=1;fleet_record_event(f,node,0,"AP_ASSOC_ACCEPT",VM_SUCCESS);}
    if(st==FW_OK&&reply==WIFI_ASSOC_DENIED)fleet_record_event(f,node,0,"AP_ASSOC_REJECT",VM_RX_BUSY);
    return st;
}
static fw_status_t uplink_mqtt(fleet_t *f,unsigned node,frame_t *v,uint64_t now) {
    if(!f->ap_online||!f->ap_associated[node])return FW_E_IO;
    if(v->delivered_once)return FW_OK;
    /* MAC delivery to the AP can succeed while the upstream broker is down.
     * The missing MQTT response is detected by the independent session timer. */
    if(!f->broker_online&&!f->gateway_enabled)return FW_OK;
    mqtt_packet_t p;fw_status_t st=mqtt_packet_decode(&p,v->data,v->len);if(st!=FW_OK)return st;
    host_node_t *n=&f->nodes[node];
    if(p.type==1) {
        if(strcmp(p.client_id,n->mqtt.client_id))return FW_E_ID;
        st=mqtt_reply(f,node,2,0);if(st==FW_OK){f->broker_connected[node]=1;f->session_generation[node]++;f->downlink.frames[(f->downlink.head+f->downlink.count-1)%HOST_QUEUE].session_generation=f->session_generation[node];}
        return st;
    }
    if(!f->broker_connected[node]||v->session_generation!=f->session_generation[node])return FW_OK;
    if(p.type==8) {
        if(strcmp(p.topic,n->mqtt.config_topic))return FW_E_ID;
        st=mqtt_reply(f,node,9,p.packet_id);if(st==FW_OK)f->broker_subscribed[node]=1;return st;
    }
    if(p.type==12)return mqtt_reply(f,node,13,0);
    if(p.type!=3||(strcmp(p.topic,n->mqtt.data_topic)&&strcmp(p.topic,n->mqtt.ack_topic)&&strcmp(p.topic,n->mqtt.infer_topic)))return FW_E_ID;
    if(f->gateway_enabled) {
        int completed=0;fw_gateway_channel_t channel=!strcmp(p.topic,n->mqtt.ack_topic)?FW_GATEWAY_ACK:
            !strcmp(p.topic,n->mqtt.infer_topic)?FW_GATEWAY_INFER:FW_GATEWAY_DATA;
        st=fw_fleet_gateway_offer(&f->gateway,node,p.packet_id,p.dup,channel,p.payload,p.payload_len,v->created,now,&completed);
        if(st==FW_OK&&completed)(void)mqtt_reply(f,node,4,p.packet_id);
        return st; /* Local radio acceptance is not an upstream MQTT PUBACK. */
    }
    int duplicate=p.qos&&p.dup&&f->broker_last_id[node]==p.packet_id;
    if(!duplicate) {
        frame_t received=*v;if(p.payload_len>sizeof received.data)return FW_E_ARG;
        memcpy(received.data,p.payload,p.payload_len);received.len=p.payload_len;
        received.kind=!strcmp(p.topic,n->mqtt.ack_topic)?FW_PAYLOAD_ACK_PROTOBUF:
            !strcmp(p.topic,n->mqtt.infer_topic)?FW_PAYLOAD_INFER_PROTOBUF:FW_PAYLOAD_DATA2_PROTOBUF;
        if(f->concentrator_manual) {
            st=radio_push(&f->concentrator,received.data,received.len,now);if(st!=FW_OK)return st;
            f->concentrator.frames[(f->concentrator.head+f->concentrator.count-1)%HOST_QUEUE]=received;
        }
        n->last_delivered=received;n->delivered++;n->latency_sum+=now-v->created;
        if(received.kind==FW_PAYLOAD_ACK_PROTOBUF)n->last_config_ack=received;
        else if(received.kind==FW_PAYLOAD_INFER_PROTOBUF)n->last_inference=received;else n->last_sample=received;
        n->mqtt.broker_receipts++;f->broker_publications++;fleet_record_event(f,node,p.packet_id,"BROKER_PUBLISH",VM_SUCCESS);if(p.qos)f->broker_last_id[node]=p.packet_id;
    } else {n->mqtt.duplicates++;f->broker_duplicates++;}
    if(p.qos) {
        f->broker_rng=f->broker_rng*1664525u+1013904223u;
        if(f->broker_rng%1000<f->puback_loss_per_mille){f->broker_puback_drops++;fleet_record_event(f,node,p.packet_id,"PUBACK_LOST",VM_ACK_LOST);return FW_OK;}
        /* An AP queue full after broker acceptance loses only the response.
         * Do not pretend the publish was not received. Session timeout recovers. */
        (void)mqtt_reply(f,node,4,p.packet_id);
    }
    return FW_OK;
}
fw_status_t fleet_network_receive(fleet_t *f,unsigned actor,frame_t *v,uint64_t now) {
    if(actor<f->count)return v->kind==FW_PAYLOAD_WIFI?uplink_wifi(f,actor,v):uplink_mqtt(f,actor,v,now);
    if(!f->ap_online)return FW_E_IO;
    if(v->destination==BROADCAST) {
        for(unsigned i=0;i<f->count;i++) {
            host_node_t *n=&f->nodes[i];if(n->wifi.state==WIFI_OFF)continue;
            f->broker_rng=f->broker_rng*1664525u+1013904223u;
            if(f->broker_rng%1000>=n->wifi.link.loss_per_mille)wifi_station_receive(&n->wifi,WIFI_BEACON,now);
        }
        return FW_OK;
    }
    unsigned node=v->destination;host_node_t *n=&f->nodes[node];
    if(n->wifi.state==WIFI_OFF)return FW_E_IO;
    if(v->delivered_once)return FW_OK;
    if(v->kind==FW_PAYLOAD_WIFI) {
        if(v->len!=4||memcmp(v->data,"NW\1",3))return FW_E_ARG;
        wifi_station_receive(&n->wifi,(wifi_message_t)v->data[3],now);return FW_OK;
    }
    if(n->wifi.state!=WIFI_CONNECTED)return FW_E_IO;
    if(v->session_generation!=f->session_generation[node]){n->mqtt.unexpected++;return FW_OK;}
    mqtt_packet_t p;fw_status_t st=mqtt_packet_decode(&p,v->data,v->len);if(st!=FW_OK)return st;
    if(p.type==3) {
        if(!f->broker_subscribed[node]||strcmp(p.topic,n->mqtt.config_topic))return FW_E_ID;
        st=radio_push(&n->rx,p.payload,p.payload_len,now);
        if(st==FW_OK){frame_t *r=&n->rx.frames[(n->rx.head+n->rx.count-1)%HOST_QUEUE];r->kind=FW_PAYLOAD_CONFIG_PROTOBUF;r->retained=p.retained;f->downlink_delivered++;}
        return st;
    }
    st=mqtt_session_receive(&n->mqtt,v->data,v->len,now);
    if(st==FW_OK&&p.type==4)host_store_forward_ack(n,p.packet_id);
    if(st==FW_OK&&p.type==9) {
        if(f->retained_valid[node])f->retained_pending[node]=1;
        /* Let retained control follow SUBACK before a one-sample duty cycle
         * sleeps again. This 20 ms host guard is bounded, not RF calibration. */
        if(n->app.cfg.policy.telemetry!=FW_TELEMETRY_LEGACY)n->config_sync_until_us=now+20000u;
    }
    if(st==FW_E_VERSION){n->mqtt.unexpected++;return FW_OK;}
    if(st==FW_OK)fleet_record_event(f,node,p.packet_id,p.type==2?"MQTT_CONNACK":p.type==9?"MQTT_SUBACK":p.type==4?"MQTT_PUBACK":"MQTT_PINGRESP",VM_SUCCESS);
    return st;
}
static int pending_mqtt(const host_node_t *n) {
    for(unsigned i=0;i<n->tx.count;i++)if(n->tx.frames[(n->tx.head+i)%HOST_QUEUE].kind==FW_PAYLOAD_MQTT)return 1;
    return 0;
}
static void session_tick(fleet_t *f,unsigned node) {
    host_node_t *n=&f->nodes[node];mqtt_session_t *s=&n->mqtt;uint64_t now=f->now;
    if(n->wifi.state!=WIFI_CONNECTED) {
        if(s->state!=MQTT_RECONNECT&&s->state!=MQTT_OFF)mqtt_session_disconnect(s,now);
        return;
    }
    if((s->control_pending&&now>=s->due_us)||(s->ping_pending&&now>=s->ping_due_us)||
       (s->waiting_puback&&now>=s->due_us)) {s->timeouts++;mqtt_session_disconnect(s,now);f->broker_connected[node]=0;}
    if(pending_mqtt(n))return;
    uint8_t b[FW_RADIO_MTU];size_t len=0;fw_status_t st=FW_NO_DATA;uint8_t type=0;
    if((s->state==MQTT_OFF||s->state==MQTT_RECONNECT)&&now>=s->due_us) {
        type=1;st=mqtt_packet_encode(type,s->client_id,(uint16_t)(((uint64_t)s->keepalive_us+999999)/1000000),0,0,NULL,0,b,sizeof b,&len);
    } else if(s->state==MQTT_SUBSCRIBING&&!s->control_pending) {
        type=8;s->subscribe_id=s->next_id++;if(!s->next_id)s->next_id=1;
        st=mqtt_packet_encode(type,s->config_topic,s->subscribe_id,s->qos,0,NULL,0,b,sizeof b,&len);
    } else if(s->state==MQTT_ONLINE&&s->outbox.count&&!s->waiting_puback) {
        frame_t *v=&s->outbox.frames[s->outbox.head];memcpy(b,v->data,v->len);len=v->len;type=3;st=FW_OK;
    } else if(s->state==MQTT_ONLINE&&!s->ping_pending&&now-s->last_io_us>=s->keepalive_us) {
        type=12;st=mqtt_packet_encode(type,NULL,0,0,0,NULL,0,b,sizeof b,&len);
    }
    if(st!=FW_OK)return;
    if(enqueue(f,node,0,FW_PAYLOAD_MQTT,b,len)!=FW_OK)return;
    if(type==3) {
        frame_t *source=&s->outbox.frames[s->outbox.head];
        frame_t *radio=&n->tx.frames[(n->tx.head+n->tx.count-1)%HOST_QUEUE];
        radio->created=source->created;radio->config_version=source->config_version;
        radio->acc_range_g=source->acc_range_g;radio->gyr_range_dps=source->gyr_range_dps;
    }
    fleet_record_event(f,node,0,type==1?"MQTT_CONNECT":type==8?"MQTT_SUBSCRIBE":type==3?"MQTT_PUBLISH":"MQTT_PINGREQ",VM_SUCCESS);
    s->last_io_us=now;
    if(type==1){s->state=MQTT_CONNECTING;s->control_pending=1;s->due_us=now+s->response_timeout_us;}
    if(type==8){s->control_pending=1;s->due_us=now+s->response_timeout_us;}
    if(type==12){s->ping_pending=1;s->ping_due_us=now+s->response_timeout_us;s->pings++;}
    if(type==3) {
        mqtt_packet_t p;(void)mqtt_packet_decode(&p,b,len);s->publishes++;
        if(p.qos){s->inflight_id=p.packet_id;s->waiting_puback=1;s->due_us=now+s->response_timeout_us;}
        else {frame_t discarded;(void)radio_pop(&s->outbox,&discarded);}
    }
}
void fleet_network_tick(fleet_t *f) {
    if(!f->network_enabled)return;
    if(f->ap_online&&f->now>=f->next_beacon_us) {
        if(management(f,f->count,BROADCAST,WIFI_BEACON)==FW_OK) {
            frame_t *v=&f->downlink.frames[(f->downlink.head+f->downlink.count-1)%HOST_QUEUE];v->no_ack=1;
            f->next_beacon_us=f->now+f->beacon_interval_us;f->beacons_sent++;
        }
    }
    /* Rotate management admission to avoid an index-priority AP queue winner. */
    for(unsigned k=0;k<f->count;k++) {
        unsigned i=(f->ap_cursor+k)%f->count;host_node_t *n=&f->nodes[i];
        host_store_forward_tick(f,i);
        int awake=host_radio_requested(n)&&n->services.power.state<=FW_POWER_DRAIN&&n->now>=n->sleep_until&&
            !(n->config_ready_us&&n->now>=n->config_close_us);
        wifi_state_t old=n->wifi.state;wifi_station_tick(&n->wifi,f->now,awake);
        if(n->wifi.state==WIFI_OFF&&old!=WIFI_OFF) {
            n->mqtt.abandoned+=n->mqtt.outbox.count;n->mqtt.outbox.count=0;n->mqtt.outbox.head=0;
            n->mqtt.waiting_puback=0;n->mqtt.inflight_id=0;
        }
        if(!f->ap_online||n->wifi.state==WIFI_OFF||n->wifi.state==WIFI_BACKOFF||n->wifi.state==WIFI_SCAN) {
            f->ap_authenticated[i]=0;f->ap_associated[i]=0;f->broker_connected[i]=0;
        }
        if(old==WIFI_CONNECTED&&n->wifi.state!=old)fleet_record_event(f,i,0,"WIFI_DISCONNECT",VM_OFFLINE);
        int request=wifi_station_request(&n->wifi,f->now);
        if(request&&management(f,i,f->count,(wifi_message_t)request)==FW_OK)wifi_station_sent(&n->wifi,f->now);
        session_tick(f,i);
    }
    f->ap_cursor=(f->ap_cursor+1)%f->count;
}

fw_status_t fleet_gateway_enable(fleet_t *f,uint32_t epoch) {
    if(!f||!f->network_enabled||f->gateway_enabled||f->concentrator_manual||!epoch)return FW_E_ARG;
    for(unsigned i=0;i<f->count;i++)if(f->nodes[i].mqtt.qos!=1)return FW_E_UNAVAILABLE;
    fw_fleet_gateway_init(&f->gateway,epoch);
    for(unsigned i=0;i<f->count;i++) {
        fw_status_t st=fw_fleet_gateway_register(&f->gateway,i,f->nodes[i].app.cfg.device_id);
        if(st!=FW_OK)return st;
    }
    f->gateway_enabled=1;return FW_OK;
}
fw_status_t fleet_gateway_confirm(fleet_t *f,uint32_t epoch,uint64_t token) {
    if(!f||!f->gateway_enabled)return FW_E_INIT;
    fw_gateway_event_t event;fw_status_t st=fw_fleet_gateway_confirm(&f->gateway,epoch,token,&event);
    if(st!=FW_OK)return st;
    host_node_t *n=&f->nodes[event.node];frame_t received={0};
    memcpy(received.data,event.payload,event.length);received.len=event.length;received.created=event.capture_us;
    received.packet_id=event.token;received.delivered_us=f->now;
    received.kind=event.channel==FW_GATEWAY_ACK?FW_PAYLOAD_ACK_PROTOBUF:event.channel==FW_GATEWAY_INFER?FW_PAYLOAD_INFER_PROTOBUF:FW_PAYLOAD_DATA2_PROTOBUF;
    n->last_delivered=received;n->delivered++;n->latency_sum+=f->now-event.capture_us;
    if(event.channel==FW_GATEWAY_ACK)n->last_config_ack=received;
    else if(event.channel==FW_GATEWAY_INFER)n->last_inference=received;else n->last_sample=received;
    n->mqtt.broker_receipts++;f->broker_publications++;
    /* A late upstream ACK must not acknowledge a different current payload
     * after a virtual disconnect/window close or packet-id reuse. */
    if(f->broker_connected[event.node]&&n->mqtt.waiting_puback&&n->mqtt.outbox.count) {
        frame_t *head=&n->mqtt.outbox.frames[n->mqtt.outbox.head];mqtt_packet_t pending;
        if(mqtt_packet_decode(&pending,head->data,head->len)==FW_OK&&pending.type==3&&
           pending.packet_id==event.virtual_id&&pending.payload_len==event.length&&
           !memcmp(pending.payload,event.payload,event.length))
            (void)mqtt_reply(f,event.node,4,event.virtual_id);
    }
    return FW_OK;
}
fw_status_t fleet_gateway_config(fleet_t *f,const fw_bridge_message_t *m) {
    if(!f||!m||!f->gateway_enabled||m->type!=FW_BRIDGE_CONFIG||m->epoch!=f->gateway.epoch||m->flags>1)return FW_E_ARG;
    unsigned node;fw_status_t st=fw_fleet_gateway_find(&f->gateway,m->identity,&node);if(st!=FW_OK)return st;
    char embedded[FW_DEVICE_ID_MAX+1];st=fw_gateway_identity(m->payload,m->length,embedded);
    if(st!=FW_OK||strcmp(embedded,m->identity))return FW_E_ID;
    return gateway_protobuf_config(f,node,m->payload,m->length,m->flags&1);
}
