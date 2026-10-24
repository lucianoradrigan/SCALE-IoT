# Standalone physical inertial C model

Files: components/signal_source/inertial_regressor.h/.c. No register addresses, I2C APIs, sensor ODR or measurement ranges appear in this module. Each node owns its seed, six residual states, time, phase inputs and output vector.

Output units BEFORE sensor quantization:

* acc_ug[3]: X/Y/Z specific acceleration in micro-g; 1000000 represents 1g before sensor quantization.
* gyr_udps[3]: X/Y/Z angular rate in micro-degrees/second; 125000000 means 125 degrees/second.

Profiles:

1. INERTIAL_AR1: per-axis residual `r = trunc(r * ar_q15 / 32768) + innovation`; LCG seed evolves once per axis per physical step. Bounds and truncation are explicit, with int64 intermediates and int32 saturation.
2. INERTIAL_VIBRATION (default): residual + bias + fundamental and second harmonic, with six different axis amplitudes and phase offsets. Defaults: 30 Hz rotor, fixed gravity bias along Z, 125-us physical cadence. This is a synthetic vibration fixture, not a full rigid-body orientation or trained industrial machine model.
3. INERTIAL_TRACE: strictly increasing physical-unit timestamped samples; linear interpolation rounded halfway away from zero, then hold last sample after trace end. Trace storage is caller-owned immutable memory and can be shared; mutable node interpolation state is private. Example traces are synthetic, not recorded measurements.

`inertial_regressor_init` validates config before changing state. Physical cadence is configurable. `sensor_set_regressor` installs a config at the sensor's current virtual time; changing sensor registers or reading I2C does not advance or reset this physical model. Installing a new physical trace/profile intentionally starts that model's local time from zero.

Vibration validation requires the physical source sample rate to exceed the second-harmonic Nyquist requirement. Sensor ODR can still undersample the source: no calibrated antialias/filter response is asserted. AR parity is exact against the independent Python integer oracle across 180000 channel outputs; libm harmonic reproducibility across different CPU/libm implementations is not claimed bit-exact.

The sensor subsequently performs `acc_raw=saturate_i16(acc_ug*32768/(1000000*range_g))` and `gyr_raw=saturate_i16(gyr_udps*32768/(1000000*range_dps))`, truncating integer division toward zero. All six words are exposed as actual little-endian uint8 register bytes. MCU conversion is exclusively in bmi270_min.c and retains the original scale factors.

Micro-unit resolution is finer than the BMI270 output step in the supported ranges, avoiding the artificial multi-count jumps that a milli-g-only physical source would cause. Physical source output uses signed int32 micro-units; larger values saturate explicitly.

## Data basis

The public default is explicitly `inertial_synthetic_config()`. No measured data or fitted coefficient set was used. Parameters and their actual basis are recorded in regressor_provenance.json, and scenario output labels the physical signal SYNTHETIC_NOT_FITTED. `inertial_default_config()` is a compatibility alias, not a trained-model API. Complete nominal range/sensitivity coverage is documented in ../docs/regressor_data_and_bmi270.md and implemented in C in bmi270_profile.c.
