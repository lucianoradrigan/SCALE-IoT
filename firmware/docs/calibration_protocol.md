# Energy estimation and calibration

The new portable energy_model integrates `E=Σ(power_W × duration_us / 1e6)` separately for MCU, sensor and radio. MCU states are ACTIVE/DRAIN/SLEEP/WAKE/SETTLE/FAULT. Sensor states are suspended/accel/gyro/both/configuration. Radio states are idle/CCA/backoff/TX/ACK wait/RX/sleep/wake/disconnected. Within each block, state durations partition elapsed virtual time; the sum of independent block energies is node energy.

`components/mcu/instrumentation/energy_model.c` and `contracts/energy_profile.json` identify deliberately synthetic profile synthetic-v3-uncalibrated. No parameters are claimed to be measured ESP32/BMI270 values. Scenario CSV reports total and per-block Joules and labels every row UNCALIBRATED_ESTIMATE. Detailed MCU busy/idle/DSP execution cost is not modeled; downlink airtime and target RX state duration are now modeled, with uncalibrated profile parameters.

Before physical claims, record board/clock, supply/shunt/analyzer uncertainty, sensor profile and PHY/MCS/payload. Capture read/DSP/radio/idle/sleep/wake traces on 1–6 physical nodes. Fit calibration traces and evaluate held-out scenarios using MAE/RMSE/bias and latency quantiles. Keep any future FPGA/bridge physical power measurements separate from emulated-node estimates.


The optional `fw_datasheet_sleep_energy_profile` now anchors chip deep sleep and
BMI270 states to typical datasheet values. It is a hybrid, uncalibrated profile:
active MCU/radio values remain synthetic. Its assumptions and source conditions
are recorded in `contracts/energy_profile_datasheet_sleep.json`. Engine-disable with
APS off is charged as BMI configuration mode, not suspend. See
[protobuf policy and coordinated sleep](protobuf_policy_and_sleep.md) for the
register sequence, no-execution assertions and source citations. Do not compare
its total simulated energy directly with measured board power without fitting
active/wake/I2C/board overhead and validating held-out traces.
