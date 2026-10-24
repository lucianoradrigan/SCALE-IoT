# Configurable acquisition, SD buffering and scheduled communication

## Working behavior

The coordinator now separates telemetry content from communication timing.
The MCU can acquire sensor samples and run the existing real DSP/TFLM path while
its own simulated Wi-Fi station is off. Final MCU protobuf packets go through
SPI to a persistent SD queue. At the configured interval or queue threshold,
the coordinator wakes that logical radio, associates, connects/subscribes MQTT,
uploads a bounded batch and switches it off again. Other nodes and the shared
concentrator remain independent.

| Communication policy | Capture / processing | SD | Logical radio |
|---|---|---|---|
| LIVE (0) | Existing RAW / INFERENCE / BOTH path | Existing backlog drains first; new packets join it until drained | On |
| SD_ONLY (1) | Same actual acquisition/processing | Store produced packets | Off after configuration ACK/drain |
| STORE_FORWARD (2) | Same actual acquisition/processing | Store produced packets and retain unacknowledged data | Off between scheduled upload windows |

This implements configurable profiles, not arbitrary user-supplied scripts.
The new SD policies require continuous MCU operation, an explicitly attached
and mounted spool, and the virtual network in MQTT QoS1 mode. They keep the MCU
and BMI awake while the radio sleeps. Combining them with MCU deep sleep is
currently rejected; sleeping the MCU cannot simultaneously acquire samples.
The previous no-spool LIVE continuous/duty-cycled paths remain available.

Content selection remains RAW / INFERENCE / BOTH. Sensor ODR, MCU acquisition,
raw packet production, inference cadence and upload schedule are independent.
The legacy `send_interval_s` now throttles raw packet production whether its
sink is radio or SD. At 1 s, every acquired sample can still contribute to DSP,
but only one raw snapshot per second is stored. Set zero to produce a packet
for every acquired sample, subject to storage/backpressure limits. Inference
results are generated from actual windows; no results are precomputed.
Feature diagnostic frames remain local diagnostics and are not spooled.

## User parameters and protobuf

`contracts/mcu_policy.proto` adds the following fields to McuPolicy without changing
original Config/Data2/InferResult field numbers:

| Policy field | Meaning |
|---|---|
| version | 2 for SD communication; version 1 LIVE remains supported |
| communication (10) | LIVE, SD_ONLY or STORE_FORWARD |
| upload_interval_ms (11) | Radio-off interval after a window closes; 1 to 86,400,000 ms |
| upload_window_ms (12) | Total online/connect/upload budget; 1 to 3,600,000 ms |
| upload_max_records (13) | Maximum records in a batch; zero uses the pending snapshot |
| upload_threshold_records (14) | Optional early upload when backlog reaches this count; zero disables it |

A batch snapshots the pending count when it opens. New acquisitions can continue
joining SD and do not extend that batch indefinitely. Upload duration includes
reassociation and MQTT connection; choosing too short a window can prevent any
useful upload. At its deadline the coordinator waits for an in-flight node TX
descriptor to finish, then cancels queued transport admissions while preserving
the SD backlog. A threshold may shorten the offline interval by explicit policy.
An empty queue leaves the radio off until data are available.

ConfigAck now advertises `policy_supported_version=2` and echoes the actual
active policy. Old version-1 LIVE messages continue to work. Advanced fields
with policy version 1 are rejected by the new firmware; new gateway helpers
select version 2 and compare the complete active policy, so older firmware
cannot silently ignore a requested offline/SD mode. Configuration versions
remain monotonic; duplicates remain idempotent.

Example: produce a raw snapshot each second, store for 60 seconds with Wi-Fi
off, upload at most 100 queued packets in a 10-second window:

```sh
/home/seven/asl/.venv/bin/python tools/mqtt_bridge/policy_config.py \
  --id virtual-1 --version 3 --telemetry raw --operation continuous \
  --communication store-forward --send-interval-s 1 \
  --upload-interval-ms 60000 --upload-window-ms 10000 \
  --upload-max-records 100 --upload-threshold-records 0 \
  --output /tmp/virtual-1-store-forward.pb
```

Publish these unchanged bytes on `/topic/nebulaedge/virtual-1/config`; the
physical MQTT bridge remains future work. Native tests exercise the actual
virtual QoS1 downlink. The same profile can select `--telemetry inference` or
`both` with an attached resident model. SD_ONLY deliberately has no scheduled
reception opportunity: changing it requires local control. For STORE_FORWARD,
remote retained changes are received in the next online subscription window.
Configuration ACK admission/drain precedes the initial radio-off transition;
a bounded initial control grace also prevents indefinite arming.

## Persistent queue and delivery contract

- Portable C queue: `components/mcu/storage/fw_sd_spool.c`; scheduler: `components/mcu/coordinator/fw_communications.c`.
- Platform adapter: `platforms/host/store_forward.c`; existing MCU `fw_send_bytes` routes
  only typed Data2/InferResult packets into SD when policy or backlog requires it.
