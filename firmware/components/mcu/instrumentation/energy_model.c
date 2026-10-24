#include <math.h>
#include "energy_model.h"
/* Deliberately synthetic test parameters; no ESP32/BMI270 calibration claim. */
const fw_energy_profile_t fw_synthetic_energy_profile={
    "synthetic-v3-uncalibrated",{0.002,0.002,0.00002,0.003,0.002,0.001},
    {0.00001,0.0006,0.0008,0.001,0.0002},
    {0.010,0.012,0.012,0.100,0.040,0.040,0.00001,0.030,0.001},0
};
fw_status_t fw_energy_estimate(const fw_energy_profile_t *p,
    const uint64_t mcu[FW_POWER_STATES],const uint64_t sensor[BMI270_SENSOR_POWER_STATES],
    const uint64_t radio[FW_RADIO_STATES],fw_energy_result_t *out) {
    if(!p||!mcu||!sensor||!radio||!out)return FW_E_ARG;
    fw_energy_result_t r={0};
    for(unsigned i=0;i<BMI270_SENSOR_POWER_STATES;i++) {
        if(!isfinite(p->sensor_w[i])||p->sensor_w[i]<0)return FW_E_ARG;
        r.sensor_j+=p->sensor_w[i]*(double)sensor[i]/1e6;
    }
    for(unsigned i=0;i<FW_POWER_STATES;i++) {
        if(!isfinite(p->mcu_w[i])||p->mcu_w[i]<0)return FW_E_ARG;
        r.mcu_j+=p->mcu_w[i]*(double)mcu[i]/1e6;
    }
    for(unsigned i=0;i<FW_RADIO_STATES;i++) {
        if(!isfinite(p->radio_w[i])||p->radio_w[i]<0)return FW_E_ARG;
        r.radio_j+=p->radio_w[i]*(double)radio[i]/1e6;
    }
    r.total_j=r.mcu_j+r.sensor_j+r.radio_j;*out=r;return FW_OK;
}

/* Reference anchors only, not a measured board model. ESP32-S3 table 5-10:
 * 7 uA at assumed 3.3 V, RTC memory on, RTC peripherals/ULP off. BMI270
 * tables 2/6: 3.5 uA suspend, 120 uA configuration, at 1.8 V and 25 C.
 * Active MCU/radio terms remain synthetic. Wi-Fi is inside the ESP32 chip:
 * radio sleep adds zero to avoid charging the chip deep-sleep current twice. */
const fw_energy_profile_t fw_datasheet_sleep_energy_profile={
    "datasheet-sleep-v1-active-synthetic-uncalibrated",
    {0.002,0.002,3.3*7e-6,0.003,0.002,0.001},
    {1.8*3.5e-6,1.8*210e-6,1.8*600e-6,1.8*685e-6,1.8*120e-6},
    {0.010,0.012,0.012,0.100,0.040,0.040,0.0,0.030,0.001},0
};
