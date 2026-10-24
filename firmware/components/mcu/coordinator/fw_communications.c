#include <string.h>
#include "fw_communications.h"
void fw_communications_init(fw_communications_t *s,const fw_mcu_policy_t *p,uint64_t now) {
    memset(s,0,sizeof *s);s->next_us=now+(uint64_t)p->upload_interval_ms*1000;
}
void fw_communications_tick(fw_communications_t *s,const fw_mcu_policy_t *p,uint64_t now,
    uint32_t queued,int pending,int idle) {
    if(s->phase==FW_COMM_CAPTURE) {
        int due=p->communication==FW_COMM_LIVE||now>=s->next_us||
            (p->upload_threshold_records&&queued>=p->upload_threshold_records);
        if(p->communication!=FW_COMM_SD_ONLY&&queued&&due) {
            s->phase=FW_COMM_UPLOAD;s->remaining=queued;
            if(p->upload_max_records&&s->remaining>p->upload_max_records)s->remaining=p->upload_max_records;
            s->deadline_us=now+(uint64_t)(p->upload_window_ms?p->upload_window_ms:10000)*1000;s->windows++;
        }
    } else if((!s->remaining&&!pending&&idle)||now>=s->deadline_us) {
        if(now>=s->deadline_us&&s->remaining)s->timeouts++;
        s->phase=FW_COMM_CAPTURE;s->next_us=now+(uint64_t)p->upload_interval_ms*1000;
    }
}
void fw_communications_delivered(fw_communications_t *s) {
    if(s->remaining)s->remaining--;
    s->delivered++;
}
