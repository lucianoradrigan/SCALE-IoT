#ifndef BMI270_PROFILE_H
#define BMI270_PROFILE_H
#include <stdint.h>
/* Nominal transfer characteristics from Bosch BMI270 DS000 rev 1.6,
 * electrical tables 2/3, and ACC_RANGE/GYR_RANGE DATA register mappings.
 * Sensor gain error, offset, temperature and filter response are separate. */
typedef struct {
    uint16_t full_scale; /* g for accelerometer; degrees/s for gyro */
    uint8_t register_code;
    uint32_t sensitivity_num,sensitivity_den; /* exact nominal LSB/unit */
} bmi270_range_profile_t;
extern const bmi270_range_profile_t bmi270_acc_ranges[4];
extern const bmi270_range_profile_t bmi270_gyr_ranges[5];
const bmi270_range_profile_t *bmi270_acc_profile(uint16_t range_g);
const bmi270_range_profile_t *bmi270_gyr_profile(uint16_t range_dps);
/* physical_micro: micro-g or micro-degrees/s. Truncate toward zero, saturate
 * to signed int16, then expose little-endian bytes in the register bank. */
int16_t bmi270_quantize_micro(int32_t physical_micro,const bmi270_range_profile_t *profile);
double bmi270_sensitivity_lsb(const bmi270_range_profile_t *profile);
#endif
