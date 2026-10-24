# Current remote-policy and coordinated-sleep extension

Config field 20 now selects MCU policy remotely. Sleep verifies BMI270 engine
disable and APS, stops MCU work and radio activity, and uses separate suspend /
configuration energy counters. See [protobuf policy and sleep](protobuf_policy_and_sleep.md).
The older profile descriptions below document their original implementation scope.

# Current station/session extension

The underlying baseline below remains available. New opt-in network profile replaces the previous fixed 1–4 host capacity with a configurable default of 32, adds logical association/beacons/hidden nodes and MQTT session packets. See [virtual_wifi_mqtt.md](virtual_wifi_mqtt.md) for current implementation, APIs, limits and tests.

# Stages 10–11: executable host radio and power lifecycle

This revision implements the requested reduced firmware behavior in C and its host platform. FPGA deployment is outside scope. `tests/test_radio_power.c` covers the shared channel and power lifecycle; `tests/checkpoint_restart.c` runs save and restore in separate processes. No latency, current or synthesis measurement is claimed.

## Shared bidirectional medium

`components/radio/virtual_medium.c` is independent of the physical signal model, sensor registers and I2C. It has up to five actors: 1–4 nodes and one concentrator transmitter. Uplink data and downlink Config occupy the same channel. The scheduler resolves radio events at integer microseconds; MCU polling remains every 125 us. Sensor physical/ODR evolution advances separately at every event.

Each actor has an independent seeded PRNG, contention window, remaining slots and retry state. A new frame waits DIFS and a random number of slots. Busy-channel periods freeze remaining slots; contenders require a new DIFS after the channel becomes idle. Simultaneous zero-slot contenders collide, irrespective of node index. A failed attempt doubles the contention window up to its limit. Initial transmission plus three retries is the default bound.

