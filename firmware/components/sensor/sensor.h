#ifndef HOST_SENSOR_H
#define HOST_SENSOR_H
#include "fw_hal.h"
#include "bmi270_min.h"
#include "inertial_regressor.h"
typedef inertial_regressor_t regressor_t;
typedef struct {
    regressor_t physical;
    inertial_signal_t committed_physical;
    uint8_t regs[256],gyr_half_phase;
    uint64_t now, next_physical, next_acc, next_gyr, acc_id, gyr_id;
    uint64_t read_id, generated, committed, overwritten, reads, duplicates;
    uint64_t power_state_us[BMI270_SENSOR_POWER_STATES]; /* suspend, accel, gyro, both, configuration */
    uint64_t acc_commit_us, read_commit_us, last_read_id;
} sensor_t;

void sensor_init(sensor_t *s,uint32_t seed);
fw_status_t sensor_set_regressor(sensor_t *sensor,const inertial_config_t *config);
void sensor_advance(sensor_t *s,uint64_t until);
fw_status_t sensor_write(sensor_t *s,uint8_t reg,const uint8_t *p,size_t n);
fw_status_t sensor_read(sensor_t *s,uint8_t reg,uint8_t *p,size_t n);
#endif
