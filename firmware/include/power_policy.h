#ifndef FW_POWER_POLICY_H
#define FW_POWER_POLICY_H
#include "fw_hal.h"
typedef enum { FW_POWER_ACTIVE,FW_POWER_DRAIN,FW_POWER_SLEEP,FW_POWER_WAKE,FW_POWER_SETTLE,FW_POWER_FAULT,FW_POWER_STATES } fw_power_state_t;
typedef enum { FW_COUNT_MAC_RESULT,FW_COUNT_SEND_ADMISSION } fw_send_count_t;
typedef struct {
    uint32_t control_repeats,control_spacing_us,ack_drain_us,settle_us,wake_us,drain_timeout_us;
    fw_send_count_t send_count;
} fw_timing_profile_t;
typedef struct {
    fw_power_state_t state;
    uint64_t last_us,state_us[FW_POWER_STATES],deadline_us,sleep_us;
    uint32_t window_size,attempts,wakes,drain_timeouts;
    uint8_t notice_sent;uint32_t notice_copies;
    uint64_t notice_due_us;
    fw_timing_profile_t timing;
} fw_power_t;
fw_timing_profile_t fw_timing_fast(void);
fw_timing_profile_t fw_timing_original_mqtt(void);
fw_status_t fw_power_set_timing(fw_power_t *p,const fw_timing_profile_t *timing);
fw_status_t fw_power_configure(fw_power_t *p,uint32_t sleep_s,uint32_t window,uint64_t now);
void fw_power_account(fw_power_t *p,uint64_t now);
void fw_power_sent(fw_power_t *p,uint64_t now);
void fw_power_transition(fw_power_t *p,fw_power_state_t next,uint64_t now);
#endif
