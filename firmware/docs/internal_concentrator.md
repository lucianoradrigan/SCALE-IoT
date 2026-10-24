# Internal fleet concentrator and one physical MQTT uplink

Implementation evidence: 2026-10-24.

## Current implementation

The new opt-in mode separates virtual station/session behavior from physical
uplink confirmation. `components/concentrator/fleet_gateway.c` is a portable, heap-free C reference
concentrator; `platforms/host/network.c` integrates it with the shared virtual radio.
`platforms/host/gateway_host.c` exposes the framed link; `tools/mqtt_bridge/mqtt_uplink.py` runs one
MQTT 3.1.1 client over TCP, optionally TLS, using the Python standard library.
It requires no installed paho package. No sensor/DSP/inference algorithm is
performed by the bridge, and no protobuf measurements are rebuilt there.

```mermaid
flowchart LR
    N[Independent MCU + BMI + SD nodes] <-->|Virtual radios and contention| C[C concentrator: private queues and registry]
    C <-->|NBG1 framed link| B[One MQTT uplink client]
    B <-->|One TCP connection over the physical network| G[Broker and Raspberry Pi gateway]
```

This is implemented and verified in host. It is not synthesized RTL, not an
Xtensa ISA emulator, and not running on a selected FPGA/Wi-Fi module. The C
interfaces and byte contract are intended for a subsequent soft-core or RTL
FIFO adapter. Python requires an appropriate SoC/companion/Linux host; it does
not run directly as FPGA logic. The physical transport/pins depend on the board.

The previous baseline virtual broker and manual test FIFO remain available.
`fleet_gateway_enable(fleet, epoch)` selects the new external mode after
`fleet_enable_network(fleet, 1)`. It rejects QoS0 and the old manual-concentrator
mode rather than silently combining acknowledgement semantics.

## Identity, queues and arbitration

The registry binds each logical source index to its `device_id`. Default
capacity is 32 nodes, with four complete records per node. A noisy/full node
cannot consume another node's reserved queue. Arbitration is round robin after
each upstream confirmation. There is one globally leased record for the
physical uplink; reading it again returns the same immutable token and bytes.
Per-node order is retained, and wrong source/protobuf identity is rejected.

Supported topics preserve the original gateway convention:

| Channel | Physical MQTT topic | Payload |
|---|---|---|
| Data / sleep notice | `/topic/nebulaedge/{id}/data` | MCU typed Data2, or original `[4,'d','s']` notice |
| Config acknowledgement | `/topic/nebulaedge/{id}/config/ack` | MCU ConfigAck protobuf, without a type byte |
| Inference result | `/topic/nebulaedge/{id}/infer/result` | MCU typed InferResult |
| Downlink configuration | `/topic/nebulaedge/{id}/config` | Unchanged Config protobuf |

The bridge subscribes once to `/topic/nebulaedge/+/config`. The concentrator
checks that the embedded Config identity matches its topic identity and routes
only to the registered node. It does not interpret model decisions or apply
configuration itself. Retained Config is cached by the existing per-node
service for sleeping/offline stations and delivered when they subscribe again.
Unknown identities and malformed/mismatched payloads are rejected. Versioned
MCU ConfigAck still determines application success. Model transfer/infer-request
channels and broker discovery/auto-provisioning remain future work.

## Confirmation and backpressure contract

The acknowledgement chain is now:

1. Virtual MAC reception: frame reached the internal concentrator.
2. Concentrator queue admission: bounded local RAM accepted it.
3. NBG1 lease: bridge may attempt the physical MQTT publication.
4. External broker PUBACK: actual physical-session QoS1 confirmation.
5. Concentrator confirmation: lease removed; virtual PUBACK queued to that node.
6. Node receives virtual PUBACK: a store-and-forward node may retire its SD record.

Steps 1–3 cannot substitute for step 4. While the broker is unavailable, the
lease remains stable and the node receives no premature PUBACK. On reconnect
the bridge resends the pending physical PUBLISH with DUP and the same physical
packet id. Pending/recent virtual duplicates are checked against the original
bytes; a locally replayed already-confirmed DUP can be acknowledged without a
second upstream publication. Caches are bounded; reset/application-level exact
once semantics are not promised. QoS1 permits duplicates after lost ACKs.

When the upstream is slow, per-node concentrator queues fill, virtual session
ACK waits grow and MCU radio outboxes apply backpressure. Optional SD policies
retain pending records until the full confirmation chain completes. A local
live producer can still reject/drop new admissions under saturation, according
to its existing policy; the concentrator does not invent infinite storage.
Stats expose per-node accepted/duplicate/full counts and total confirmed,
rejected and stale-ACK counts. Full admission is modeled as unavailable receive capacity at the
virtual MAC; a physical AP can MAC-ack independently of application queue
acceptance. That receive-buffer abstraction is not a full Wi-Fi stack model.
The current dedup contract assumes the virtual MQTT client keeps its packet
state across reconnects. Independent client cold reset with identifier reuse
requires a node-incarnation/resynchronization extension before hardware use.

