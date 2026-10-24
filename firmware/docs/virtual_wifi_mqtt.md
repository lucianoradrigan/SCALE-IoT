# Independent Wi-Fi stations and MQTT sessions — host profile

The host can now represent 1–32 independent logical stations sharing one virtual AP and channel. `NEBULA_MAX_NODES` controls the compiled array capacity (default 32; supported mask capacity 62 stations plus AP). Runtime count is passed to `fleet_init`. All actors use 64-bit channel masks, including the AP at index 32 in the largest executed scenario. This is a host capacity result, not FPGA utilization or capacity evidence.

The physical destination architecture remains many logical stations → virtual AP/concentrator → one physical bridge Wi-Fi connection → real MQTT broker → Raspberry Pi. The new implementation provides the internal station/AP/session behavior; it does not create physical stations at an external AP or open a real broker socket.

## Enable and configure

```c
static fleet_t fleet;
fleet_init(&fleet, 16, 42);
if (fleet_enable_network(&fleet, 1) != FW_OK) { /* 0=QoS 0, 1=QoS 1 */
    /* Handle invalid/busy setup. */
}
wifi_link_profile_t weak = { -88, 5, 1, 250, 50 };
fleet_set_link(&fleet, 3, &weak); /* RSSI dBm, SNR dB, Mbit/s, packet PER, ACK PER */
fleet_set_hidden(&fleet, 1, 3, 1); /* Symmetric hidden-station relation. */
fleet.ap_capacity = 12;
fleet_advance(&fleet, 6000000);
```

`fleet_init()` alone retains the previous fast link baseline so regression profiles remain comparable. `fleet_enable_network()` adds station/AP and MQTT behavior and requires empty radio queues and original-protobuf firmware. The original ESP32 MQTT telemetry and ConfigAck use QoS 0 (`protocols.c`); QoS 1 is an explicitly selected testbench extension. Legacy CRC-framed sample transport is excluded from this MQTT profile. Local DSP feature/inference diagnostics have their own bounded node `diagnostics` FIFO and cannot be published as original Data_2.

## Per-station behavior

`components/radio/wifi_station.c` owns MAC/IP identities, association state, timeouts, configured link parameters and counters. Each node gets a unique locally administered MAC and static logical address `10.42.0.<node>` (extended third octet when needed), independently of its original Nebula `virtual-N` identity. Addresses identify/routably distinguish model endpoints; no IP/DHCP stack is implemented.

States are OFF → SCAN → AUTH → ASSOC → CONNECTED, with BACKOFF on failed response, rejection or missing beacons. Probe/beacon discovery, logical open authentication and association request/response all occupy the shared channel. Association requires a preceding accepted authentication request. The AP rejects associations beyond `ap_capacity`; node retries do not disconnect established peers. Admission rotates among nodes, avoiding an AP queue preference based solely on node index.

Management frames use an internal four-byte `NW,version,message` representation, not complete IEEE 802.11 management-frame bytes. Response timeout is 20 ms; retry delay is 100 ms plus a deterministic node-specific offset. These are explicit uncalibrated experiment settings. There is no WPA authentication, key negotiation, roaming or DHCP timing.

The AP emits broadcast beacons every 100 ms when its queue has room. Beacons occupy airtime, do not wait for a MAC ACK and do not retry after collision/loss. Individual stations can miss beacons according to their PER; the default beacon timeout is 350 ms. An AP outage produces missed beacons and independent station disconnect/reassociation. Sleep/config transport closure puts a station OFF, frees its association and requires fresh association after wake. Radio RX duration includes beacon and addressed reception in the model.

## Channel and AP interaction

The shared CSMA/CA-inspired engine retains DIFS/SIFS, independent frozen backoff, contention windows, collision, retry limits and separate packet/ACK loss. Its deterministic PRNG now mixes high and low bits before selecting power-of-two contention-window slots. Testing at eight nodes exposed repeated collisions from correlated raw LCG low bits; mixing removes that artifact while retaining deterministic seeds.

