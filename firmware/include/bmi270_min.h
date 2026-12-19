#ifndef BMI270_MIN_H
#define BMI270_MIN_H
#include <stdint.h>
#include "fw_hal.h"
#define BMI270_ADDR 0x68u
#define BMI270_CHIP_ID 0x24u
#define BMI270_REG_CHIP_ID 0x00u
#define BMI270_REG_STATUS 0x03u
#define BMI270_REG_DATA 0x0Cu
#define BMI270_SENSOR_POWER_STATES 5u
#define BMI270_SENSOR_SUSPEND 0u
#define BMI270_SENSOR_CONFIGURATION 4u
#define BMI270_REG_INIT_STATUS 0x21u
#define BMI270_STATUS_ACC_READY 0x80u
#define BMI270_STATUS_GYR_READY 0x40u
/* ODR in tenths of Hz: 125 means 12.5Hz, 4000 means 400Hz. */
typedef struct {
    uint16_t acc_odr_x10;   /* 125,250,500,1000,2000,4000,8000,16000 */
    uint16_t gyr_odr_x10;   /* 250..32000 from the supported ODR set; gyro excludes 12.5 Hz */
    uint16_t acc_range_g;   /* 2,4,8,16 */
    uint16_t gyr_range_dps; /* 125,250,500,1000,2000 */
    uint8_t acc_avg;        /* 0,2,4,8,16,32,64,128 (modeled register field) */
} bmi270_settings_t;
typedef struct {
    int16_t acc_raw[3];
    int16_t gyr_raw[3];
    float acc_ms2[3];
    float gyr_rads[3];
} bmi270_sample_t;
typedef struct {
    bmi270_settings_t settings;
    uint16_t acc_range_g;   /* compatibility for conversion */
    uint16_t gyr_range_dps;
    uint8_t configured,gyro_ready_seen,suspended;
} bmi270_dev_t;
/* The virtual profile omits physical Bosch INIT_DATA upload. */
fw_status_t bmi270_min_init(bmi270_dev_t *dev,uint16_t acc_range_g,uint16_t gyr_range_dps);
fw_status_t bmi270_min_init_settings(bmi270_dev_t *dev,const bmi270_settings_t *settings);
fw_status_t bmi270_min_validate(const bmi270_settings_t *settings);
/* Reconfigures the BMI270 over I2C. On any I2C failure the driver is marked
 * unconfigured; partial hardware writes require a subsequent re-init. */
fw_status_t bmi270_min_reconfigure(bmi270_dev_t *dev,const bmi270_settings_t *settings);
/* Disable all sensor engines and enable advanced power save; verify registers
 * before declaring suspend. Physical port must supply Bosch bus delays. */
fw_status_t bmi270_min_suspend(bmi270_dev_t *dev);
fw_status_t bmi270_min_read(bmi270_dev_t *dev,bmi270_sample_t *out);
/* Physical units per raw count for the active range (m/s^2, rad/s). */
float bmi270_acc_scale(const bmi270_dev_t *dev);
float bmi270_gyr_scale(const bmi270_dev_t *dev);
#endif
