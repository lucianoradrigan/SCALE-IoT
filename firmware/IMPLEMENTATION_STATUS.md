# Firmware Lite implementation status

## Executable C integration reference — 2026-10-24

Added `examples/firmware_lite_demo.c` and `examples/README.md`. `make demo` builds/runs all six coordinator scenarios with two nodes using real protobuf configuration through the concentrator, binary sensor acquisition, original DSP, actual resident TFLM inference, private SPI SD models and simulated upstream completion. CLI selects mode, 1–32 nodes, virtual duration and optional withheld ACK. No Python or training environment is required to run this demo; the C executable links the existing C++ TFLM backend.

PASS: all six modes at two nodes/eight virtual seconds; RAW at 32 nodes; store-forward at four nodes with upstream ACK withheld (zero SD retirement). Runtime checks remain active in Release builds. Logs: `results/firmware_lite_demo*.log`. External receipt is explicitly simulated; no physical MQTT/Wi-Fi or FPGA validation is claimed. `all` resets between scenarios. Existing detailed suites were not rerun for this additive example.

## C repository reorganization — 2026-10-24

DONE: canonical root `firmware-lite/`; portable components grouped into signal source, sensor, MCU, radio, virtual SD and internal concentrator. Public C interfaces remain in `include/`. Native composition and ESP32-S3 integration are separate platform directories. No RTL implementation is included. Shared hardware/software contracts remain available for the separate hardware owner.

PRESERVED: the existing TFLM C++ adapter/runtime, trained model, Python training/verification tools and Python external MQTT bridge. These are explicit dependencies/auxiliaries, not presented as pure C. Original source trees are unchanged. The previous project name is a compatibility symlink. Previous build trees are archived, and native CMake was configured and rebuilt from scratch.

PASS after relocation:

- `make test policy-test store-forward-gateway-test gateway-test parity bridge-test PYTHON=/home/seven/asl/.venv/bin/python -j4`
- `make ml-test bridge-ml-test PYTHON=/home/seven/asl/.venv/bin/python ML_PYTHON=/home/seven/post_doc/paper_federative/.venv-tf/bin/python`
- `python3 tools/verify_sources.py`: 132 original repository files and 29 reduced v0.2 files byte-identical to ZIP inputs.
- Python source compilation for `tools`, `tests` and `ml`.

Logs: `results/repository_layout_tests.log` and `results/repository_layout_ml.log`. Tests cover binary sensor conversion, DSP/regressor parity, coordinator policies/sleep, persistence, SPI SD/store-forward, 32-node concentrator queues, four-node bidirectional MQTT stream integration and real trained inference. MQTT transport integration uses a local protocol fixture because this sandbox blocks TCP networking; no Mosquitto or physical Wi-Fi validation is claimed. ESP-IDF source paths were updated but its target was not rebuilt during this migration. Previous embedded measurements below remain historical.

Next: review the shared contracts with the hardware implementer; rebuild/execute the embedded target when required; validate the external bridge against a real broker and physical Wi-Fi outside the sandbox. Layout ownership and old/new path mapping are documented in `docs/repository_layout.md` and `docs/migration_map.json`.

---

# Reduced firmware status — 2026-10-22

## Internal concentrator and single MQTT uplink — 2026-10-24

WORKING host: portable C registry, four bounded slots per node, default 32-node
capacity, round-robin stable leases, identity checking, bidirectional Config
routing/retained delivery and framed CRC/epoch link. A separate Python bridge
uses one MQTT 3.1.1 client/TCP connection for all node topics. It relays a virtual
node PUBACK only after external PUBACK; SD retirement follows that full chain.
The baseline virtual broker remains opt-in compatible with existing tests.

`platforms/host/gateway_host` is the raw/DSP backend. Optional `build/ml/gateway_host_ml`
adds actual TFLM and `--sd` supplies reserved per-node host card images. The full
integration test selects STORE_FORWARD from the gateway, forwards inference
and verifies SD retirement. Continuous SD acquisition no longer pauses for
retained duplicate Config ACKs/subscription grace. Source DSP is unchanged.

