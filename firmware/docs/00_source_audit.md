# Source audit — M0

Inputs were read in README → implementation plan → research PDF → ESP32 → v0.2 order. The plan is normative. The research digest describes a target of 20 cards / 32–64 nodes, not a measurement supported by this checkout. No original source was modified.

`source_inventory.csv` records hashes, includes, dependency indicators, allocation/lock indicators and candidate definitions for both inputs. Definition extraction is lexical, not a compiler-resolved call graph. ESP-IDF cannot be fully resolved without its SDK/component dependency graph. `source_to_port_map.csv` maps ported behavior to files and tests.

## Audited call paths

* `main.c:app_main` → sensor setup → `bmi270_init(bus, acc_sampling, 4, 8, 400, gyro_sensibility)` → reset/config upload/power → `acc_conf`/`gyr_conf` → `i2c_device_write` → ESP-IDF I2C + FreeRTOS mutex. Original driver stores device handle and ranges globally.
* `vTaskCollectInertial` → gate/telemetry checks → `bmi270_read` → STATUS then 12-byte burst → signed conversion using active ranges → `Data2` → protobuf allocation/pack → enqueue → protocol send. It reads BMM350 too; this peripheral is excluded from P0. `send_interval_s` paces production, not the sensor clock.
* `features_extract` → time-domain moments/crest/shape factors → Hann → packed real FFT → order-band fractions. Window 2048, acceleration X, feature set 1, 20 outputs. v0.2 copies the original implementation. New arithmetic is unchanged, but workspace is explicit per app; compatibility wrapper remains serialized-only.
* `infer_start` / session state → model manifest/chunks → model store → `model_runner_load` → selftest → request feature/window extraction → TFLM invoke → result publication. Own-sensor `infer_source=2` is documented but not implemented upstream. No inference claim is made here.
* `mqtt_recv_config` → protobuf Config → application version checks → sensor/protocol update → ConfigAck. `mqtt_send_data` publishes typed protobuf under `/topic/nebulaedge/{id}/data`. P0 internal frames cannot be sent there unchanged.
* protocol send → `deep_sleep_if_needed` → increment data count → window threshold → pause producers → sleep notice → transport close → NVS save → sensor/bus teardown → timer wake/deep sleep. Host retains memory and pauses acquisition after delivered frames; this is deliberately not reboot-equivalent.

## v0.2 assessment

Portable C11 driver, acquisition/DSP, CRC framing, versioned control and mailbox are useful and reused. Baseline host tests pass. Missing: sensor model, RX/radio states, shared medium, actual RV32/RTL, physical config upload, uniform-sample validation. HAL globals assume one execution context; host binding selects one private node at a time in a single-thread scheduler. This is not concurrent RV32 execution.

The old FFT had 12288 bytes of static scratch plus readiness state. The new explicit context has that storage per app. No recurring heap allocation is introduced. DSP uses float/double and libm; RV32 memory, stack, software-float cost and ISA selection remain unmeasured. Host `sizeof` and native ELF/stack reports are recorded separately. SDK task stack declarations do not establish a safe RV32 stack bound.

Licensing: no standalone license grant was found in the supplied original tree. Source preservation/provenance does not grant distribution rights; see LICENSES_AND_PROVENANCE.md.

## Follow-up firmware fidelity corrections

The new config_service implements the source response loop semantics (equal-version confirmation, fresh time sync before version checks, retained-time suppression), beyond the v0.2 strict apply-only API. Review also found v0.2 PWR_CTRL=0x0c enabled accel/temp instead of accel/gyro: corrected to original toggle_sensors(0,1,1,0)=0x06 and tested independently. See firmware_fidelity.md for new modules and explicit remaining software differences.
