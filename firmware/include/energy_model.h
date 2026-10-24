#ifndef FW_ENERGY_MODEL_H
#define FW_ENERGY_MODEL_H
#include "power_policy.h"
#include "radio_link.h"
#include "bmi270_min.h"
typedef struct {
    const char *profile_id;
    double mcu_w[FW_POWER_STATES],sensor_w[BMI270_SENSOR_POWER_STATES],radio_w[FW_RADIO_STATES];
    uint8_t calibrated;
} fw_energy_profile_t;
typedef struct { double mcu_j,sensor_j,radio_j,total_j; } fw_energy_result_t;
extern const fw_energy_profile_t fw_synthetic_energy_profile;
/* Datasheet typical suspend/deep-sleep anchors; active MCU/radio synthetic. */
extern const fw_energy_profile_t fw_datasheet_sleep_energy_profile;
fw_status_t fw_energy_estimate(const fw_energy_profile_t *profile,
    const uint64_t mcu_us[FW_POWER_STATES],const uint64_t sensor_us[BMI270_SENSOR_POWER_STATES],
    const uint64_t radio_us[FW_RADIO_STATES],fw_energy_result_t *out);
#endif