Evidence: `results/concentrator_full_tests.log`, `concentrator_tests.log`,
`mqtt_uplink_tests.log`, `concentrator_sanitizers.log`,
`mqtt_uplink_ml_summary.json`, `concentrator_target_sizes.txt`.
32-bit ABI gateway state: 90,424 B, separate from each node MCU memory budget.
The C core compiles for host and Xtensa; no RTL synthesis or FPGA deployment.

LIMIT: TCP socket creation and network send/receive syscalls are denied here;
Mosquitto is absent. MQTT integration was executed with a minimal protocol
fixture over OS socketpair using descriptor I/O, not real TCP/Wi-Fi/Pi. The TCP
adapter is implemented for an unrestricted platforms/host/companion runtime; physical
interfaces, real-broker/TLS tests, cold-reset persistence/resynchronization and
power/timing calibration remain pending. See `docs/internal_concentrator.md`.


## Configurable SD store-and-forward communication — 2026-10-23

WORKING host: coordinator policies LIVE, SD_ONLY and STORE_FORWARD, independent
from RAW/INFERENCE/BOTH content. MCU/BMI keep running with the logical radio off;
final MCU protobuf packets are durably queued through SPI and later replayed
unchanged. User parameters select offline interval, upload window, maximum
batch and optional backlog threshold through McuPolicy protobuf version 2.
Version 1 LIVE remains supported; ACK echoes the active policy and support 2.

Persistent bounded SD ring uses CRC snapshots and per-record sequence/CRC.
A record is retired only after matching QoS1 PUBACK and a successful metadata
write. Outages/missing ACKs retain data for at-least-once retry. Full card pauses
capture; I/O error latches unmounted until recovery. There is no overwrite or
automatic format. Buffered policies currently require continuous MCU operation;
physical throughput, SD energy and FAT files remain separate limitations.

Evidence: `results/store_forward_cycle.csv`, `store_forward_tests.log`,
`store_forward_full_tests.log`, `store_forward_sanitizers.log` and
`store_forward_esp32_build.log`. Real TFLM is tested on three independent buffered
nodes. The new ESP32 compile is isolated in `build/esp32_16mb_buffered` and
reports 260,560 B image / 103,765 B static main SRAM; physical adapter not
instantiated. Previous resource baseline is preserved. See
`docs/store_forward_coordinator.md` for the full delivery and capacity contract.


## SPI SD node connection — 2026-10-23

WORKING host: private optional SPI bus/card per node, portable C SDHC-profile
initialization at 400 kHz then 4 MHz, CMD17/CMD24 single-sector I/O, command/data
CRC, bounded busy waits, status and error handling. MCU-generated protobuf can
be stored/read as verified raw-sector records. Coordinator syncs the SD before
sleep, optionally powers it off, performs no asleep SPI work and reinitializes
on wake. Busy failures prevent a false successful low-power transition.

`docs/spi_sd_node.md` records original SPI3/expander board mapping and the
boundary from FAT/NDJSON: filesystem mounting and FAT full-stream logging,
SPI electrical/card settings and the physical adapter are not implemented;
communication scheduling is now selectable with protobuf v2 (see latest update). SD power is
not included in existing MCU/BMI/radio estimates. Target driver object: 32 B
plus stack sector buffers; emulated backing storage belongs to the host.

Evidence: `results/sd_spi_tests.log`, `results/sd_spi_full_tests.log`,
`results/sd_spi_sanitizers.log` and `results/sd_spi_esp32_build.log`.
The ESP32 target compiles the portable SD modules but does not instantiate a
physical card; compiled fixture flash/SRAM remain 260,464 B / 103,749 B.
Original repositories remain unmodified.


## ESP32-S3 16 MiB resource report — 2026-10-23

