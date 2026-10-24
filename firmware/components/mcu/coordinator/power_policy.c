#include "power_policy.h"
fw_timing_profile_t fw_timing_fast(void){fw_timing_profile_t t={1,0,0,0,1000,20000,FW_COUNT_MAC_RESULT};return t;}
fw_timing_profile_t fw_timing_original_mqtt(void) {
    /* Original main/app.h + protocols.c: 3 control copies, 50 ms spacing,
     * ACK_DRAIN=4000 ms, DEEP_SLEEP_SETTLE=3000 ms, SERVER_READY=5000 ms.
     * The bounded drain timeout is our explicit host failure policy. */
    fw_timing_profile_t t={3,50000,4000000,3000000,5000000,1000000,FW_COUNT_SEND_ADMISSION};return t;
}
fw_status_t fw_power_set_timing(fw_power_t *p,const fw_timing_profile_t *t) {
    if(!p||!t||!t->control_repeats||t->control_repeats>8||!t->drain_timeout_us||t->send_count>FW_COUNT_SEND_ADMISSION)return FW_E_ARG;
    p->timing=*t;return FW_OK;
}
void fw_power_account(fw_power_t *p,uint64_t now) {
    if(now>=p->last_us){p->state_us[p->state]+=now-p->last_us;p->last_us=now;}
}
void fw_power_transition(fw_power_t *p,fw_power_state_t next,uint64_t now) {
    fw_power_account(p,now);p->state=next;
}
fw_status_t fw_power_configure(fw_power_t *p,uint32_t sleep_s,uint32_t window,uint64_t now) {
    if(!p||sleep_s>86400||window>1000000)return FW_E_ARG;
    if(!p->timing.control_repeats)p->timing=fw_timing_fast();
    fw_power_transition(p,FW_POWER_ACTIVE,now);
    p->sleep_us=(uint64_t)sleep_s*1000000u;p->window_size=window?window:1;
    p->attempts=0;p->notice_sent=0;p->notice_copies=0;return FW_OK;
}
void fw_power_sent(fw_power_t *p,uint64_t now) {
    if(p->state!=FW_POWER_ACTIVE||!p->sleep_us)return;
    if(++p->attempts>=p->window_size) {
        fw_power_transition(p,FW_POWER_DRAIN,now);
        p->deadline_us=now+p->timing.drain_timeout_us;p->notice_sent=0;p->notice_copies=0;p->notice_due_us=now;
    }
}
