# Firmware Lite — Nebula IoT testbench

Start with the [single C integration example](examples/README.md): run `make demo` to exercise RAW, inference, both, SD-only, store-forward and MCU/BMI270 sleep modes.

The maintained implementation is organized around portable C components. RTL implementation belongs to a separate project. Shared register and protocol contracts remain here for integration.

```text
firmware-lite/
  components/
    signal_source/       # Six-axis physical signal generator in C
    sensor/              # Virtual BMI270 registers, ranges, ODR and binary I2C model
    mcu/
      acquisition/       # BMI270 driver and sampling
      coordinator/       # Operating policies, communication windows and sleep
      dsp/               # Reused original DSP
      inference/         # C inference interface/backend
      protocol/          # Protobuf, configuration and control
      storage/           # SPI SD driver, records, spool and checkpoints
      instrumentation/   # Time and estimated energy accounting
    radio/               # Shared contention, virtual Wi-Fi and MQTT sessions
    sd/                  # Virtual SPI SD card model in C
    concentrator/        # Bounded node queues and bidirectional routing in C
  include/               # Shared public C headers
  platforms/
    host/                # Executable node composition and native HAL
    esp32_s3/            # ESP-IDF reference target
    riscv_stub/          # C integration stubs; no CPU implementation
  contracts/             # Protobuf, registers and hardware/software interfaces
  tests/                 # C tests and auxiliary Python verification
  scenarios/             # Reproducible simulation inputs
  support/tflm/          # C++ adapter behind the C inference API
  third_party/           # Preserved TensorFlow Lite Micro dependencies
  ml/                    # Training tools, resident model and provenance
  tools/                 # Auxiliary generators, checks and Python MQTT bridge
  docs/                  # Architecture, limitations and reports
  results/               # Preserved test evidence
  artifacts/legacy_builds/ # Archived old build trees; do not reuse their caches
```

The components and host models are C. Actual TensorFlow Lite Micro inference still requires its C++ adapter/runtime. Training, some verification, and the external MQTT bridge use Python; these are isolated auxiliaries. They have not been rewritten or removed during this reorganization.

```sh
make test
make parity
make gateway-test policy-test bridge-test PYTHON=python3
make ml-test ML_PYTHON=<python-with-tensorflow>
python3 tools/verify_sources.py
```

See [repository layout](docs/repository_layout.md) and [implementation status](IMPLEMENTATION_STATUS.md) for ownership, migration and validation details.

# Executable data path

The executable default path is:

```text
C six-axis physical regressor (micro-g, micro-degrees/s)
  -> BMI270 sensor quantization/ranges/ODR
  -> 12 binary register bytes over transactional I2C
  -> MCU C driver: signed int16 decode -> m/s² and rad/s
  -> MCU C: original DSP + Data_2 / ConfigAck protobuf
  -> virtual radio -> byte-for-byte transport -> original gateway codec
```

Config protobuf is received and decoded in the MCU too. The bridge does not reconstruct physical values, build Data_2, or pack ConfigAck. The firmware runs in host C; FPGA implementation is outside current scope.

```sh
make test                   # C11 compiler, libm; includes default protobuf pipeline
make parity                 # Python 3 + NumPy; original DSP and six-axis AR oracle
make pipeline-demo          # CSV: physical inputs, I2C hex, MCU units, MCU protobuf hex
make gateway-test PYTHON=python3   # original generated protobuf + actual gateway codec
python3 tools/run_scenarios.py
python3 tools/verify_sources.py
```

On this machine system Python lacks protobuf; the tested gateway command uses `PYTHON=/home/seven/asl/.venv/bin/python` (protobuf 6.33.6). No environment was modified. Core C firmware has no protobuf-c, ESP-IDF or Python dependency. Native schema field constants are generated from the supplied original schema and checked in; regenerate with `make proto-fields`.

