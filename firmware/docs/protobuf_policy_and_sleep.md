# Current communication extension

McuPolicy version 2 adds LIVE / SD_ONLY / STORE_FORWARD and upload timing/batch
fields. ACK now advertises support 2; version 1 LIVE messages remain valid.
See [store-and-forward coordinator](store_forward_coordinator.md). The original
version-1 sleep contract below remains supported.

# Remote MCU policy and coordinated node sleep

## Wire contract

`contracts/mcu_policy.proto` is an isolated, wire-compatible extension; the original
repository and `reference/schema_orig.proto` are unchanged. Its package name
avoids descriptor collisions with the original gateway schema. Config fields
1–19 and ConfigAck fields 1–5 retain their meanings. The new fields are:

| Message / field | Meaning |
|---|---|
| Config.mcu_policy (20) | Present: apply a complete policy snapshot, version 1 |
| ConfigAck.mcu_policy_active (6) | Actual current policy, including on rejection |
| ConfigAck.config_version_active (7) | Actual active config version |
| ConfigAck.policy_supported_version (8) | 1 confirms extension support |

The nested policy selects telemetry RAW=1, INFERENCE=2 or BOTH=3; operation
CONTINUOUS=0 or DUTY_CYCLED=1; cycles per wake; sleep seconds; maximum active
milliseconds; every-N-window and minimum-time inference cadence; and optional
feature diagnostics. Version must equal 1. Telemetry zero is not a remote reset
to legacy behavior. In duty mode cycles, sleep time and active budget must be
positive. Old top-level sleep fields may be omitted or agree with the policy;
conflicting nonzero fields are rejected. Raw publication uses the original
`send_interval_s`; ODR and inference cadence stay independent.

This is a full Config snapshot: supply identity, newer config version, valid
accelerometer sampling and gyro sensitivity. Inference/BOTH additionally require
`model_version` matching the resident model and `infer_source=2`. MQTT transport
uses `protocol_conf=0`; telemetry selection does not require pretending that
transport and local inference are the same policy. The original protocol 4
compatibility behavior remains supported.

MCU C code decodes, validates, applies and produces the ACK. Policy application
uses the same `fw_mcu_configure` entry point as local callers. A duplicate
explicit configuration must match the normalized stored command and policy;
it acknowledges without resetting acquisition. Stale versions, unavailable
models, unsupported policy versions, invalid budgets and conflicting sleep
settings cannot replace the active configuration. Parser-malformed messages
(wrong wire types, invalid enum encodings, truncated nested length, or duplicate
nested policy fields) are discarded without a trustworthy ACK. Unknown optional
fields are skipped. Maximum inbound Config is 512 bytes; encoder/ACK bound is
256 bytes; nested depth is fixed, without allocation.

Omitting the extension preserves an already selected explicit policy. An old
Config can update sensor settings but cannot erase or change that policy's sleep
schedule by omission. A legacy firmware can ignore unknown fields and report
`applied=true`: the gateway helper therefore also requires support version 1
and checks the active config version. Supply `expected_policy` to `decode_ack`
to compare the complete returned policy as well. The unmodified original
DataCodec still decodes the compatible ACK fields and existing data/results.

## Gateway use

Bindings are in `tools/mqtt_bridge/mcu_policy_pb2.py`; `tools/mqtt_bridge/policy_config.py` builds the
message and verifies acknowledgements. No DSP or model inference runs there.
For example, create BOTH telemetry, two complete result cycles, then 30 s sleep:

```sh
/home/seven/asl/.venv/bin/python tools/mqtt_bridge/policy_config.py \
  --id virtual-1 --version 2 --telemetry both --operation duty \
  --cycles 2 --sleep-s 30 --max-awake-ms 10000 \
  --odr 1600 --gyro 500 --model-version 1 --send-interval-s 1 \
  --output /tmp/virtual-1-config.pb
```

Publish those bytes, unchanged and optionally retained, on
`/topic/nebulaedge/virtual-1/config` when a physical MQTT bridge is available.
The ACK topic is `/topic/nebulaedge/virtual-1/config/ack`. For a continuous raw
policy use `--telemetry raw --operation continuous` and a newer version.
The repository's existing gateway/database is untouched; use this isolated
helper rather than expecting its original UI to expose the added fields.
`make policy-bindings PYTHON=...` regenerates both C field constants and Python
bindings offline. The documented small descriptor generator supports this flat
schema only; Python serialization uses the standard protobuf runtime.

Sleeping nodes receive retained changes after wake, association and MQTT
subscription. After SUBACK an explicit-policy node has up to 20 ms of host
control synchronization before resuming producers; receiving Config ends the
wait early. This bounded scheduling guard prevents immediate raw-cycle sleep
from starving a new retained command. It is an uncalibrated host setting, not a
measured Wi-Fi timing constant. Config ACK admission precedes resumed producers.

