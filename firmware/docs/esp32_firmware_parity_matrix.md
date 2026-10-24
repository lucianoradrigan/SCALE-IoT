# ESP32 firmware parity — actual stages, not a completion claim

| Original stage / source | Reduced implementation | Verification / remaining difference |
|---|---|---|
| MCU application coordination extension | Portable C RAW / INFERENCE / BOTH coordinator with continuous/duty-cycled policy | Real TFLM and host sleep/recovery tested; policy C API and versioned protobuf extension available; physical board power not measured |
| main.c / bmi270.c sensor setup | bmi270_min_init_settings, sensor register model | I2C writes, CHIP_ID/DRDY/ranges and power bits tested; physical Bosch init-data upload/delays still absent |
| Physical sensor acceleration and gyro source | standalone C inertial_regressor, six channels | AR/vibration/physical trace replay; not claimed trained or physically calibrated |
| BMI270 signed 16-bit register output | sensor.c range quantization + saturation + uint8 little-endian bank | known physical samples produce 12 exact bytes; independent ODR; sample metadata latched at actual commit |
| bmi270_read register burst and physical conversion | reused portable driver | negative signs, axis order, saturation, ranges and m/s²/rad/s checked; binary bytes never bypass MCU conversion |
| main.c vTaskCollectInertial Data2 construction and data_2__pack | fw_app_step + MCU fw_proto_data2 | actual source-compatible typed protobuf leaves MCU; original DataCodec directly decodes six axes, identity, version and epoch |
| protocols.c mqtt_recv_config / Config unpack | MCU fw_proto_config_decode + fw_config_service_protobuf | direct original Config bytes enter MCU; bounded parser skips tools/mqtt_bridge/network fields, rejects unsupported profile/model |
| main.c version/time handling, send_config_ack | firmware config service + fw_proto_config_ack | fresh/retained time, duplicate/stale policy, ACK protobuf; no bridge reconstruction |
| nebulaedge_features.c + ml/features.py | unchanged DSP arithmetic, private FFT context | 20 features/2048 acc-X; Python parity; actual firmware work in two default-protobuf nodes |
| xQueueData / transport publication | bounded radio queues and payload kind descriptors | bidirectional shared contention, collisions, packet/ACK loss, deduplication, queue expiry and MCU completions; virtual per-node MQTT QoS 0/1 session model implemented; external socket client absent |
| power.c deep_sleep_if_needed | portable power service, repeated notice/suspend/wake, fast/source profiles | source control redundancy and settle/reopen constants tested; admission-vs-MAC count policy explicit; exact RTOS scheduling differs |
| NVS config store + clock save/restore | versioned CRC image, atomic optional host file, virtual RTC anchor | independent process save/resume and corruption/I/O failures tested; no measured flash durability |
| local model / infer.c / model_runner.cc | trained INT8 two-head model, original architecture/DSP, C ABI over real TFLM | live virtual-sensor inference and original InferResult protobuf tested; standalone ESP32-S3 image compiled, not flashed |
| model transfer / remote inference requests | manifest export only | chunk assembly/flash hot-swap and C1/C2 remote requests remain unimplemented |
| Wi-Fi association/MQTT transport / protocol switching | virtual radio + transport-only bridge boundary | data bytes correct; source MQTT delay constants are opt-in; logical association and in-process MQTT sessions implemented; physical association, external broker/TCP/TLS and UDP/BLE lifecycle absent |
| BMM350/BME688/FXL6408 | excluded from initial BMI270 profile | absent magnetometer zeros match original producer fallback; physical CS-expander adapter remains pending |
| SD via SPI | portable block/record driver and private card model, sleep/wake hooks | CRC, busy, faults and sensor protobuf readback tested; FAT/NDJSON, automatic logging and physical hardware pending |
| Firmware cycle/power measurement | operation proxy + state energy model | no measured ESP32 cycles/current or calibrated CPU blocking times |

This matrix deliberately keeps wire equivalence, functional behavior, timing fidelity and physical calibration separate. The original source trees are verified byte-identical to their ZIPs. FPGA deployment is outside the requested current work and does not hide the remaining software gaps.

Stages 10–11 current fidelity and executable APIs: [radio_sleep_profiles.md](radio_sleep_profiles.md).

New opt-in station/session profile, host scale and limits: [virtual_wifi_mqtt.md](virtual_wifi_mqtt.md).

Trained-model provenance, actual native/ESP32 build evidence and limits: [ml/README.md](../ml/README.md).


SD update: private SPI block connection, sector records and coordinator sync /
optional power gating are implemented and tested. Source FAT/NDJSON, automatic
logging and physical CS-expander integration remain pending; see
[SD interface](spi_sd_node.md). SD is no longer wholly absent, and is not yet a
complete port of `nebulaedge_sdstorage`.
