# Firmware Lite executable integration reference

`firmware_lite_demo.c` connects the existing components without duplicating their algorithms. It is a C entry point linked to the real resident TensorFlow Lite Micro backend. Build tools are a C/C++ compiler, CMake and Make; Python, TensorFlow training, a broker, FPGA tools and a board are not needed to run it. Vendor TFLM is C++, accessed through the C inference interface.

From the repository root:

```sh
make demo                                  # All six modes, two nodes, eight virtual seconds each
make demo DEMO_ARGS="both 4 10"             # Raw data and real local inference, four nodes
make demo DEMO_ARGS="sd 2 10"               # Capture to SD, radio disabled after control setup
make demo DEMO_ARGS="store-forward 4 10"    # Capture, periodically enable radio, drain on ACK
make demo DEMO_ARGS="sleep 2 10"            # RAW cycle, MCU sleep + BMI270 suspend, wake
make demo DEMO_ARGS="raw 32 8"              # Multi-node smoke run
make demo DEMO_ARGS="store-forward 4 8 no-ack" # Withhold upstream receipt; retain SD records
```

After building, run the executable directly:

```sh
./build/ml/firmware_lite_demo inference 1 8
```

The positional arguments are `mode`, `nodes` (1–32), `virtual_seconds` (8–3600), and optional `no-ack`. Defaults are `all 2 8`. `all` starts each scenario from a fresh system; it does not switch a live node between scenarios. Execution uses virtual time and never sleeps for the requested wall-clock duration. Invalid arguments exit with status 2; a failed scenario exits with status 1; successful checks exit with status 0.

| Mode | MCU action | Expected evidence |
|---|---|---|
| `raw` | Acquire at 1600 Hz, publish RAW once per second | RAW upstream messages, no inference |
| `inference` | Acquire, run original DSP, invoke trained model | Inferences and InferResult messages, no RAW messages |
| `both` | Publish RAW and inference | Both upstream counters increase |
| `sd` | Store RAW, close radio after configuration acknowledgement | SD pending records, no RAW upstream |
| `store-forward` | Store RAW; open a one-second upload window every two seconds | SD writes and retirement after simulated upstream ACK |
| `sleep` | Complete one RAW publication cycle, suspend for two seconds, wake | MCU sleep and BMI suspend counters increase |

The RAW publication interval is separate from sensor ODR. Inference uses complete 2048-sample windows and the original 20 DSP features. All nodes have independent model contexts and disposable 128-sector SD images. Formatting is explicit and applies only to these private arrays; this example is not safe to point at existing card contents without replacing that initialization.

## Read the C file in this order

1. `initialize()` composes physical source → sensor → MCU, attaches the resident model and SPI card, then enables virtual network and concentrator. The current SD spool adapter requires the QoS1 network to be initialized first.
2. `configure_node()` builds a Config protobuf and routes it through the concentrator. The actual MCU decodes, validates and applies it. Edit this function to change policy parameters. To update a running node, call it from the scheduler with a higher `config_version`; allow virtual time to advance and check the MCU's active version and ConfigAck before assuming success. Retained updates reach sleeping nodes when they reconnect.
3. `run()` advances all components and prints per-node results. Replace the timing/HAL adapter during hardware integration while preserving portable component contracts.
4. `upstream_tick()` consumes concentrator messages. This is a deliberately simulated receiver. A real transport must retain the lease while waiting and call `fleet_gateway_confirm()` only after the external PUBACK. `no-ack` leaves the lease outstanding and demonstrates retained SD data/backpressure.

CSV columns include the active configuration version, sensor reads, DSP windows, actual inference count, SD writes/pending/retirement, MCU/BMI sleep time and upstream RAW/inference/configuration ACK counts. `PASS` reflects runtime checks compiled into Release builds; it is not a synthesis or hardware timing result.

## Hardware handoff boundaries

The `fleet_*` functions are host composition adapters, not a single function that can automatically synthesize the firmware. The colleague can first run this program as the behavioral reference, then implement the sensor register/I2C, SD/SPI, timing and concentrator interfaces against `include/` and `contracts/`. The MCU processing and policy logic stay C. `host_bind()` currently selects a node's HAL; hardware replaces that selection/access mechanism.

This demo uses the existing synthetic, unfitted regressor and real local inference. Its upstream sink does not use physical Wi-Fi or MQTT TCP. It does not model instruction-accurate MCU execution, bit-level bus timing or calibrated energy. Detailed tests remain available through `make test`, `make ml-test`, and `make bridge-test`; this small example is a functional entry point rather than exhaustive verification.