Default **uncalibrated** parameters are slot 9 us, DIFS 34 us, SIFS 16 us, preamble 20 us, MAC overhead 34 bytes, 6 Mbit/s payload rate, ACK 24 us, failed ACK timeout 80 us, CWmin 15 and CWmax 1023. Airtime is `preamble + ceil((payload_bytes + mac_bytes)*8/rate_mbps)`. These are explicit experiment inputs, not measured ESP32 latency. The profile is CSMA/CA-inspired; it omits physical propagation, capture, hidden terminals, channel fading, NAV, fragmentation, aggregation, rate adaptation and a full standards state machine. The conceptual distinction between access contention and frame exchanges follows the [official ns-3 Wi-Fi model design](https://www.nsnam.org/docs/components/signal_source/html/wifi-design.html); this implementation does not use ns-3 or claim equivalence.

PHY packet error and ACK loss have separate per-mille inputs. Both directions use the same configurable packet error rate. Each queue descriptor retains identity, creation/deadline, config version, ranges, delivery flag and failed-attempt count. ACK loss can cause a terminal sender failure after one successful receiver delivery. Retransmissions of that descriptor are deduplicated before application delivery. Application control redundancy is different: each repeated ConfigAck/notice is its own frame and is delivered independently.

TX, node RX, shared downlink and optional concentrator output are bounded complete-frame queues, each four frames with 512-byte MTU. `fw_send_bytes()` returns admission status. A completion queue independently reports packet ID, terminal status, delivery flag and actual attempts; host firmware polling consumes it and records failures. `concentrator_manual=1` permits explicit receiver backpressure by stopping gateway consumption. Default concentrator consumption is immediate. Treating a full concentrator application FIFO as an unacknowledged MAC reception is an explicit abstraction; a physical Wi-Fi receiver can acknowledge before broker/application acceptance.

Frames have a 1 s queue deadline. Expiry is checked when the idle medium evaluates a head or after a failed attempt. An in-flight successful exchange finishes even if its deadline passes; airtime cannot be cancelled. Disconnected heads are expired too. This is a queue/retry bound, not a hard application response-time guarantee. Sleep draining never invalidates an in-flight descriptor. Drained-out queued admissions receive explicit failed completions.

`fleet_t.medium.actor[]` exposes attempts, collisions, PHY errors, ACK losses, receiver busy, scheduled retries, terminal drops, expiry and duplicate receptions. Per-node admission overflow and completion overflow are separate. `fleet_trace_csv()` exports TX_START, RX_DELIVERY, MAC_ACK, COLLISION, PHY_ERROR, ACK_LOST, RX_UNAVAILABLE, RETRY, RETRY_DROP and DEADLINE. Trace capacity is 2048 events with an explicit overflow counter; export does not imply a complete long-run capture. `results/radio_bidirectional_trace.csv` is a short executed trace without truncation.

Queue admission, receiver delivery, MAC ACK, application ConfigAck and MQTT PUBACK are distinct. No real broker, MQTT QoS retransmission/session state, security handshake or physical Wi-Fi association is implemented. Config protobuf and MCU Data_2/ConfigAck encoding remain unchanged.

## Timing profiles and send-window counting

The default `fw_timing_fast()` retains short deterministic regression runs. Select source-derived timing before applying configuration:

```c
fleet_init(&fleet, 2, 42);
fw_timing_profile_t timing = fw_timing_original_mqtt();
fw_power_set_timing(&fleet.nodes[0].services.power, &timing);
fleet_checkpoint_path(&fleet, 0, "/tmp/nebula-node1.bin");
```

| Behavior | Fast test profile | Original MQTT timing profile |
|---|---|---|
| ConfigAck / sleep notice copies | 1 | 3 |
| Delay after each admitted copy, including last | 0 | 50 ms |
| Configuration ACK drain gate | 0 | 4000 ms |
| Sensor-off settle before deep sleep | 0 | 3000 ms |
| Server-ready gate after wake / transport reopen | 1 ms synthetic | 5000 ms |
| Sleep drain failure guard | 20 ms | 1 s host policy |
| Data attempt counted for sleep | terminal virtual MAC result | application send admission attempt, including full/disconnected failure |

Source constants are preserved in `../03_REPOSITORIO_ORIGINAL/Nebula-edge-refactoring/esp32/main/app.h` lines 109–128; control loops are in `main.c`, sleep ordering in `power.c`, transport readiness in `protocols.c`. The 1 s drain guard is a deliberate bounded host policy, not an extracted source constant. Source code counts application `send_data()` attempts, which can complete before MAC delivery; the opt-in admission policy represents that distinction. Acquisition, ODR and transmit cadence remain independent.

A changed configuration receives repeated ACKs, then pauses acquisition for the configured drain/reopen gates. Equal/stale configurations receive their ACK policy without reopening transport. The reduced driver applies sensor writes immediately on accepting Config and pauses acquisition while emitting source-profile ACKs. Original FreeRTOS can continue its old producer during ACK repetition before task replacement. This ordering difference is explicit: the testbench does not simulate the original concurrent task scheduler or exact MQTT client callbacks. Timing gates reproduce source constants, not measured RTOS execution.

The sleep state sequence is ACTIVE → DRAIN → SETTLE → SLEEP → WAKE → ACTIVE. DRAIN pauses acquisition, finishes accepted frames, sends spaced notices, then suspends the actual sensor through I2C PWR_CTRL=0. A bounded drain failure completes queued packets with timeout. State transitions occur on MCU polling boundaries; original-profile 3 s settle and requested sleep are separate intervals. WAKE validates persisted state and calls the real C driver to restore registers, resets DSP/acquisition, and observes the server-ready gate before accepting new acquisition. Sensor recovery allows eight actual failed initialization attempts with existing 10 ms retry scheduling. Corruption, persistent I/O failure or exhausted initialization enters FAULT; it cannot silently resume sampling. An explicit successful `fleet_resume_file()` can recover after repairing the checkpoint.

Retained Config is stored in the in-process concentrator. While a node sleeps it does not consume air time; the latest retained configuration is queued downlink after wake. The MCU ignores retained time fields as in the source. Broker retention is not stored in the MCU checkpoint and is lost if the concentrator process is restarted. Publishing retained data reports broker-model storage acceptance; a full downlink queue leaves it pending. Ordinary non-retained downlinks to a sleeping node undergo bounded failures.

## Portable checkpoint and host persistence

`components/mcu/storage/checkpoint.c` encodes a versioned 256-byte little-endian image, never a raw struct or pointer. The record contains node identity, wire format, saved/sleep/wake times, clock anchor/epoch, the CRC-protected 66-byte command, timing profile and an outer CRC16. Decode checks length/version, CRCs, identity, sensor settings, timing validity and timeline consistency before modifying its output. CRC detects accidental corruption; it is not authentication.

`platforms/host/checkpoint_file.c` uses exclusive temporary creation, full write, file fsync, rename and parent-directory fsync. Pre-rename failure preserves the previous checkpoint. A post-rename directory-sync failure reports failure even though the new file may already exist; physical storage power-loss behavior is not measured. Missing/truncated/oversized/corrupt/mismatched records do not fall back silently to defaults. Without a path, ordinary fast tests keep a serialized in-memory image plus the existing command CRC validation; persistence across a process exit requires a file.

To restart the host emulator:

```c
fleet_init_at(&fleet, 2, 42, external_rtc_us);
fw_status_t status = fleet_resume_file(&fleet, 0, "/tmp/nebula-node1.bin");
/* Check status; advance only after a valid restore or explicit FAULT handling. */
fleet_advance(&fleet, experiment_end_us);
```

The caller supplies a monotonic virtual RTC in the same domain, at or after the save time, plus the external physical source/seed. The checkpoint persists MCU config/clock/sleep timing, not signal history, PRNG channel history, pending radio data, partial DSP windows, credentials or broker sessions. Fresh DSP/radio queues are intentional after MCU deep sleep. `fleet_init_at()` recreates the supplied synthetic external source through RTC time with its sensor suspended; arbitrary replay datasets must be reattached separately. Resume before the sleep deadline waits its remainder; resume after it starts wake on the next poll. No automatic wall-clock or power-loss RTC inference is claimed.

MCU states ACTIVE/DRAIN/SLEEP/WAKE/SETTLE/FAULT and sensor/radio states have separate duration accounting. Synthetic energy profile v3 includes SETTLE/FAULT and downlink RX. Energy remains an uncalibrated state-power integration; host operations are not ESP32/RISC-V instruction counts.

## Reproduce

```sh
make test parity
make gateway-test PYTHON=/home/seven/asl/.venv/bin/python
make persistence-test
python3 tools/run_scenarios.py
python3 tools/verify_sources.py
```

`results/radio_power_tests.log` records native regressions, separate-process persistence, original-codec interoperability and numerical parity. `results/radio_power_sanitizers.log` records ASan/UBSan with leak detection disabled for the documented host ptrace limitation. Further work is physical calibration, full broker/QoS lifecycle, richer association/failure profiles and timing-aware CPU/I2C execution. None is a prerequisite for the implemented host tests.