Each station has its own rate, packet PER and ACK PER. Addressed AP downlinks use the destination's link profile. The global and local packet losses combine as `1 - (1-global_PER)*(1-local_PER)`, in integer per-mille arithmetic. Rate changes alter actual scheduled airtime; RSSI/SNR are supplied metadata, with no invented calibrated mapping to PER or automatic rate adaptation. Defaults are -45 dBm / 35 dB / 6 Mbit/s / zero local PER, labeled model inputs, not signal measurements.

The symmetric hidden-node matrix controls carrier sensing. A station hidden from every current transmitter may continue its backoff and start during another data transmission. Overlapping transmissions collide at the common AP. Collision groups occupy the medium until their latest data end; the model conservatively groups chained overlaps instead of resolving individual PHY waveforms or capture. AP ACK periods remain visible and freeze hidden stations too. The unit test uses staggered starts: hidden nodes overlap and collide, while visible nodes defer. `results/hidden_station_trace.csv` records the executed case.

The AP's downlink and optional manually consumed concentrator output remain bounded at four frames. Queue saturation can lose a response independently of accepting a publish at the broker model. The inherited application-FIFO-as-MAC-backpressure abstraction remains explicit; physical hardware can MAC-ACK a packet before application delivery. There is no PHY waveform, NAV/RTS/CTS, spatial capture, propagation, calibrated fading, EDCA scheduling or exact commercial Wi-Fi conformance.

## MQTT subset and ACK separation

