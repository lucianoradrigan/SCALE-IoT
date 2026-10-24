#ifndef FW_CONTROL_H
#define FW_CONTROL_H
#include "fw_app.h"
/* Independent versioned command; physical input is a proposed MMIO mailbox.
 * No SDK, BLE, Wi-Fi, MQTT or protobuf code is linked into this binary. */
typedef struct {
    uint32_t version;
    uint16_t acc_odr_x10;
    uint16_t gyr_odr_x10;
    uint16_t acc_range_g;
    uint16_t gyr_range_dps;
    uint8_t acc_avg;
    uint8_t stream_samples;
    uint8_t features_mode;
    uint32_t rpm_milli;
    uint32_t send_interval_ms;
} fw_control_cmd_t;
typedef struct {uint32_t last_seq;} fw_control_state_t;
fw_status_t fw_control_apply(fw_app_t *app,const fw_control_cmd_t *cmd);
/* regs points to MMIO word 0x300, not to peripheral base 0x40000000.
 * Host tests call this on a volatile array; target uses the MMIO wrapper. */
fw_status_t fw_control_poll_regs(fw_control_state_t *state,fw_app_t *app,
                                 volatile uint32_t *regs);
fw_status_t fw_control_poll_mmio(fw_control_state_t *state,fw_app_t *app);
#endif