Created `docs/ESP32_S3_16MB_FIRMWARE_RESOURCE_REPORT.md` and descriptive hardware
profile `contracts/mcu_esp32_s3_16mb.json`. A separate 16 MiB / 160 MHz / no-PSRAM
fixture compiles under `build/esp32_16mb` without replacing the 4 MiB build.
Linked binary: 260,464 B; static main SRAM across DIRAM/IRAM: 103,749 B.
These are compiled fixture metrics, not a complete physical networking port
or runtime heap/stack measurements. Target-ABI sizes and fingerprints are in
`results/esp32_s3_16mb_resources.json`. Default app partition remains 1 MiB.

`ml/report_mcu_modes.c` executes all six coordinator modes with real TFLM and
exports `results/esp32_s3_coordinator_modes.csv`. Power values are the existing
hybrid host estimates, clearly separated from physical datasheet references.
The report explains policy-independent static memory, state-dependent activity,
RTC retention gaps, model/partition limits and pending board calibration.


## Remote policy and coordinated power update — 2026-10-22

WORKING in host: original Config wire extension `mcu_policy` field 20 selects
RAW / INFERENCE / BOTH and continuous / duty-cycled operation. MCU C decoder
validates the version and policy; C ConfigAck reports applied/active versions,
active policy and supported extension version. Generated Python bindings and
`tools/mqtt_bridge/policy_config.py` create/verify gateway messages. Duplicate commands are
idempotent; stale/conflicting/unsupported policies are rejected. Old Config
messages preserve an existing explicit policy. Retained policy updates reach
sleeping nodes after wake/reassociation; a bounded post-SUBACK control grace
prevents a one-sample cycle from immediately sleeping before its update arrives.

WORKING in host: MCU deep sleep requires verified BMI270 PWR_CTRL=0 and
PWR_CONF.adv_power_save=1. DRDY clears, sensor commits stop, radio sleeps, and MCU
acquisition/DSP/model/I2C work stops until wake. A suspend failure blocks sleep
and retries with a bound. Wake restores the CRC-retained policy and sensor config.

The optional datasheet sleep energy profile distinguishes sensor configuration
mode from suspend and uses cited typical sleep anchors. Active MCU/radio terms
are still synthetic; board/FPGA/bridge current is not measured. Evidence is in
`results/protobuf_policy_tests.log`, `results/protobuf_sleep_full_tests.log`,
`results/policy_sleep_scenario.csv` and `results/protobuf_sleep_esp32_build.log`.
The ESP32 fixture is compiled with the updated portable C but has a virtual
sensor and continuous mode; it does not validate physical board deep sleep.
See `docs/protobuf_policy_and_sleep.md` for usage, specs and limitations.


## MCU coordinator update — 2026-10-22

Implemented portable C application coordination in `components/mcu/coordinator/mcu_controller.c`,
`include/mcu_policy.h` and the actual `fw_app_step` processing path:
RAW / INFERENCE / BOTH, continuous or duty-cycled operation, every-N-window
and minimum-time inference scheduling, bounded inference admission retry,
active-time failure deadline, queue drain request, sensor suspend and wake
configuration recovery. Combined mode completes a real inference window before
sleep; inference-only no longer depends on raw sample counters. Policy survives
CRC-protected file checkpoint restore after discarding all node runtime state.

Evidence: `results/mcu_controller_final_tests.log`,
`results/mcu_controller_sanitizers.log`, `results/mcu_controller_summary.json`
and `results/mcu_controller_esp32_build.log`. Tests include real TFLM/QoS1 paths;
the separate controller failure-injection test uses a clearly labeled stub.
ESP32-S3 functional fixture now calls the coordinator in continuous inference
mode; the image was rebuilt, not flashed. Physical deep sleep/Wi-Fi/NVS are not
implemented by that fixture. Remote selection through the versioned protobuf extension is now implemented
(see the newer update above); the C API remains available. See `docs/mcu_controller.md` for cycle semantics and platform responsibilities.


Working default path: standalone six-axis C physical model → BMI270 quantization/register bytes → transactional I2C → MCU signed conversion and original DSP → MCU Data_2/ConfigAck protobuf → virtual radio → unchanged transport bytes → original Raspberry codec.

