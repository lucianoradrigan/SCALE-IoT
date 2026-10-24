#ifndef NEBULA_FW_COMMUNICATIONS_H
#define NEBULA_FW_COMMUNICATIONS_H
#include "mcu_policy.h"
typedef enum { FW_COMM_CAPTURE,FW_COMM_UPLOAD } fw_comm_phase_t;
typedef struct {
    fw_comm_phase_t phase;uint64_t next_us,deadline_us;
    uint32_t remaining,windows,timeouts,delivered;
} fw_communications_t;
void fw_communications_init(fw_communications_t *,const fw_mcu_policy_t *,uint64_t now);
void fw_communications_tick(fw_communications_t *,const fw_mcu_policy_t *,uint64_t now,
    uint32_t queued,int pending,int transport_idle);
void fw_communications_delivered(fw_communications_t *);
#endif
