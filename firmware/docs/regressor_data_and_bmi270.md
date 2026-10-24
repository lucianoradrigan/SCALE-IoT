# Physical data provenance and BMI270 range/sensitivity contract

## What data was actually used

No measured dataset was used to fit the current C physical generator. Its AR coefficient, harmonics, amplitudes, innovation bounds, seed and gravity orientation are deliberately chosen test parameters. The complete parameter-by-parameter basis is contracts/regressor_provenance.json. Default scenario rows now explicitly say SYNTHETIC_NOT_FITTED and training_dataset=NONE. Trace mode is replay/interpolation, not statistical training.

The supplied original ml/cwru.py is a loader for external CWRU parquet files and reads acc_x only; those raw files are not in this package. The original ml/synthetic.py contains a separate bearing-impact test generator. The current C model was not trained on CWRU, not fitted to that Python generator, and not fitted to recorded BMI270 measurements. We cannot infer calibrated gyro or cross-axis dynamics from an acceleration-X loader.

Measured data or an explicitly selected external dataset is required before claiming a data-fitted physical regressor. Useful input must identify units, timestamps/rate, available axes, source/machine/operating condition and recording boundaries for separate training/validation. A lack of gyro channels must remain explicit rather than being filled with fabricated measured labels.

## Sensor transfer specification used

Bosch BMI270 datasheet rev 1.6 (March 2026), electrical tables 2/3 and ACC_RANGE/GYR_RANGE DATA mappings:
https://www.bosch-sensortec.com/media/boschsensortec/downloads/datasheets/bst-bmi270-ds000.pdf

| Axis block | Full-scale | Nominal sensitivity | Range register code |
|---|---:|---:|---:|
| Acceleration | ±2 g | 16384 LSB/g | 0 |
| Acceleration | ±4 g | 8192 LSB/g | 1 |
| Acceleration | ±8 g | 4096 LSB/g | 2 |
| Acceleration | ±16 g | 2048 LSB/g | 3 |
| Gyro | ±125 °/s | 262.144 LSB/(°/s) | 4 |
| Gyro | ±250 °/s | 131.072 LSB/(°/s) | 3 |
| Gyro | ±500 °/s | 65.536 LSB/(°/s) | 2 |
| Gyro | ±1000 °/s | 32.768 LSB/(°/s) | 1 |
| Gyro | ±2000 °/s | 16.384 LSB/(°/s) | 0 |

The gyro register chapter uses rounded labels such as 16.4 LSB/(°/s), whereas electrical table 3 gives 16.384. The C profile uses the exact nominal rational transfer 32768/full_scale, matching that electrical table and the original MCU range conversion. These are nominal sensitivities; gain error, offset, temperature response and analog filtering are not calibrated by these numbers.

Range selection belongs to the C BMI270 transfer/register model, not to the physical dynamics. The physical source stays unchanged when firmware reconfigures the sensor over I2C. The sensor maps physical micro-units into signed int16 and saturates at -32768/+32767, then provides 12 little-endian binary bytes. The MCU converts them with its configured ranges into m/s²/rad/s and packs original protobuf.

`include/bmi270_profile.h` and `components/sensor/bmi270_profile.c` provide the read-only nominal C tables, range lookup, sensitivity query and micro-unit quantizer. The portable driver and sensor use the same range contract. Reserved range encodings are rejected by this functional profile before register mutation. This is a documented functional subset, not a claim about physical I2C NACK behavior on reserved settings.

## Executed coverage

`tests/test_bmi270_ranges.c` sweeps all 4×5=20 legal full-scale combinations with 9 physical input cases each: zero, fixed ±1g/±100°/s, half-scale, both full-scale endpoints and values just outside range. It independently checks published nominal sensitivity constants, configuration register codes, exact binary burst bytes, signed saturation and all six MCU physical-unit conversions. Total: 180 physical test cases. The default model does not need to produce unrealistically large vibration to exercise every selectable full-scale.

Commands: `make test` and `make range-sweep`. Generated artifact: results/bmi270_range_sensitivity.csv. Log: results/range_sensitivity_tests.log. These tests establish transfer/register correctness, not a fitted or physically calibrated vibration model.

The original external Config schema exposes gyro_sensibility as a gyro full-scale choice and uses a fixed ±8g accelerometer in main.c. Other accelerometer ranges are available through the reduced firmware settings/internal control API and produce actual I2C writes; no new field is silently inserted into original protobuf Config.