The earlier bridge-side Data_2 reconstruction was an implementation gap. It is superseded: the MCU now decodes original Config and packs final original protobuf in C. The old tools/mqtt_bridge/gateway_codec.py remains a migration reference only; active transport is tools/mqtt_bridge/mcu_transport.py.

| Module | Actual status |
|---|---|
| C physical regressor | WORKING: independent six-axis residuals, vibration/gravity fixture, physical-unit trace interpolation/replay, configurable cadence, bounded config validation |
| Binary virtual sensor / I2C | WORKING transactional profile: independent accel/gyro ODR and range, signed int16 quantization/saturation, exact 12-byte little-endian register bursts; no float/text over I2C |
| MCU driver / acquisition / DSP | WORKING: actual driver converts bytes to m/s²/rad/s; ODR/acquisition/publication separated, gaps discarded, original 20 features computed, private contexts |
| MCU protobuf encoder/decoder | WORKING bounded original-schema subset: Data_2 typed output, ConfigAck untyped output, Config input, generated schema field IDs, no heap/SDK/protobuf-c runtime |
| Configuration / clock / power | WORKING host profiles: actual sensor writes, versions, retained/fresh time, fast/source-derived timing, repeated control, sensor suspend/restore, CRC file checkpoint and separate-process recovery |
| Radio / bridge boundary | WORKING shared host medium with 1–32 nodes tested: bidirectional airtime, contention/collisions, frozen backoff, independent packet/ACK losses, deduplication, bounded queues/retries/deadlines and MCU completion polling |
| Source audit / preservation | COMPLETE for supplied-source audit scope: original/v0.2 ZIP verification; explicit stage parity matrix |
| Independent Wi-Fi / MQTT profile | WORKING host model: station discovery/auth/association, bounded AP, beacons, hidden stations, per-node rates/PER, CONNECT/SUBSCRIBE/keepalive, QoS 0/1 and distinct PUBACK/reconnect behavior |
| Physical timing / initialization / calibration | PARTIAL: bus budget is not bit timing; Bosch config upload absent; source transport/settle constants implemented as opt-in host gates; synthetic CPU/energy profiles |
| Local TinyML | WORKING: actual trained 6328-byte TFLite INT8 model, C API over TFLM, private contexts, sensor → DSP → inference → original InferResult protobuf; ESP32-S3 image compiled, not flashed |
| Original extra services/peripherals | NOT IMPLEMENTED: model chunk-transfer/flash hot-swap and remote C1/C2 requests; BME688/BMM350/BLE outside initial BMI270 profile; SD now has a partial SPI block/record implementation, without FAT/NDJSON |

## Executed evidence

* `results/inertial_protobuf_tests.log`: make test/parity/gateway-test passes, including legacy compatibility tests and new default protobuf path.
* `test_inertial_pipeline`: physical trace interpolation, six-axis repeatability, exact raw bus bytes and signs/saturation, MCU SI conversion, range independence, bounded protobuf failure specs, 10000 malformed inputs, configurable physical cadence, and two actual DSP nodes in default protobuf mode.
* Independent AR oracle: 3 seeds × 10000 steps × 6 channels = 180000 exact integer outputs. DSP parity retains rtol=0.005/atol=0.00005; worst tested absolute difference 5.96046448e-08.
* Gateway cross-test: original Config bytes enter C directly; actual MCU ConfigAck/Data_2 bytes are decoded with unchanged original DataCodec and generated schema. Three ODR/range/version/epoch profiles, unknown optional field skipping and unsupported transport/model rejection are checked. No Python response packing or rescaling occurs.
* `results/inertial_pipeline.csv`: executed C trace demo containing physical inputs, exact I2C bytes, MCU conversion and final MCU protobuf hex. Hex is an exported diagnostic representation; actual I2C transfers use uint8 arrays.
* `results/inertial_pipeline_sanitizers.log`: ASan/UBSan pass for new physical/MCU pipeline, with leak detection disabled due to the previously documented ptrace limitation.
* `results/source_integrity.log`: supplied 132 original and 29 v0.2 source files remain byte-identical to ZIP contents.
* Scenario CSVs use the default protobuf firmware profile; energy is still UNCALIBRATED_ESTIMATE, not physical consumption.

