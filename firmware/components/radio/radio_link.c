#include <string.h>
#include "radio_link.h"
fw_status_t radio_push(fw_radio_queue_t *q,const uint8_t *p,size_t n,uint64_t now) {
    if(!q||!p||n==0||n>FW_RADIO_MTU)return FW_E_ARG;
    if(q->count==FW_RADIO_QUEUE)return FW_E_OVERFLOW;
    fw_radio_frame_t *v=&q->frames[(q->head+q->count)%FW_RADIO_QUEUE];
    memset(v,0,sizeof(*v));memcpy(v->data,p,n);v->len=n;v->created=now;v->tries=0;q->count++;
    return FW_OK;
}
fw_status_t radio_pop(fw_radio_queue_t *q,fw_radio_frame_t *out) {
    if(!q||!out)return FW_E_ARG;
    if(!q->count)return FW_NO_DATA;
    *out=q->frames[q->head];q->head=(q->head+1)%FW_RADIO_QUEUE;q->count--;return FW_OK;
}

void fw_radio_state(fw_radio_activity_t *r,fw_radio_state_t next,uint64_t now) {
    if(now>=r->last_us){r->state_us[r->state]+=now-r->last_us;r->last_us=now;}
    r->state=next;
}

void fw_radio_complete(fw_completion_queue_t *q,const fw_radio_completion_t *c) {
    if(q->count==FW_COMPLETION_QUEUE){q->overflows++;return;}
    q->frames[(q->head+q->count)%FW_COMPLETION_QUEUE]=*c;q->count++;
}
fw_status_t fw_radio_completion_pop(fw_completion_queue_t *q,fw_radio_completion_t *out) {
    if(!q||!out)return FW_E_ARG;
    if(!q->count)return FW_NO_DATA;
    *out=q->frames[q->head];q->head=(q->head+1)%FW_COMPLETION_QUEUE;q->count--;return FW_OK;
}
