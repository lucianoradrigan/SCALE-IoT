#include <string.h>
#include "wifi_station.h"
fw_status_t wifi_link_validate(const wifi_link_profile_t *p) {
    return p&&p->rate_mbps>=1&&p->rate_mbps<=54&&p->loss_per_mille<=1000&&p->ack_loss_per_mille<=1000&&
        p->rssi_dbm>=-127&&p->rssi_dbm<=0&&p->snr_db>=-30&&p->snr_db<=100?FW_OK:FW_E_ARG;
}
void wifi_station_state(wifi_station_t *s,wifi_state_t next,uint64_t now) {
    if(now>=s->last_us)s->state_us[s->state]+=now-s->last_us;
    s->last_us=now;if(s->state!=next)s->transitions++;s->state=next;
}
void wifi_station_init(wifi_station_t *s,unsigned id,uint64_t now) {
    memset(s,0,sizeof(*s));s->mac[0]=2;s->mac[1]=0x4e;s->mac[4]=(uint8_t)(id>>8);s->mac[5]=(uint8_t)id;
    s->ip[0]=10;s->ip[1]=42;s->ip[2]=(uint8_t)(id>>8);s->ip[3]=(uint8_t)id;
    s->response_timeout_us=20000;s->retry_us=100000+(id%17)*1000;s->beacon_timeout_us=350000;
    s->link=(wifi_link_profile_t){-45,35,6,0,0};s->last_us=now;s->state=WIFI_SCAN;s->due_us=now;
}
void wifi_station_disconnect(wifi_station_t *s,uint64_t now) {
    if(s->state==WIFI_CONNECTED)s->disconnects++;
    wifi_station_state(s,WIFI_BACKOFF,now);s->due_us=now+s->retry_us;s->request_pending=0;
}
void wifi_station_tick(wifi_station_t *s,uint64_t now,int awake) {
    wifi_station_state(s,s->state,now);
    if(!awake){if(s->state!=WIFI_OFF){wifi_station_disconnect(s,now);wifi_station_state(s,WIFI_OFF,now);}return;}
    if(s->state==WIFI_OFF){wifi_station_state(s,WIFI_SCAN,now);s->due_us=now;}
    if(s->state==WIFI_CONNECTED&&now-s->last_beacon_us>s->beacon_timeout_us){s->timeouts++;wifi_station_disconnect(s,now);}
    if(s->state==WIFI_BACKOFF&&now>=s->due_us){wifi_station_state(s,WIFI_SCAN,now);s->due_us=now;}
    if(s->request_pending&&now>=s->due_us){s->timeouts++;wifi_station_disconnect(s,now);}
}
int wifi_station_request(const wifi_station_t *s,uint64_t now) {
    if(s->request_pending||now<s->due_us)return 0;
    return s->state==WIFI_SCAN?WIFI_PROBE:s->state==WIFI_AUTH?WIFI_AUTH_REQ:s->state==WIFI_ASSOC?WIFI_ASSOC_REQ:0;
}
void wifi_station_sent(wifi_station_t *s,uint64_t now){s->request_pending=1;s->due_us=now+s->response_timeout_us;}
void wifi_station_receive(wifi_station_t *s,wifi_message_t message,uint64_t now) {
    if(s->state==WIFI_OFF)return;
    if(message==WIFI_BEACON){s->beacons++;s->last_beacon_us=now;
        if(s->state==WIFI_SCAN){wifi_station_state(s,WIFI_AUTH,now);s->request_pending=0;s->due_us=now;}return;}
    if(message==WIFI_AUTH_OK&&s->state==WIFI_AUTH){wifi_station_state(s,WIFI_ASSOC,now);s->request_pending=0;s->due_us=now;}
    if(message==WIFI_ASSOC_OK&&s->state==WIFI_ASSOC){wifi_station_state(s,WIFI_CONNECTED,now);s->request_pending=0;s->last_beacon_us=now;s->associations++;}
    if(message==WIFI_ASSOC_DENIED&&s->state==WIFI_ASSOC){s->rejections++;wifi_station_disconnect(s,now);}
}