`components/radio/mqtt_session.c` implements bounded MQTT 3.1.1 packet encoding/decoding and per-node client state. Binary packets include CONNECT/CONNACK, SUBSCRIBE/SUBACK, QoS 0/1 PUBLISH, PUBACK and PINGREQ/PINGRESP. The wire encoding is based on the [OASIS MQTT 3.1.1 specification](https://docs.oasis-open.org/mqtt/mqtt/v3.1.1/os/mqtt-v3.1.1-os.html), notably sections 3.1, 3.3–3.4, 3.8–3.9, 3.12–3.13 and 4.4. A bounded original Data_2/ConfigAck protobuf is the unchanged PUBLISH payload. This is a tested packet/session subset, not a complete MQTT client or conformance claim.

Each station has a unique client ID, topics, subscription state, monotonically allocated 16-bit packet IDs (zero skipped), a four-message outbox, a single QoS 1 inflight message, keepalive and response/reconnect timers. CONNECT requests a persistent logical session (`CleanSession=0`); the in-process broker model preserves subscription/deduplication state across client reconnect and reports Session Present on CONNACK. The client deliberately resubscribes even when a previous subscription exists. Defaults are a 30 s keepalive, 500 ms response timeout and 100 ms reconnect delay. Shorter keepalive experiments encode a rounded-up whole-second CONNECT value and can send PINGREQ more often than that upper bound.

Admission, MAC ACK, broker receipt, PUBACK and application ConfigAck are different events. A broker outage still permits a successful AP MAC ACK, then the missing MQTT response times out. A deliberately lost PUBACK similarly leaves the client waiting although the broker has accepted the publish. Response timeout initiates a logical transport reconnect; the pending QoS 1 publish is resent after CONNACK/SUBACK with the same packet ID and DUP=1. It is not blindly retransmitted by a periodic MQTT timer on a healthy connection. The receiver keeps a single-inflight deduplication cache per node; this model avoids repeated application delivery in that tested case, without asserting MQTT QoS 1 provides exactly-once semantics. Stale-generation or unexpected valid MQTT responses are MAC-ACKed and ignored at the session layer rather than being reclassified as PHY failure.

The logical broker is in-process, with `broker_online` and independent `puback_loss_per_mille` fault controls. Transport establishment is abstract: TCP ordering/retransmission/connection setup, TLS, socket buffers, broker persistence to disk, QoS 2, multiple inflight publish concurrency, Last Will and general wildcard subscriptions are not modeled. A missing PUBACK experiment represents response/transport failure followed by reconnect; it is not a claim about packet loss through an intact TCP stream. Actual external MQTT remains the future bridge responsibility.

Original topic routing is `/topic/nebulaedge/{identity}/data`, `/config` and `/config/ack`. Incoming Config PUBLISH is delivered to the subscribed node, decoded in MCU C and applied by actual I2C writes. ConfigAck returns as MCU-produced protobuf inside its own publish. The radio MTU is 512 bytes including MQTT headers/topic; oversized wrapped configurations are rejected before mutating retained state. Config downlink currently uses QoS 0. Subscription/redirection remains node-specific.

During sleep the broker model holds the latest retained Config. On resubscription after wake/reconnect it schedules that retained PUBLISH, preserving the RETAIN bit and the MCU's rule that retained timestamps cannot resynchronize its clock. MQTT RAM/outbox is discarded on modeled deep sleep, while ordinary transport reconnect preserves the QoS 1 inflight publish. Firmware configuration/clock still uses the separate CRC checkpoint module. Broker retention, channel history and MQTT sessions are not part of the MCU checkpoint and do not survive a concentrator-process restart.

Network delay also exposed a first-sample bug after live sensor range changes: a 1600 Hz accelerometer could become ready while the 400 Hz gyro still contained old-range raw bytes. The sensor model now clears each group's DRDY on configuration, and the portable driver waits for its first fresh gyro after reconfiguration before applying the new sensitivity. Later accel reads may reuse the slower gyro sample. A dedicated test and unchanged original Raspberry decoder verify this behavior; no monitor supplies preconverted samples to firmware.

## Evidence and reproduction

```sh
make test parity
make gateway-test PYTHON=/home/seven/asl/.venv/bin/python
make network-scenarios
python3 tools/check_network_sanitizers.py
python3 tools/verify_sources.py
```

`tests/test_wifi_mqtt.c` verifies:

- Golden MQTT bytes, malformed packet bounds, big-endian IDs and DUP/QoS handling.
- Independent 1/4/8/16/32-station association, subscription and simultaneous protobuf publish/PUBACK; deterministic replay.
- Per-node rate/PER faults, packet/ACK versus PUBACK separation, upstream broker failure, reconnect redelivery and keepalive.
- Bounded outbox backpressure visible at MCU admission, AP capacity/rejection/recovery, beacon loss and hidden-node overlap.
- Targeted Config, MCU protobuf ACK, local-only DSP diagnostic handling, sensor freshness and sleep/reassociation/retained delivery.

`tests/test_gateway_codec.py` exercises both the direct baseline and Wi-Fi/MQTT QoS 1 path with three sensor/version/epoch profiles, the unchanged original DataCodec, captured binary I2C bytes and physical commit evidence. `results/wifi_mqtt_tests.log` records executed checks. `results/wifi_mqtt_sanitizers.log` records ASan/UBSan (leak detection disabled for the documented host ptrace limitation) and a separately compiled four-node capacity profile.

`make network-scenarios` runs real acquisition, six-axis register conversion and original DSP for six virtual seconds at 1/4/8/16/32 nodes. CSV files `results/wifi_mqtt_*_nodes.csv` report actual executed host counters, model energy and trace overflow. They do not assume all publishes complete by the end of a congested run. Each node computes at least one actual DSP window; feature diagnostics remain local. Results are synthetic model evidence, not measured physical throughput/latency/current. The selected rate/queues/load saturate before 32 nodes; those overflows are retained in the report.

Trace events include AP_ASSOC_ACCEPT/REJECT, WIFI_DISCONNECT, MQTT_CONNECT/SUBSCRIBE/PUBLISH, BROKER_PUBLISH, MQTT_CONNACK/SUBACK/PUBACK/PINGRESP and PUBACK_LOST in addition to MAC events. The bounded trace reports truncation via `trace_overflows`; long-run CSV counters remain available when trace storage fills. `results/wifi_mqtt_sleep_trace.csv` is a short lifecycle capture.

A trained local inference extension now adds original typed InferResult (0x07) publishes on `/infer/result`, with original-codec tests and private TFLM node contexts. See [ml/README.md](../ml/README.md). Feature diagnostics remain local; a model result is not a diagnostic feature frame.
