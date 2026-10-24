#include <limits.h>
#include "device_clock.h"
void fw_clock_sync(fw_clock_t *c,uint32_t epoch,uint64_t now,int retained) {
    if(c&&epoch&&!retained){c->epoch_s=epoch;c->anchor_us=now;c->synchronized=1;}
}
uint32_t fw_clock_epoch(const fw_clock_t *c,uint64_t now) {
    if(!c||!c->synchronized||now<c->anchor_us)return 0;
    uint64_t epoch=c->epoch_s+(now-c->anchor_us)/1000000u;
    return epoch>UINT32_MAX?UINT32_MAX:(uint32_t)epoch;
}
