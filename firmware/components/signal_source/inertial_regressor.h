#ifndef NEBULA_INERTIAL_REGRESSOR_H
#define NEBULA_INERTIAL_REGRESSOR_H
#include <stddef.h>
#include <stdint.h>
/* Physical units BEFORE sensor quantization: micro-g and micro-degree/second.
 * This model has no register addresses, sensor range, ODR or I2C dependency. */
typedef struct { int32_t acc_ug[3],gyr_udps[3]; } inertial_signal_t;
typedef struct { uint64_t time_us;inertial_signal_t signal; } inertial_trace_point_t;
typedef enum { INERTIAL_AR1,INERTIAL_VIBRATION,INERTIAL_TRACE } inertial_profile_t;
typedef struct {
    inertial_profile_t profile;
    uint32_t seed,period_us;
    uint16_t ar_q15;
    int32_t bias[6],innovation[6],amplitude[6],white_noise[6];
    double rotor_hz;
    const inertial_trace_point_t *trace;
    size_t trace_count;
} inertial_config_t;
typedef struct {
    inertial_config_t config;
    uint32_t rng,noise_rng;uint64_t tick,time_us;
    int32_t residual[6];inertial_signal_t output;
    size_t trace_index;
} inertial_regressor_t;
/* Test parameters, NOT learned from a dataset or measured BMI270 traces. */
inertial_config_t inertial_synthetic_config(uint32_t seed);
inertial_config_t inertial_default_config(uint32_t seed); /* compatibility alias */
int inertial_regressor_init(inertial_regressor_t *state,const inertial_config_t *config);
int inertial_regressor_step(inertial_regressor_t *state);
const char *inertial_profile_origin(inertial_profile_t profile);
#endif
