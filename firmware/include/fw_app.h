#ifndef FW_APP_H
#define FW_APP_H
#include <stdint.h>
#include "bmi270_min.h"
#include "nebulaedge_features.h"
#include "fw_protobuf.h"
#include "device_clock.h"
#include "mcu_policy.h"
typedef fw_status_t (*fw_infer_fn)(const float feats[FEATURES_COUNT],
                                    uint8_t *fault_class,float *severity);
typedef fw_status_t (*fw_infer_ctx_fn)(void *context,const float feats[FEATURES_COUNT],
    float fs_hz,float rpm,uint8_t *fault_class,float *severity,float probabilities[4],uint32_t *n_classes);
/* All settings are active MCU settings; sensor fields become I2C writes.
 * Zero acc/gyr ODR defaults to 400Hz for compatibility with v0.1.
 * 'fs_hz' must equal configured accelerometer ODR (or be zero to derive it).
 * send_interval_ms only throttles RAW sample publication, not acquisition.
 * version 0 is permitted only for initial boot config. */
typedef struct {
    fw_mcu_policy_t policy;
    uint16_t node_id;
    uint16_t acc_range_g;
    uint16_t gyr_range_dps;
    float fs_hz;
    float rpm;
    uint8_t stream_samples;
    uint8_t storage_ready; /* Platform capability, never set by remote Config. */
    fw_infer_fn infer;
    fw_infer_ctx_fn infer_with_context;void *infer_context;uint32_t model_version;
    uint16_t acc_odr_x10;
    uint16_t gyr_odr_x10;
    uint8_t acc_avg;
    uint8_t features_mode; /* 0 default on, 1 on, 2 off */
    uint32_t send_interval_ms; /* 0: every acquired sample */
    uint32_t config_version;
    uint8_t wire_format; /* default: original typed protobuf; legacy is explicit */
    char device_id[FW_DEVICE_ID_MAX+1];
} fw_config_t;
typedef struct {
    fw_mcu_runtime_t controller;
    features_context_t dsp;
    fw_clock_t clock;
    bmi270_sample_t last_sample;
    fw_config_t cfg;
    bmi270_dev_t imu;
    int16_t window[FEATURES_WINDOW_SIZE]; /* Raw accelerometer X counts: 4 KB, not 8. */
    float window_scale;                    /* m/s^2 per count of the whole window. */
    float features[FEATURES_COUNT];
    uint32_t window_fill,sample_seq,packets_ok,i2c_failures,no_data;
    uint32_t emitted_windows,emit_failures,last_window_cycles;
    uint32_t last_read_cycles,config_cycles,config_applied,config_rejected;
    uint32_t last_sample_sent_us;
    uint8_t has_sent_sample,last_fault_class;
    float last_severity,last_probabilities[4];uint32_t last_n_classes;
    uint32_t inference_count,inference_failures,last_inference_cycles;
} fw_app_t;
fw_status_t fw_app_init(fw_app_t *app,const fw_config_t *cfg);
fw_status_t fw_app_step(fw_app_t *app);
/* Changes active settings at runtime; stale versions rejected. Incomplete I2C
 * reconfiguration invalidates sensor until reset/re-init. Resets feature
 * window on changes to sensor settings or RPM to avoid mixed windows. */
fw_status_t fw_app_reconfigure(fw_app_t *app,const fw_config_t *cfg);
uint32_t fw_app_sample_period_us(const fw_app_t *app);
#endif