One cross-test initially compared register data against the physical model at read time, exposing a 125-us mismatch when reading after commit. The monitor was corrected to latch physical evidence independently at each accel/gyro commit. Firmware continues to read only binary registers; instrumentation cannot feed synthetic preconverted values into MCU processing.

## Reproduce

```sh
cd firmware-lite
make test parity
make gateway-test PYTHON=/home/seven/asl/.venv/bin/python
make pipeline-demo
python3 tools/run_scenarios.py
python3 tools/verify_sources.py
```

Gateway tests require Python protobuf compatible with the supplied generated schema; the tested interpreter has 6.33.6. Native firmware and C tests require only a C11 compiler and libm. The original generated schema is reused for validation; original generated protobuf-c runtime is not installed, so the MCU uses a bounded wire-compatible encoder/parser with schema-generated field IDs.

The firmware is not declared equivalent to the entire ESP32 application. Remaining concrete stages are listed in docs/esp32_firmware_parity_matrix.md: full physical BMI270 boot/filter behavior, exact RTOS producer/reconfiguration ordering, real MQTT session/lifecycle and model-transfer and remote inference-request services, arbitrary external-source restart/replay and calibration. FPGA implementation is outside current scope.

## Data provenance and complete nominal full-scale coverage

No measured dataset was used for the physical regressor. It is an explicitly labeled SYNTHETIC_NOT_FITTED functional signal source. Original CWRU loader/raw-data availability was inspected: only the external-data loader is supplied, not its measurement files, and that loader consumes acc_x only. Current C parameters were neither estimated from CWRU nor ported from the original synthetic.py. Complete provenance: contracts/regressor_provenance.json and docs/regressor_data_and_bmi270.md.

Added pure C nominal BMI270 profile tables with all acceleration ranges (2/4/8/16g), all gyro ranges (125/250/500/1000/2000°/s), exact nominal sensitivity, range-register mappings and physical-micro-unit quantization. A dedicated test passes all 20 combinations ×9 physical cases, checking binary I2C and all six MCU conversions. Evidence: results/range_sensitivity_tests.log and results/bmi270_range_sensitivity.csv. Sensitivities were contrasted against Bosch DS000 rev 1.6 electrical tables, not invented noise or machine models. Scenario CSVs now include signal_origin and training_dataset.

## Stages 10–11 implementation update

The previous serialized/index-priority uplink and direct RX injection are replaced by a shared bidirectional CSMA/CA-inspired host medium. Config now experiences airtime/loss. Tests distinguish admission, receiver delivery, virtual MAC ACK and application ACK, including a lost-ACK terminal failure after one deduplicated receiver delivery. Four simultaneous transmitters collide; seeded randomized contention allows delivery without a fixed node-index winner.

Sleep now drains without invalidating an in-flight frame, repeats notices, suspends the sensor over I2C, separates settle/sleep/server-ready periods and restores the driver/DSP state. Source MQTT timing is opt-in (three control copies, 50 ms spacing, 4 s configuration drain, 3 s pre-sleep settle, 5 s ready); default fast tests remain explicitly synthetic. Source-profile send-window counting uses application admission attempts, including failures. Exact FreeRTOS/MQTT scheduling is not reproduced.

Added portable versioned 256-byte CRC checkpoints and optional atomic host file persistence. Two separate processes verify actual configuration/clock restoration and I2C initialization. Corrupt/truncated records and persistence errors are observable FAULT conditions. Broker-retained Config is delivered after wake; broker memory and external signal state are not MCU checkpoint contents.

Evidence: `results/radio_power_tests.log`, `results/radio_bidirectional_trace.csv`, `results/radio_power_sanitizers.log`, source-integrity report and regenerated 1/2/4-node scenario summaries. Detailed specs, source constants, APIs, test commands and remaining limits: [docs/radio_sleep_profiles.md](docs/radio_sleep_profiles.md). These stages are implemented and tested at host functional level; they are not calibrated physical Wi-Fi, measured ESP32 timing, real MQTT sessions or hardware flash validation. FPGA implementation remains outside scope.

