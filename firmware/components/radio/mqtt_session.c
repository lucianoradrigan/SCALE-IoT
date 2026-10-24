#include <string.h>
#include <stdio.h>
#include "mqtt_session.h"
static void put16(uint8_t *p,unsigned v){p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}
static unsigned get16(const uint8_t *p){return (unsigned)p[0]*256+p[1];}
fw_status_t mqtt_packet_encode(uint8_t type,const char *text,uint16_t id,unsigned qos,int dup,
    const uint8_t *payload,size_t len,uint8_t *out,size_t cap,size_t *written) {
    uint8_t b[FW_RADIO_MTU];size_t n=0,t=text?strlen(text):0;
    if(type==3&&!qos&&dup)return FW_E_ARG;
    if(!out||!written||qos>1||len>FW_RADIO_MTU||t>127||(!payload&&len))return FW_E_ARG;
    if(type==1){if(t>63||!t)return FW_E_ARG;uint8_t h[]={0,4,'M','Q','T','T',4,0,0,30};put16(h+8,id?id:30);memcpy(b,h,10);n=10;put16(b+n,t);n+=2;memcpy(b+n,text,t);n+=t;}
    else if(type==3){if(!t||(qos&&!id)||2+t+2+len>sizeof b)return FW_E_ARG;put16(b,t);n=2;memcpy(b+n,text,t);n+=t;if(qos){put16(b+n,id);n+=2;}if(len)memcpy(b+n,payload,len);n+=len;}
    else if(type==8){if(!id||!t||qos>1)return FW_E_ARG;put16(b,id);put16(b+2,t);n=4;memcpy(b+n,text,t);n+=t;b[n++]=(uint8_t)qos;}
    else if(type==2){b[0]=0;b[1]=0;n=2;}
    else if(type==4){if(!id)return FW_E_ARG;put16(b,id);n=2;}
    else if(type==9){if(!id)return FW_E_ARG;put16(b,id);b[2]=(uint8_t)qos;n=3;}
    else if(type!=12&&type!=13)return FW_E_ARG;
    uint8_t remaining[4];size_t r=0,x=n;do{remaining[r]=(uint8_t)(x%128);x/=128;if(x)remaining[r]|=128;r++;}while(x);
    if(1+r+n>cap)return FW_E_OVERFLOW;
    out[0]=(uint8_t)((type<<4)|(type==3?((qos<<1)|(dup?8:0)):type==8?2:0));
    memcpy(out+1,remaining,r);memcpy(out+1+r,b,n);*written=1+r+n;return FW_OK;
}
fw_status_t mqtt_packet_decode(mqtt_packet_t *out,const uint8_t *b,size_t len) {
    if(!out||!b||len<2||len>FW_RADIO_MTU)return FW_E_ARG;
    mqtt_packet_t p={0};p.type=b[0]>>4;p.retained=b[0]&1;p.qos=(b[0]>>1)&3;p.dup=(b[0]>>3)&1;
    if(p.type==3){if(p.qos>1||(!p.qos&&p.dup))return FW_E_ARG;}
    else if((b[0]&15)!=(p.type==8?2:0))return FW_E_ARG;
    size_t pos=1,remaining=0,mul=1;unsigned count=0;uint8_t c;
    do{if(pos>=len||++count>4)return FW_E_ARG;c=b[pos++];remaining+=(c&127)*mul;mul*=128;}while(c&128);
    if((count>1&&!(c&127))||remaining!=len-pos)return FW_E_ARG;
    if(p.type==1){if(len-pos<12||memcmp(b+pos,"\0\4MQTT\4\0",8))return FW_E_ARG;p.keepalive_s=(uint16_t)get16(b+pos+8);pos+=10;}
    if(p.type==8){if(len-pos<2)return FW_E_ARG;p.packet_id=(uint16_t)get16(b+pos);pos+=2;}
    if(p.type==1||p.type==3||p.type==8) {
        if(len-pos<2)return FW_E_ARG;
        size_t n=get16(b+pos);pos+=2;size_t cap=p.type==1?sizeof p.client_id:sizeof p.topic;
        if(!n||n>=cap||n>len-pos||memchr(b+pos,0,n))return FW_E_ARG;
        char *target=p.type==1?p.client_id:p.topic;memcpy(target,b+pos,n);target[n]=0;pos+=n;
        if(p.type==3&&p.qos){if(len-pos<2)return FW_E_ARG;p.packet_id=(uint16_t)get16(b+pos);pos+=2;if(!p.packet_id)return FW_E_ARG;}
        if(p.type==3){p.payload=b+pos;p.payload_len=len-pos;pos=len;}
        if(p.type==8){if(len-pos!=1||b[pos]>1||!p.packet_id)return FW_E_ARG;p.qos=b[pos++];}
    } else if(p.type==2){if(len-pos!=2||b[pos]>1||b[pos+1])return FW_E_ARG;p.session_present=b[pos];pos+=2;}
    else if(p.type==4||p.type==9){if(len-pos!=(p.type==4?2u:3u))return FW_E_ARG;p.packet_id=(uint16_t)get16(b+pos);pos+=2;if(!p.packet_id)return FW_E_ARG;if(p.type==9){if(b[pos]>1)return FW_E_ARG;p.qos=b[pos++];}}
    else if(p.type!=12&&p.type!=13)return FW_E_ARG;
    if(pos!=len)return FW_E_ARG;
    *out=p;return FW_OK;
}
fw_status_t mqtt_session_init(mqtt_session_t *s,const char *id,unsigned qos,uint64_t now) {
    if(!s||!id||!id[0]||strlen(id)>=64||strpbrk(id,"/+#")||qos>1)return FW_E_ARG;
    memset(s,0,sizeof(*s));strcpy(s->client_id,id);s->qos=(uint8_t)qos;s->next_id=1;
    (void)snprintf(s->config_topic,sizeof s->config_topic,"/topic/nebulaedge/%s/config",id);
    (void)snprintf(s->data_topic,sizeof s->data_topic,"/topic/nebulaedge/%s/data",id);
    (void)snprintf(s->ack_topic,sizeof s->ack_topic,"/topic/nebulaedge/%s/config/ack",id);
    (void)snprintf(s->infer_topic,sizeof s->infer_topic,"/topic/nebulaedge/%s/infer/result",id);
    s->keepalive_us=30000000;s->response_timeout_us=500000;s->reconnect_us=100000;s->due_us=now;s->last_io_us=now;s->last_rx_us=now;return FW_OK;
}
void mqtt_session_disconnect(mqtt_session_t *s,uint64_t now) {
    if(s->state!=MQTT_OFF&&s->state!=MQTT_RECONNECT)s->reconnects++;
    s->state=MQTT_RECONNECT;s->due_us=now+s->reconnect_us;s->control_pending=0;s->ping_pending=0;
    if(s->waiting_puback&&s->outbox.count)s->outbox.frames[s->outbox.head].data[0]|=8;
    s->waiting_puback=0;s->inflight_id=0;
}
fw_status_t mqtt_session_publish(mqtt_session_t *s,const uint8_t *p,size_t n,fw_payload_kind_t kind,uint64_t now) {
    if(!s||!p||!n)return FW_E_ARG;
    if(kind==FW_PAYLOAD_INTERNAL&&(n!=3||memcmp(p,"\4ds",3)))return FW_E_UNAVAILABLE;
    if(kind!=FW_PAYLOAD_INTERNAL&&kind!=FW_PAYLOAD_DATA2_PROTOBUF&&kind!=FW_PAYLOAD_ACK_PROTOBUF&&kind!=FW_PAYLOAD_INFER_PROTOBUF)return FW_E_UNAVAILABLE;
    if(s->state!=MQTT_ONLINE)return FW_E_IO;
    uint8_t b[FW_RADIO_MTU];size_t len;uint16_t id=s->qos?s->next_id:0;
    fw_status_t st=mqtt_packet_encode(3,kind==FW_PAYLOAD_ACK_PROTOBUF?s->ack_topic:kind==FW_PAYLOAD_INFER_PROTOBUF?s->infer_topic:s->data_topic,id,s->qos,0,p,n,b,sizeof b,&len);
    if(st!=FW_OK)return st;
    st=radio_push(&s->outbox,b,len,now);if(st==FW_E_OVERFLOW)s->queue_full++;
    if(st==FW_OK){s->next_id++;if(!s->next_id)s->next_id=1;s->outbox.frames[(s->outbox.head+s->outbox.count-1)%FW_RADIO_QUEUE].kind=kind;}
    return st;
}
fw_status_t mqtt_session_receive(mqtt_session_t *s,const uint8_t *b,size_t n,uint64_t now) {
    if(!s)return FW_E_ARG;
    mqtt_packet_t p;fw_status_t st=mqtt_packet_decode(&p,b,n);if(st!=FW_OK)return st;
    if(p.type==2&&s->state==MQTT_CONNECTING){s->state=MQTT_SUBSCRIBING;s->control_pending=0;s->due_us=now;}
    else if(p.type==9&&s->state==MQTT_SUBSCRIBING&&p.packet_id==s->subscribe_id){s->state=MQTT_ONLINE;s->control_pending=0;s->connects++;}
    else if(p.type==4&&s->state==MQTT_ONLINE&&s->waiting_puback&&p.packet_id==s->inflight_id){fw_radio_frame_t discarded;(void)radio_pop(&s->outbox,&discarded);s->waiting_puback=0;s->inflight_id=0;s->pubacks++;}
    else if(p.type==13&&s->state==MQTT_ONLINE&&s->ping_pending)s->ping_pending=0;
    else return FW_E_VERSION;
    s->last_rx_us=now;return FW_OK;
}
