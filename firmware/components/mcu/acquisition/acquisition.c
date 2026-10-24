#include "acquisition.h"
void fw_acquisition_reset(fw_acquisition_t *s,uint64_t next_us) {
    s->next_us=next_us;s->previous_id=0;
}
fw_status_t fw_tick(fw_app_t *app,fw_acquisition_t *s,uint64_t now,
                    uint64_t id,uint64_t commit) {
    if(!app||!s||!s->period_us)return FW_E_ARG;
    if(now<s->next_us)return FW_NO_DATA;
    if(now-s->next_us>=s->period_us)s->overruns+=(now-s->next_us)/s->period_us;
    s->next_us=now+s->period_us;
    if(s->previous_id&&id!=s->previous_id) {
        uint64_t expected=10000000u/app->cfg.acc_odr_x10;
        if(id!=s->previous_id+1||commit-s->previous_commit_us!=expected) {
            app->window_fill=0;s->invalid_windows++;
        }
    }
    uint32_t seq=app->sample_seq;
    fw_status_t st=fw_app_step(app);
    if(app->sample_seq!=seq) {s->previous_id=id;s->previous_commit_us=commit;}
    return st;
}