- Caller-owned reserved card image: enable with `fleet_sd_spool_enable(fleet,
  node, format_reserved_image)`, after SD attachment and QoS1 network setup.
  `format=1` explicitly initializes the reserved region; mount never auto-formats.

Two alternating metadata sectors contain `NSQ1`, a 64-bit generation, geometry,
node binding, monotonic head/tail counters and CRC16. Remaining sectors form a
bounded ring using the existing `NSD1` records. Firmware writes the packet
record, then synchronizes metadata before reporting SD admission success. On
mount it validates both snapshots and uses the highest valid generation. It
verifies record sequence and CRC before replay. Reuse is permitted only after
retirement. Counter exhaustion stops appends instead of silently wrapping.
Corruption of a latest header can fall back to an older snapshot; this is not a
bit-rot-proof filesystem, and sequence mismatch stops replay rather than
silently accepting an overwritten record.

The original protobuf bytes, identity, config/model versions and sensor epoch
are unchanged during upload. SD capture time also becomes the transport
creation timestamp, so end-to-end latency includes storage residence.
The queue keeps one SD record in flight; MAC ACK or MQTT queue admission does
not delete it. **Only a matching MQTT PUBACK permits durable head advancement.**
This confirms broker acceptance, not Raspberry Pi database/application commit.

If the broker is offline, a PUBACK is lost, or the upload window expires, the
record remains queued. After reconnect it can be sent again. Delivery is
**at least once**, not exactly once: broker/application duplicates are possible
when acceptance succeeded but its ACK was lost. Original Data2 has no durable
queue-sequence field for global application deduplication; an explicit gateway
envelope would be needed for that stronger contract.

When SD is full, capture pauses rather than overwriting pending records. On
resumption the acquisition monitor rejects sample gaps for DSP windows. Thus
finite storage does not guarantee uninterrupted sensing. Storage I/O failure
latches the spool unmounted, pauses further capture and exposes error counters;
remount/reconciliation is required. A packet whose write failed was not
acknowledged as durably stored. Ambiguous metadata completion is not treated as
success. No automatic destructive format or unbounded RAM backlog is used.

The SD card's completed sectors and queue metadata survive the model power
cycle and disposal/remount of the queue object. Full node cold boot must also
reattach the card image and restore configuration/model callbacks. New policy
fields fit within bytes 231–247 of the existing 256-byte CRC checkpoint
(extension marker 2); old marker 0/1 records remain readable. Metadata CRC is
not a physical NAND/torn-write or wear-leveling model.

## Scope, throughput and power

The SPI driver remains a functional byte-level block profile, not FAT/NDJSON.
Automatic packet routing is now implemented for this reserved raw region; an
ordinary PC will not see these records as files. The host adapter still models
SPI clock budget without blocking the global sensor scheduler.

One sector per packet plus a metadata-sector update costs at least 1024 bytes
per admitted packet before command/status/busy overhead. At 4 MHz SPI this is
an ideal upper bound below 489 packets/s, before reads, retirement updates and
card programming delays. Storing a separate sector per sample at 1600 Hz is
not physically sustainable with this format/clock. Real high-rate raw capture
needs packed/batched records and measured scheduling; current tests do not
claim that throughput. Dimension the reserved region and production interval
for the required offline duration, and account for results and metadata too.

The radio-off state is independent from MCU sleep. Sensor/MCU remain ACTIVE
while radio state is SLEEP, and SD consumes power. Existing energy totals still
exclude SD and retain synthetic active MCU/radio coefficients; they are not
calibrated energy savings for this new workflow. Physical SPI, Wi-Fi, MQTT,
NVS/RTC and actual power measurements remain pending.

## Verification

`tests/test_store_forward.c` verifies timed radio-off acquisition, byte-exact SD
replay, PUBACK-only retirement, lost ACK/outage retry, finite upload windows,
full-card backpressure, local-only capture, remount after RAM/card power reset,
ring reuse, identity binding, write errors and the policy CRC checkpoint.
`tests/test_store_forward.py` sends generated v1/v2 protobuf through virtual
MQTT and checks active-policy ACKs and version rejection.
`tests/test_ml.c` additionally runs RAW / INFERENCE / BOTH with the actual
trained TFLM model through SD and scheduled radio upload on three nodes.

`results/store_forward_cycle.csv` records an executed offline/online/offline
cycle. Full logs: `store_forward_tests.log`, `store_forward_full_tests.log` and
`store_forward_sanitizers.log` (ASan/UBSan, leak detection disabled).
The updated portable sources compile for ESP32-S3 in a separate
`build/esp32_16mb_buffered` fixture; `results/store_forward_esp32_build.log`
records it. It is not flashed and does not instantiate the physical SD/MQTT
adapter. `results/esp32_s3_buffered_resources.json` records that fixture's
fingerprint and static allocations; the previous 16 MiB resource baseline is
preserved separately.
