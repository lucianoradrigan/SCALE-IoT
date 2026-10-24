#ifndef FW_CHECKPOINT_H
#define FW_CHECKPOINT_H
#include "config_service.h"
#define FW_CHECKPOINT_SIZE 256u
typedef struct {
    fw_mcu_policy_t policy;
    uint16_t node_id;uint8_t wire_format;char device_id[64];
    uint64_t saved_at_us,sleep_at_us,wake_at_us;
    fw_clock_t clock;fw_node_command_t command;fw_timing_profile_t timing;
} fw_checkpoint_t;
fw_status_t fw_checkpoint_encode(const fw_checkpoint_t *,uint8_t out[FW_CHECKPOINT_SIZE]);
fw_status_t fw_checkpoint_decode(fw_checkpoint_t *,const uint8_t *,size_t);
#endif