## Independent Wi-Fi stations and MQTT sessions

Implemented portable `wifi_station.c` and `mqtt_session.c`, integrated through `platforms/host/network.c`. The host capacity is configurable (default 32), replacing the prior fixed four-node ceiling. The opt-in network profile has private MAC/IP/client identities, association/reconnection, AP capacity, broadcast beacons, per-station rate/PER, hidden-node overlap, bounded queues, subscriptions, QoS 0/1 and separate MAC/broker/PUBACK events. Missing PUBACK or broker outage drives a node-specific logical transport reconnect and QoS 1 DUP redelivery. Retained Config returns after resubscription; deep sleep discards MQTT RAM independently of firmware CRC checkpoint persistence.

Evidence is in `results/wifi_mqtt_tests.log`, `results/wifi_mqtt_sanitizers.log`, `results/hidden_station_trace.csv`, `results/wifi_mqtt_sleep_trace.csv` and `results/wifi_mqtt_*_nodes.csv`. Scale tests cover 1/4/8/16/32 stations; six-second workload scenarios execute actual acquisition and original DSP in every node, preserving overflow/congestion results. Original DataCodec interoperability is exercised through the new MQTT path as well as the baseline. A new freshness guard prevents converting stale old-range gyro registers during faster-accel reconfiguration.

Current design/limits: [docs/virtual_wifi_mqtt.md](docs/virtual_wifi_mqtt.md). Management frames and transport setup are abstract; no TCP/TLS/DHCP/WPA stack, full 802.11 conformance, actual external broker connection, RF calibration or FPGA capacity measurement is claimed. Original telemetry QoS is 0; QoS 1 is a selectable experiment extension. The future single physical bridge connection remains separate from these logical sessions.

## Trained model and resident MCU inference

The previous unavailable-backend status is superseded by a real trained TensorFlow Lite Micro path. Reused the original two-head neural architecture (32/16 hidden units), trained on 576 windows generated through the same C physical regressor, binary BMI270/I2C, MCU conversion and original feature extractor. Optional independently seeded white measurement noise was added; default regressor outputs and their oracle remain unchanged. Three synthetic conditions are nominal, increased vibration and elevated noise. Grouped recording/seed splits avoid neighboring-window leakage; no real measured dataset is claimed.

Delivered `ml/artifacts/nebula_vibration_v1_int8.tflite` is 6328 bytes (<1000000), with float32 normalized I/O and INT8 internal operations. Original-schema ModelManifest, SHA-256/CRC, immutable C array, training model/history and holdout vectors are included. Native TFLM classified 120/120 synthetic holdout windows, with probability max difference 0 and severity max difference 0.00390625 against TFLite. Host arena use is 2528 bytes; fixed per-node context reserves 20752 bytes on this host, separate from DSP storage. Accuracy is a synthetic fixture result, not real fault-detection performance.

Three live nodes ran actual acquisition/DSP/model arithmetic with independent interpreters and sent MCU-packed InferResult protobuf through the virtual MQTT path. The unchanged Raspberry DataCodec verified outputs. Config accepts the attached resident model/sensor source and reports its active version; unavailable versions are negatively ACKed. Model transfer, remote feature/window request service and physical calibration remain pending.

A standalone ESP32-S3 target also compiled and linked the exact model into flash: `build/esp32/nebula_sensor_inference.bin` (258736 bytes in the recorded build). This uses an on-chip virtual sensor/HAL fixture; no board was flashed and no physical latency/current or external I2C/radio test is claimed. Details, specs and reproduction: [ml/README.md](ml/README.md). Evidence: `results/ml_training.log`, `results/ml_full_tests.log`, `results/ml_sanitizers.log`, `results/ml_esp32_build.log` and `results/ml_esp32_build_summary.json`. Original repository/source integrity remains verified.