* Physical model: `components/signal_source/inertial_regressor.c`, standalone C with six-channel AR/vibration and immutable physical-unit trace replay.
* Sensor: `components/sensor/sensor.c`, independently commits and quantizes samples; no float or text is transported by I2C.
* MCU: `components/mcu/acquisition/bmi270_min.c`, `components/mcu/coordinator/fw_app.c`, `components/mcu/protocol/fw_protobuf.c`, `components/mcu/protocol/config_service.c`.
* Transport: `tools/mqtt_bridge/mcu_transport.py`, routing only; `tools/mqtt_bridge/gateway_codec.py` is a superseded migration reference, not the active serialization path.
* Evidence: `results/inertial_pipeline.csv`, `results/inertial_protobuf_tests.log`, `docs/esp32_firmware_parity_matrix.md`.

`fleet_init()` and zero-initialized firmware wire-format selection use original typed protobuf by default. `fleet_init_legacy()` / FW_WIRE_LEGACY explicitly retain old CRC-framed diagnostics for compatibility tests. Features remain actual MCU DSP; their diagnostic frame is not an original Data_2 message and cannot be forwarded as such.

The regressor is synthetic/configurable until fitted or driven by real recorded traces. I2C is a transactional binary model, not bit-level SCL/SDA timing. Energy and operation counts remain uncalibrated proxies. See IMPLEMENTATION_STATUS.md for actual remaining original-firmware differences.

Data basis: the C regressor is **SYNTHETIC_NOT_FITTED**, with no measured dataset used. All nominal BMI270 full-scale/sensitivity pairs are implemented and tested in C independently of the physical source. See [docs/regressor_data_and_bmi270.md](docs/regressor_data_and_bmi270.md) and `contracts/regressor_provenance.json`. Run `make range-sweep` for the 20 range combinations and sensitivities.

Stages 10–11 now include shared bidirectional contention, ACK-loss deduplication, bounded completion/status queues, source-derived MQTT control/sleep timing, and atomic CRC checkpoint files tested across process restart. See [radio_sleep_profiles.md](docs/radio_sleep_profiles.md) for opt-in timing/persistence APIs and precise limits. `make test` includes these tests and `make persistence-test` reruns the two-process checkpoint case.

Independent stations and sessions: [virtual_wifi_mqtt.md](docs/virtual_wifi_mqtt.md). `fleet_enable_network(&fleet, qos)` enables association, beacons, per-node links, hidden stations and original-protobuf MQTT sessions. Default host capacity is now configurable to 32 nodes; `make network-scenarios` runs 1/4/8/16/32 nodes with actual acquisition/DSP. MQTT/Wi-Fi remain virtual; no external broker socket or FPGA synthesis is claimed.

Real local TinyML is now available: [ml/README.md](ml/README.md). A 6328-byte trained INT8 TensorFlow Lite model consumes the original 20 acc-X DSP features; real TFLM executes through a C API with private node arenas. `make ml-test ML_PYTHON=<TensorFlow Python>` checks native inference and original InferResult interoperability. The standalone `platforms/esp32_s3/` target has been compiled for ESP32-S3 with the model in flash; board execution remains untested. Training data and reported accuracy are synthetic.


The compiled ESP32-S3 16 MiB / no-PSRAM reference profile, SRAM/flash breakdown,
six coordinator-mode experiments and power provenance are documented in
[ESP32-S3 resource report](docs/ESP32_S3_16MB_FIRMWARE_RESOURCE_REPORT.md).

Optional per-node SPI SD block storage and sleep coordination: [SD interface](docs/spi_sd_node.md).

Measurement with radio off, persistent SD backlog and timed upload: [store-and-forward coordinator](docs/store_forward_coordinator.md).


The internal multi-node concentrator and one-session MQTT uplink are now
available as a host prototype: [concentrator](docs/internal_concentrator.md).
Run `make bridge-test PYTHON=...` or `make bridge-ml-test PYTHON=...`.
TCP/Mosquitto/Wi-Fi validation is pending because this sandbox blocks network
sockets; executed integration uses real MQTT bytes over a local socketpair.