## Coordinated MCU, BMI270 and radio sleep

The portable driver now implements `bmi270_min_suspend`:

1. Write PWR_CTRL (0x7d) = 0: disable accelerometer, gyro, auxiliary and temperature engines.
2. Write PWR_CONF (0x7c) = 1: enable advanced power save.
3. Read back both registers and verify the engine/APS bits.
4. Only after success, mark the driver suspended and allow MCU sleep.

The host lifecycle first drains admitted transport work and emits its sleep
notice, then calls this driver sequence, persists the CRC checkpoint, settles
and sleeps. A failed suspend transaction delays sleep and retries after 10 ms;
eight consecutive failures enter FAULT instead of assuming low current. The
existing transport drain timeout remains explicit and observable.

Sensor DRDY is cleared when engines stop. Neither accelerometer nor gyro commits
new register data during suspend. The external physical regressor continues,
because the environment does not stop when a device sleeps. During MCU SLEEP
the host scheduler does not run its firmware; acquisition, DSP, inference,
publication and I2C operation counters remain unchanged. The radio is asleep.
Independent state-duration counters continue accumulating elapsed virtual time.
Wake restores the CRC-retained policy, reinitializes sensor settings and waits
for fresh sensor data before conversion and processing.

This implements MCU/sensor sleep in the testbench. The ESP32-S3 functional
fixture still has a transactional virtual BMI and continuous mode; recompiling
it does not demonstrate physical I2C, NVS, Wi-Fi or board deep sleep. The
simplified BMI initialization omits Bosch config upload and physical bus/settle
delays. A physical port must implement those timing constraints before using
this suspend sequence on hardware. No FPGA deployment is added here.

## Energy model and provenance

Previously sensor counters treated all engines-off time as suspend. Now they
distinguish five states: suspend, accel, gyro, both and configuration. Engines
off with APS=0 is configuration mode; engines off with APS=1 is suspend.

The original deliberately synthetic profile remains available. The optional
`fw_datasheet_sleep_energy_profile` and matching
`contracts/energy_profile_datasheet_sleep.json` provide reference anchors:

| Component / state | Typical reference current | Model voltage / conditions |
|---|---|---|
| ESP32-S3 deep sleep | 7 µA | Assumed 3.3 V; RTC memory retained, RTC peripherals and ULP off |
| BMI270 suspend | 3.5 µA | 1.8 V, 25 °C; engines off, APS enabled |
| BMI270 configuration | 120 µA | 1.8 V; engines off, APS disabled |

Sources: [Espressif ESP32-S3 datasheet v2.2, table 5-10](https://documentation.espressif.com/esp32_s3_datasheet_en.pdf)
and [Bosch BMI270 datasheet rev. 1.6, tables 2 and 6](https://www.bosch-sensortec.com/media/boschsensortec/downloads/datasheets/bst-bmi270-ds000.pdf),
accessed 2026-10-22. Sensor normal-state anchors and all assumptions are recorded
in the JSON. Wi-Fi is part of the ESP32 chip, so radio sleep adds zero in this
profile; its off-state contribution is already included in the chip current.
The modeled sleep-only sum at these two rail voltages is 29.4 µW. This is an
arithmetic reference estimate, not a measured node or board value.

Active MCU/radio and wake power remain synthetic, `calibrated=false`. Regulator,
LED, pull-up, flash/PSRAM, board leakage and physical transition costs are not
fitted. Calibration still requires current traces from a specified real board.
Estimated logical node energy is separate from the shared physical Wi-Fi bridge
and the FPGA's actual consumption; putting an emulated node to sleep does not
establish a physical FPGA current measurement.

## Executed verification

`tests/test_proto_policy.c` checks versions, duplicate idempotence, errors, node
isolation, remote ACK-before-sleep, verified power registers, no MCU/I2C/model
work while asleep, retained wake updates, failed suspend, exact per-block sleep
durations and the analytical sleep energy equation. Its model callback is a
labeled stub. `tests/test_proto_policy.py` uses generated protobuf messages for
all six telemetry/operation combinations through virtual QoS1 MQTT and verifies
native C ACKs, original-schema compatibility and negative responses.
`tests/test_ml.c` additionally sends retained policy protobuf to three nodes and
runs their actual trained TFLM model in continuous and duty-cycled modes.

`make policy-sleep-scenario` writes `results/policy_sleep_scenario.csv` for four
independent raw nodes with continuous and duty-cycled policies. Every energy
row identifies the uncalibrated hybrid profile; these are simulated estimates.
Logs: `results/protobuf_sleep_full_tests.log`,
`results/protobuf_sleep_sanitizers.log` and
`results/protobuf_sleep_esp32_build.log`.
