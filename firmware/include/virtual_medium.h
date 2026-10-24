#ifndef VIRTUAL_MEDIUM_H
#define VIRTUAL_MEDIUM_H
#include "radio_link.h"
#include "wifi_station.h"
#define VM_ACTORS (NEBULA_MAX_NODES+1u)
#define VM_NEVER UINT64_MAX
typedef enum { VM_SUCCESS,VM_COLLISION,VM_PHY_ERROR,VM_ACK_LOST,VM_RX_BUSY,VM_EXPIRED,VM_OFFLINE } vm_reason_t;
typedef struct {
    uint32_t slot_us,difs_us,sifs_us,preamble_us,ack_us,ack_timeout_us,rate_mbps,mac_bytes;
    uint16_t cw_min,cw_max;
} vm_profile_t;
typedef struct {
    uint32_t rng;uint16_t cw,slots;uint8_t phase;
    uint64_t due_us,packet_id;
    vm_reason_t result;
    uint64_t hidden_from;uint16_t rate_mbps,loss_per_mille,ack_loss_per_mille;
    uint64_t attempts,collisions,phy_errors,ack_losses,receiver_busy,retries,drops,expired,duplicates;
} vm_actor_t;
typedef struct {
    vm_profile_t profile;vm_actor_t actor[VM_ACTORS];
    unsigned count;uint64_t tx_mask;uint8_t air_phase;
    uint64_t air_due_us,busy_us,last_us;unsigned loss_per_mille,ack_loss_per_mille,max_retries;
} virtual_medium_t;
typedef struct {
    fw_radio_frame_t *(*head)(void *,unsigned);
    int (*enabled)(void *,unsigned);
    fw_status_t (*receive)(void *,unsigned,fw_radio_frame_t *,uint64_t);
    void (*state)(void *,unsigned,fw_radio_state_t,uint64_t);
    void (*event)(void *,unsigned,const fw_radio_frame_t *,vm_reason_t,const char *,uint64_t);
    void (*complete)(void *,unsigned,fw_radio_frame_t *,fw_status_t,vm_reason_t,uint64_t);
} vm_callbacks_t;
vm_profile_t vm_default_profile(void);
void vm_init(virtual_medium_t *m,unsigned actors,uint32_t seed);
uint64_t vm_airtime_us(const virtual_medium_t *m,size_t payload);
uint64_t vm_actor_airtime_us(const virtual_medium_t *,unsigned,size_t);
uint64_t vm_next_event(const virtual_medium_t *m);
void vm_step(virtual_medium_t *m,const vm_callbacks_t *cb,void *context,uint64_t now);
#endif
