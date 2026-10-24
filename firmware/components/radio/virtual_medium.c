#include <string.h>
#include "virtual_medium.h"
/* Explicit uncalibrated single-channel CSMA/CA-inspired profile. No claim of
 * a complete IEEE 802.11 PHY/DCF implementation or ns-3 equivalence. */
vm_profile_t vm_default_profile(void) {
    vm_profile_t p={9,34,16,20,24,80,6,34,15,1023};return p;
}
static uint32_t random32(vm_actor_t *a) {
    a->rng=a->rng*1664525u+1013904223u;
    /* Mix high bits into power-of-two contention windows. Using raw LCG low
     * bits can lock independent stations into repeated identical backoffs. */
    uint32_t x=a->rng;x^=x>>16;x*=0x7feb352du;x^=x>>15;x*=0x846ca68bu;x^=x>>16;return x;
}
void vm_init(virtual_medium_t *m,unsigned actors,uint32_t seed) {
    memset(m,0,sizeof(*m));m->profile=vm_default_profile();m->count=actors<=VM_ACTORS?actors:VM_ACTORS;m->max_retries=3;
    for(unsigned i=0;i<m->count;i++){m->actor[i].rng=seed+0x9e3779b9u*(i+1);m->actor[i].due_us=VM_NEVER;}
    m->air_due_us=VM_NEVER;
}
uint64_t vm_airtime_us(const virtual_medium_t *m,size_t n) {
    uint64_t bits=((uint64_t)n+m->profile.mac_bytes)*8;
    return m->profile.preamble_us+(bits+m->profile.rate_mbps-1)/m->profile.rate_mbps;
}
uint64_t vm_actor_airtime_us(const virtual_medium_t *m,unsigned i,size_t n) {
    unsigned rate=m->actor[i].rate_mbps?m->actor[i].rate_mbps:m->profile.rate_mbps;
    uint64_t bits=((uint64_t)n+m->profile.mac_bytes)*8;
    return m->profile.preamble_us+(bits+rate-1)/rate;
}
static int hidden_eligible(const virtual_medium_t *m,unsigned i) {
    return m->tx_mask&&m->air_phase==1&&!(m->tx_mask&(UINT64_C(1)<<i))&&
        (m->actor[i].hidden_from&m->tx_mask)==m->tx_mask;
}
uint64_t vm_next_event(const virtual_medium_t *m) {
    uint64_t next=m->air_due_us;
    for(unsigned i=0;i<m->count;i++)if((!m->tx_mask||hidden_eligible(m,i))&&m->actor[i].due_us<next)next=m->actor[i].due_us;
    return next;
}
static unsigned loss(unsigned global,unsigned local){return 1000-((1000-global)*(1000-local))/1000;}
static void finish_actor(virtual_medium_t *m,const vm_callbacks_t *cb,void *ctx,unsigned i,uint64_t now) {
    vm_actor_t *a=&m->actor[i];fw_radio_frame_t *f=cb->head(ctx,i);
    if(!f){a->phase=0;a->due_us=VM_NEVER;return;}
    if(a->result==VM_SUCCESS) {
        cb->event(ctx,i,f,VM_SUCCESS,f->no_ack?"BROADCAST_DONE":"MAC_ACK",now);
        cb->complete(ctx,i,f,FW_OK,VM_SUCCESS,now);a->phase=0;a->due_us=VM_NEVER;
        cb->state(ctx,i,FW_RADIO_IDLE,now);return;
    }
    f->tries++;
    int expired=f->deadline_us&&now>=f->deadline_us;
    if(f->tries>m->max_retries||expired||f->no_ack) {
        vm_reason_t reason=expired?VM_EXPIRED:a->result;
        a->drops++;a->expired+=expired;
        cb->event(ctx,i,f,reason,expired?"DEADLINE":"RETRY_DROP",now);
        cb->complete(ctx,i,f,expired?FW_E_TIMEOUT:FW_E_IO,reason,now);
        a->phase=0;a->due_us=VM_NEVER;cb->state(ctx,i,FW_RADIO_IDLE,now);
    } else {
        a->retries++;
        uint32_t cw=2u*((uint32_t)a->cw+1u)-1u;
        a->cw=(uint16_t)(cw>m->profile.cw_max?m->profile.cw_max:cw);
        a->slots=(uint16_t)(random32(a)%((uint32_t)a->cw+1));
        a->phase=1;a->due_us=now+m->profile.difs_us;
        cb->event(ctx,i,f,a->result,"RETRY",now);cb->state(ctx,i,FW_RADIO_BACKOFF,now);
    }
}
static uint64_t contend(virtual_medium_t *m,const vm_callbacks_t *cb,void *ctx,uint64_t now,int hidden_only) {
    uint64_t contenders=0;
    for(unsigned i=0;i<m->count;i++) {
        if(hidden_only&&!hidden_eligible(m,i))continue;
        vm_actor_t *a=&m->actor[i];fw_radio_frame_t *f=cb->head(ctx,i);
        if(!f){a->phase=0;a->due_us=VM_NEVER;continue;}
        if(f->deadline_us&&now>=f->deadline_us) {
            a->drops++;a->expired++;cb->event(ctx,i,f,VM_EXPIRED,"DEADLINE",now);
            cb->complete(ctx,i,f,FW_E_TIMEOUT,VM_EXPIRED,now);a->phase=0;a->due_us=VM_NEVER;continue;
        }
        if(!cb->enabled(ctx,i)){a->due_us=VM_NEVER;continue;}
        if(!a->phase||a->packet_id!=f->packet_id) {
            a->packet_id=f->packet_id;a->cw=m->profile.cw_min;
            a->slots=(uint16_t)(random32(a)%((uint32_t)a->cw+1));a->phase=1;
            a->due_us=now+m->profile.difs_us;cb->state(ctx,i,FW_RADIO_CCA,now);
        } else if(a->due_us==VM_NEVER)a->due_us=now+m->profile.difs_us;
        if(now<a->due_us)continue;
        if(!a->slots)contenders|=UINT64_C(1)<<i;
        else {a->slots--;a->due_us=now+m->profile.slot_us;cb->state(ctx,i,FW_RADIO_BACKOFF,now);}
    }
    return contenders;
}
static void start(virtual_medium_t *m,const vm_callbacks_t *cb,void *ctx,uint64_t contenders,uint64_t now) {
    m->tx_mask|=contenders;m->air_phase=1;
    uint64_t end=m->air_due_us==VM_NEVER?now:m->air_due_us;
    for(unsigned i=0;i<m->count;i++) {
        vm_actor_t *a=&m->actor[i];
        if(contenders&(UINT64_C(1)<<i)) {
            fw_radio_frame_t *f=cb->head(ctx,i);a->attempts++;a->due_us=VM_NEVER;
            uint64_t t=now+vm_actor_airtime_us(m,i,f->len);if(t>end)end=t;
            cb->event(ctx,i,f,VM_SUCCESS,"TX_START",now);cb->state(ctx,i,FW_RADIO_TX,now);
        } else if(!hidden_eligible(m,i))a->due_us=VM_NEVER;
    }
    m->air_due_us=end;
}
static void idle(virtual_medium_t *m,uint64_t now) {
    m->tx_mask=0;m->air_due_us=VM_NEVER;
    for(unsigned i=0;i<m->count;i++)if(m->actor[i].phase)m->actor[i].due_us=now+m->profile.difs_us;
}
void vm_step(virtual_medium_t *m,const vm_callbacks_t *cb,void *ctx,uint64_t now) {
    if(now<m->last_us)return;
    if(m->tx_mask)m->busy_us+=now-m->last_us;
    m->last_us=now;
    if(m->tx_mask) {
        if(now<m->air_due_us) {
            uint64_t hidden=contend(m,cb,ctx,now,1);
            if(hidden)start(m,cb,ctx,hidden,now);
            return;
        }
        if(m->air_phase==1) {
            /* Hidden transmissions that overlap collide at the common AP.
             * Grouped collision occupancy ends at the latest data end. */
            int collision=(m->tx_mask&(m->tx_mask-1))!=0;
            uint64_t broadcasts=0;
            for(unsigned i=0;i<m->count;i++)if(m->tx_mask&(UINT64_C(1)<<i)) {
                vm_actor_t *a=&m->actor[i];fw_radio_frame_t *f=cb->head(ctx,i);
                if(!f){a->result=VM_OFFLINE;continue;}
                if(collision){a->result=VM_COLLISION;a->collisions++;cb->event(ctx,i,f,VM_COLLISION,"COLLISION",now);}
                else if(random32(a)%1000u<loss(m->loss_per_mille,a->loss_per_mille)){a->result=VM_PHY_ERROR;a->phy_errors++;cb->event(ctx,i,f,VM_PHY_ERROR,"PHY_ERROR",now);}
                else {
                    fw_status_t st=cb->receive(ctx,i,f,now);
                    if(st!=FW_OK){a->result=VM_RX_BUSY;a->receiver_busy++;cb->event(ctx,i,f,VM_RX_BUSY,"RX_UNAVAILABLE",now);}
                    else {
                        if(f->delivered_once)a->duplicates++;else {f->delivered_once=1;f->delivered_us=now;cb->event(ctx,i,f,VM_SUCCESS,"RX_DELIVERY",now);}
                        if(!f->no_ack&&random32(a)%1000u<loss(m->ack_loss_per_mille,a->ack_loss_per_mille)){a->result=VM_ACK_LOST;a->ack_losses++;cb->event(ctx,i,f,VM_ACK_LOST,"ACK_LOST",now);}
                        else a->result=VM_SUCCESS;
                    }
                }
                if(f->no_ack)broadcasts|=UINT64_C(1)<<i;else cb->state(ctx,i,FW_RADIO_WAIT_ACK,now);
            }
            for(unsigned i=0;i<m->count;i++)if(broadcasts&(UINT64_C(1)<<i))finish_actor(m,cb,ctx,i,now);
            m->tx_mask&=~broadcasts;
            if(!m->tx_mask){idle(m,now);return;}
            m->air_phase=2;m->air_due_us=now+m->profile.sifs_us+m->profile.ack_us;
            for(unsigned i=0;i<m->count;i++)if((m->tx_mask&(UINT64_C(1)<<i))&&m->actor[i].result!=VM_SUCCESS)
                m->air_due_us=now+m->profile.ack_timeout_us;
            return;
        }
        uint64_t done=m->tx_mask;
        idle(m,now);
        for(unsigned i=0;i<m->count;i++)if(done&(UINT64_C(1)<<i))finish_actor(m,cb,ctx,i,now);
        for(unsigned i=0;i<m->count;i++)if(m->actor[i].phase)m->actor[i].due_us=now+m->profile.difs_us;
    }
    uint64_t contenders=contend(m,cb,ctx,now,0);
    if(contenders)start(m,cb,ctx,contenders,now);
}
