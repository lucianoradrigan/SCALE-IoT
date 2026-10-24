#include <string.h>
#include "fleet_gateway.h"
#include "fw_packets.h"
static int varint(const uint8_t *b,size_t n,size_t *pos,uint64_t *v) {
    *v=0;for(unsigned i=0;i<10;i++) {
        if(*pos>=n)return 0;
        uint8_t c=b[(*pos)++];if(i==9&&c>1)return 0;
        *v|=(uint64_t)(c&127)<<(7*i);if(!(c&128))return 1;
    }return 0;
}
fw_status_t fw_gateway_identity(const uint8_t *b,size_t n,char out[FW_DEVICE_ID_MAX+1]) {
    if(!b||!n||n>FW_GATEWAY_PAYLOAD||!out)return FW_E_ARG;
    size_t pos=0;char id[FW_DEVICE_ID_MAX+1]={0};
    while(pos<n) {
        uint64_t key,v;if(!varint(b,n,&pos,&key)||!(key>>3)||key>>3>0x1fffffff)return FW_E_ARG;
        unsigned field=(unsigned)(key>>3),wire=(unsigned)(key&7);
        if(field==1) {
            if(wire!=2||!varint(b,n,&pos,&v)||!v||v>FW_DEVICE_ID_MAX||v>n-pos||memchr(b+pos,0,(size_t)v))return FW_E_ARG;
            memcpy(id,b+pos,(size_t)v);id[v]=0;pos+=(size_t)v;
        } else if(wire==0){if(!varint(b,n,&pos,&v))return FW_E_ARG;}
        else if(wire==1||wire==5){size_t k=wire==1?8:4;if(n-pos<k)return FW_E_ARG;pos+=k;}
        else if(wire==2){if(!varint(b,n,&pos,&v)||v>n-pos)return FW_E_ARG;pos+=(size_t)v;}
        else return FW_E_ARG;
    }
    if(!fw_proto_identity_valid(id))return FW_E_ID;
    memcpy(out,id,sizeof id);return FW_OK;
}
void fw_fleet_gateway_init(fw_fleet_gateway_t *g,uint32_t epoch){memset(g,0,sizeof *g);g->epoch=epoch?epoch:1;g->next_token=1;}
fw_status_t fw_fleet_gateway_find(const fw_fleet_gateway_t *g,const char *id,unsigned *node) {
    if(!g||!id||!node||!fw_proto_identity_valid(id))return FW_E_ARG;
    for(unsigned i=0;i<g->count;i++)if(g->nodes[i].registered&&!strcmp(g->nodes[i].identity,id)){*node=i;return FW_OK;}
    return FW_E_ID;
}
fw_status_t fw_fleet_gateway_register(fw_fleet_gateway_t *g,unsigned node,const char *id) {
    if(!g||node>=NEBULA_MAX_NODES||!fw_proto_identity_valid(id))return FW_E_ARG;
    unsigned found;
    if(fw_fleet_gateway_find(g,id,&found)==FW_OK)return found==node?FW_OK:FW_E_ID;
    if(g->nodes[node].registered)return FW_E_ID;
    strcpy(g->nodes[node].identity,id);g->nodes[node].registered=1;if(g->count<=node)g->count=node+1;return FW_OK;
}
static int same(const fw_gateway_event_t *e,unsigned channel,const uint8_t *p,size_t n) {
    return e->channel==channel&&e->length==n&&!memcmp(e->payload,p,n);
}
fw_status_t fw_fleet_gateway_offer(fw_fleet_gateway_t *g,unsigned node,uint16_t id,int dup,
    fw_gateway_channel_t channel,const uint8_t *p,size_t n,uint64_t captured,uint64_t now,int *done) {
    if(!g||node>=g->count||!g->nodes[node].registered||!id||!p||!n||n>FW_GATEWAY_PAYLOAD||!done||captured>now)return FW_E_ARG;
    fw_gateway_node_t *q=&g->nodes[node];*done=0;
    int notice=channel==FW_GATEWAY_DATA&&n==3&&!memcmp(p,"\4ds",3);
    size_t prefix=channel==FW_GATEWAY_ACK?0:1;char identity[FW_DEVICE_ID_MAX+1];
    int valid=channel>=1&&channel<=3;
    if(!notice)valid=valid&&n>prefix&&(channel!=FW_GATEWAY_DATA||p[0]==2)&&
        (channel!=FW_GATEWAY_INFER||p[0]==7)&&fw_gateway_identity(p+prefix,n-prefix,identity)==FW_OK&&!strcmp(identity,q->identity);
    if(!valid){g->rejected++;return FW_E_ID;}
    for(unsigned i=0;i<q->count;i++) {
        fw_gateway_event_t *e=&q->queue[(q->head+i)%FW_GATEWAY_DEPTH];
        if(e->virtual_id==id){if(!same(e,channel,p,n)){g->rejected++;return FW_E_ID;}q->duplicates++;return FW_OK;}
    }
    if(dup&&q->last_valid&&q->last.virtual_id==id) {
        if(!same(&q->last,channel,p,n)){g->rejected++;return FW_E_ID;}
        q->duplicates++;*done=1;return FW_OK;
    }
    if(q->count==FW_GATEWAY_DEPTH){q->full++;return FW_E_OVERFLOW;}
    if(g->next_token==UINT64_MAX)return FW_E_OVERFLOW;
    fw_gateway_event_t *e=&q->queue[(q->head+q->count)%FW_GATEWAY_DEPTH];memset(e,0,sizeof *e);
    e->token=g->next_token++;e->node=(uint16_t)node;e->virtual_id=id;e->length=(uint16_t)n;e->channel=(uint8_t)channel;
    e->capture_us=captured;e->delivery_us=now;memcpy(e->payload,p,n);q->count++;q->accepted++;return FW_OK;
}
fw_status_t fw_fleet_gateway_peek(fw_fleet_gateway_t *g,fw_bridge_message_t *m) {
    if(!g||!m)return FW_E_ARG;
    if(!g->leased) {
        unsigned k=0;for(;k<g->count;k++){unsigned i=(g->cursor+k)%g->count;if(g->nodes[i].count){g->leased=1;g->leased_node=i;break;}}
        if(!g->leased)return FW_NO_DATA;
    }
    fw_gateway_node_t *q=&g->nodes[g->leased_node];fw_gateway_event_t *e=&q->queue[q->head];
    memset(m,0,sizeof *m);m->type=FW_BRIDGE_UPLINK;m->epoch=g->epoch;m->token=e->token;m->node=e->node;
    m->virtual_us=e->delivery_us;m->channel=e->channel;m->length=e->length;
    strcpy(m->identity,q->identity);memcpy(m->payload,e->payload,e->length);return FW_OK;
}
fw_status_t fw_fleet_gateway_confirm(fw_fleet_gateway_t *g,uint32_t epoch,uint64_t token,fw_gateway_event_t *out) {
    if(!g||!out)return FW_E_ARG;
    if(!g->leased||g->epoch!=epoch||g->nodes[g->leased_node].queue[g->nodes[g->leased_node].head].token!=token){g->stale_acks++;return FW_E_VERSION;}
    fw_gateway_node_t *q=&g->nodes[g->leased_node];*out=q->queue[q->head];q->last=*out;q->last_valid=1;
    q->head=(q->head+1)%FW_GATEWAY_DEPTH;q->count--;g->cursor=(g->leased_node+1)%g->count;g->leased=0;g->confirmed++;return FW_OK;
}
static void put(uint8_t *p,uint64_t v,unsigned n){for(unsigned i=0;i<n;i++)p[i]=(uint8_t)(v>>(8*i));}
static uint64_t get(const uint8_t *p,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;i++)v|=(uint64_t)p[i]<<(8*i);return v;}
fw_status_t fw_bridge_encode(const fw_bridge_message_t *m,uint8_t *b,size_t cap,size_t *len) {
    if(!m||!b||!len||m->type<1||m->type>5||m->length>FW_GATEWAY_PAYLOAD||!memchr(m->identity,0,sizeof m->identity))return FW_E_ARG;
    size_t idlen=strlen(m->identity),n=FW_GATEWAY_HEADER+idlen+m->length+2;
    if(idlen&&!fw_proto_identity_valid(m->identity))return FW_E_ID;
    if(n>cap)return FW_E_OVERFLOW;
    memset(b,0,FW_GATEWAY_HEADER);memcpy(b,"NBG1",4);b[4]=m->type;b[5]=m->flags;put(b+6,m->node,2);
    put(b+8,m->token,8);put(b+16,m->virtual_us,8);put(b+24,m->length,2);b[26]=m->channel;b[27]=(uint8_t)idlen;put(b+28,m->epoch,4);
    memcpy(b+32,m->identity,idlen);memcpy(b+32+idlen,m->payload,m->length);put(b+n-2,fw_crc16(b,n-2),2);*len=n;return FW_OK;
}
fw_status_t fw_bridge_decode(fw_bridge_message_t *out,const uint8_t *b,size_t n) {
    if(!out||!b||n<34||n>FW_GATEWAY_FRAME_MAX||memcmp(b,"NBG1",4)||b[4]<1||b[4]>5||b[27]>FW_DEVICE_ID_MAX)return FW_E_ARG;
    size_t payload=(size_t)get(b+24,2),idlen=b[27];
    if(payload>FW_GATEWAY_PAYLOAD||32+idlen+payload+2!=n||get(b+n-2,2)!=fw_crc16(b,n-2))return FW_E_IO;
    fw_bridge_message_t m={0};m.type=b[4];m.flags=b[5];m.node=(uint16_t)get(b+6,2);m.token=get(b+8,8);
    m.virtual_us=get(b+16,8);m.length=(uint16_t)payload;m.channel=b[26];m.epoch=(uint32_t)get(b+28,4);
    if(memchr(b+32,0,idlen))return FW_E_ID;
    memcpy(m.identity,b+32,idlen);if(idlen&&!fw_proto_identity_valid(m.identity))return FW_E_ID;
    memcpy(m.payload,b+32+idlen,payload);*out=m;return FW_OK;
}
