# Repository layout and C ownership

The canonical directory is `firmware-lite/`. The former `nebula-fpga-testbench` path is an external compatibility symlink. Source files are moved rather than duplicated; `migration_map.json` records the mapping.

The signal source produces physical quantities. The sensor owns quantization, signed register bytes, ODR and I2C transactions. MCU acquisition decodes those bytes; its coordinator selects processing, publishing, storage and sleep policies. The SD component models the card, while MCU storage implements its SPI driver and durable records. The radio models shared contention and logical station/session behavior. The concentrator owns per-node queues and routes upstream telemetry and downstream configuration.

Public C APIs remain in `include/`; model-private headers live beside their components. Host composition and HAL implementations live in `platforms/host/`. The RISC-V directory contains integration stubs only. Hardware synthesis, RTL and bit-level peripheral timing are outside this repository's implementation scope.

`contracts/verification/` contains existing interface documentation and fixtures, not an RTL implementation. The former generated SystemVerilog constants file was preserved outside this repository in `../rtl-handoff/`. `tools/generate_mmio.py` now emits C constants only. Contracts provide the handoff to the hardware implementer.

C++ in `support/tflm/` and the preserved vendor runtime is necessary for real trained inference behind the C API. Python in `tools/mqtt_bridge/` provides the external MQTT transport; it is not part of the MCU C firmware. Training and verification tools remain auxiliary. No replacement of these working paths is claimed.

Old build trees are archived under `artifacts/legacy_builds/` because their CMake caches contain old absolute paths. Fresh native builds use `build/ml/`. Historical results retain their original paths and dates. New validation logs use the `repository_layout_` prefix. Original ESP32 sources and reduced v0.2 inputs are not modified.

Native C, DSP/regressor parity, protobuf policy/codec, persistence, SD store-forward, concentrator and MQTT stream integration are rerun after migration. Actual TCP/Mosquitto, hardware execution and ESP-IDF rebuilding are not implied by these checks. The ESP-IDF target paths are updated, but the previously reported embedded build remains historical until rebuilt.