The bridge bounds the physical parser, local stream buffers and pending Config
requests (64). It acknowledges a QoS1 downlink delivery to the broker only after
local routing/cache acceptance. Temporary queue/offline errors retry; invalid
commands increment rejection counters. This transport ACK is not a node
ConfigAck. RAM cache acceptance is not a flash durability guarantee.
The physical client is a constrained QoS1 prototype, not a full MQTT library;
QoS2, persistent client state across process restarts and MQTT 5 are absent.
TLS/auth options are available but were not exercised against a real server.
The intended protocol semantics follow the
[OASIS MQTT 3.1.1 specification](https://docs.oasis-open.org/mqtt/mqtt/v3.1.1/os/mqtt-v3.1.1-os.html).

## Link and timing boundary

The byte layout is specified in
[concentrator_bridge_protocol.md](../contracts/concentrator_bridge_protocol.md).
It includes version, boot epoch, stable lease token, node index, identity,
channel, virtual-delivery timestamp, bounded payload and CRC. No process pointer
or native struct memory is sent. Independent C and Python codecs are tested
with fragmentation, concatenation, malformed input and CRC rejection.

The host process advances virtual time using elapsed monotonic wall time,
catching up in bounded steps. It emits only packets already delivered by the
virtual radio. Socket/pipe slowness does not silently block MCU emulation: it
becomes queue/ACK backpressure. The bridge forwards after receiving the lease;
it does not interpret `virtual_us` as an absolute wall clock. A future faster-
than-real-time FPGA must explicitly choose its time-release policy.

Virtual source/medium timestamps remain separate from measured software wall
time from bridge receipt to upstream PUBACK. `upstream_wall_us_total/max` include
connection/queue/retry waiting and are not Wi-Fi airtime or Raspberry Pi database
latency. Do not add both wall and virtual waiting intervals as if they were
independent physical costs. Physical FPGA, bridge and radio power remain
unmeasured and separate from logical node estimates.

## Run on an unrestricted machine / board companion

```sh
make platforms/host/gateway_host
python3 tools/mqtt_bridge/mqtt_uplink.py --host 192.168.1.20 --port 1883 \
  --nodes 4 --duration 60 --stats results/physical_uplink_run.json
```

The broker must permit this single bridge client to publish/subscribe to the
registered node topics. The default client id is `nebula-fpga-bridge`; use a
unique `--client-id` for another independent fleet. Optional flags: `--tls`,
`--cafile`, `--username`, `--password-env` (passwords are not logged).
The default host demo generates raw packets from real virtual sensor/MCU code, initially
at 100 ms per node, while performing its actual DSP windows. Its limited
`--duration` run does not promise to flush every outstanding RAM record on exit.

For complete local model/SD nodes, build and select the optional backend:

```sh
make ml-build
python3 tools/mqtt_bridge/mqtt_uplink.py --host 192.168.1.20 --nodes 4 --duration 60 \
  --firmware build/ml/gateway_host_ml --sd
```

This backend attaches the actual trained TFLM model with a private interpreter
per node, 1600 Hz accelerometer and 400 Hz gyro; it defaults to BOTH telemetry.
`--sd` explicitly formats a private reserved 128-sector host test image per
node, enabling remote STORE_FORWARD/SD_ONLY policies. It does not format a
physical card. The default no-model backend rejects unavailable model modes.
SD_ONLY/STORE_FORWARD capability is not enabled unless `--sd` is selected.
The optional images are host backing media, not per-MCU physical SRAM.

Retained duplicate Config ACK/subscription synchronization does not pause
continuous SD acquisition. A fresh configuration still resets affected DSP
work. This prevents short communication windows from repeatedly invalidating
a 2048-sample inference window. The full integration test exercises this with
250 ms offline intervals, actual inference and SD replay.

A future UART/SPI/AXI-stream driver replaces host stdin/stdout and preserves the
same lease/confirmation protocol. One physical network connection transports
all logical node identities; it does not create 32 physical Wi-Fi stations.

## Executed evidence and limits

- `tests/test_fleet_gateway.c`: sender validation, queue bounds, immutable lease,
  stale ACK/epoch rejection, 32-node fairness, targeted/retained Config and
  actual SD-to-upstream-to-node PUBACK retirement chain.
- `tests/test_mqtt_uplink.py`: a real four-node C fleet process exchanges MQTT
  bytes with a minimal protocol fixture over OS socketpair streams. Original
  protobuf bindings decode all identities; targeted Config receives an actual
  MCU acknowledgement. A simulated broker disconnect after acceptance loses
  its PUBACK; the same leased record is retried with DUP and confirmed later.
- With `--with-ml`, the stream test additionally launches four TFLM/SD nodes,
  receives a gateway-selected STORE_FORWARD policy and verifies inference
  packets and actual SD retirement through the same MQTT byte stream.
- `tests/test_ml.c`: three nodes execute actual TFLM and pass unchanged
  InferResult bytes through the concentrator and explicit upstream confirmation.
- The portable C module compiles with the Xtensa compiler as well as host C.
  Target ABI probe: gateway state 90,424 B, per-node state 2,824 B, event 544 B,
  bridge-message object 608 B. These are software object sizes, not FPGA BRAM,
  LUT or timing utilization, and are separate from per-node MCU RAM budgets.

**Environment limitation:** TCP socket creation and send/receive network
syscalls are blocked in this sandbox; Mosquitto is not installed. The executed
MQTT test uses a minimal broker fixture over socketpair with descriptor I/O.
It does not validate TCP, TLS, real Mosquitto, Raspberry Pi services, physical
Wi-Fi or FPGA hardware. The TCP client path is implemented for an unrestricted
runtime, and remains to be exercised there. No external messages were sent.

Logs: `results/concentrator_full_tests.log`, `concentrator_tests.log`,
`mqtt_uplink_tests.log`, `concentrator_sanitizers.log`, `mqtt_uplink_summary.json`
and `concentrator_target_sizes.txt`. Core tests are in `make test`; use
`make bridge-test PYTHON=<protobuf-enabled Python>` for basic stream integration
or `make bridge-ml-test PYTHON=...` for the full TFLM/SD backend. The latter
writes `results/mqtt_uplink_ml_summary.json`.
