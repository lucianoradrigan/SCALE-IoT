# Independent communication scheduling

The coordinator now supports measurement with the logical radio off, persistent
SPI SD packet storage and scheduled QoS1 upload. See
[store-and-forward](store_forward_coordinator.md) for protobuf v2 and delivery semantics.

# MCU application coordinator

`components/mcu/coordinator/mcu_controller.c` is portable C with private state in each `fw_app_t`.
It coordinates actual acquisition, original DSP, model invocation, publication
and the existing power lifecycle. It does not replace the model with canned
results. `platforms/host/radio.c` now calls `fw_mcu_tick`; the ESP32 functional fixture
calls `fw_mcu_step` in continuous inference mode.

## Policy

| Telemetry | Sample publication | Model invocation / result publication | Completed cycle |
|---|---|---|---|
| RAW | Original Data2 protobuf at `send_interval_ms` | Disabled | One admitted sample |
| INFERENCE | Disabled | Eligible complete DSP windows | One admitted inference result |
| BOTH | Data2 at `send_interval_ms` | Eligible complete DSP windows | At least one sample and one inference result admitted since the previous cycle |

Raw means acquired sensor measurements decoded by the MCU and packed using the
original Data2 schema. It does not mean bypassing binary I2C decoding or sending
precomputed DSP outputs. ODR, acquisition period, raw publication interval and
inference cadence remain separate settings. `features_mode` still controls DSP;
RAW can keep DSP enabled independently. Features are local diagnostic frames
only when `publish_features=1`. A zero policy selects legacy behavior for
existing fixtures and source comparison; select an explicit policy for new nodes.

Inference requires an attached resident-model callback and enabled DSP.
`inference_every_windows` selects every Nth complete 2048-sample window (0 means
1); `inference_interval_ms` adds a minimum invocation interval. The first result
still requires a complete real sensor window. There is no anomaly threshold
policy in this version. A model error increments failures and never produces a
substitute result.

Continuous mode remains active indefinitely. Duty-cycled mode requires
`cycles_per_wake`, `sleep_time_s` and a nonzero `max_awake_ms`. The controller
stops producers and requests DRAIN after the required cycles, or when the active
time budget expires. Thus BOTH cannot sleep merely because raw samples filled
the old send counter, and INFERENCE can sleep without raw publication.

Admission means accepted by the bounded transport queue, not MAC ACK or MQTT
PUBACK. The existing host lifecycle drains radio/MQTT queues, repeats the sleep
notice, suspends the sensor, saves the checkpoint, settles, sleeps, restores
configuration and restarts acquisition. Drain has its own bounded timeout;
transport failures remain observable. The active deadline bounds model and
network failure, not physical CPU execution time. Legacy send counters are
bypassed only for explicit MCU policies.

A failed inference admission retains the exact encoded packet in a private
512-byte slot and retries every 10 ms without invoking the model again.
Acquisition pauses while that slot is occupied; the acquisition monitor rejects
sample gaps when acquisition resumes. An active deadline can discard a pending
result and increments `abandoned_results`. There is no unbounded backlog.

## Configuration entry point

Use `fw_mcu_configure(app, services, acquisition, command, policy, now_us)` with
a newer command version. It validates model availability and policy before
applying sensor settings, retains the normalized command and rolls back the
policy on failure. Duty-cycle sleep settings come from the policy; continuous
mode disables scheduled sleep. Application configuration is serialized by the
caller; this API is not a concurrent RTOS command queue.

```c
fw_mcu_policy_t policy = {0};
policy.telemetry = FW_TELEMETRY_BOTH;
policy.operation = FW_RUN_DUTY_CYCLED;
policy.cycles_per_wake = 2;
policy.sleep_time_s = 30;
policy.max_awake_ms = 10000;
policy.inference_every_windows = 1;
/* Configure the command for the loaded model's ODR/range/RPM contract first. */
fw_status_t status = fw_mcu_configure(&app, &services, &acquisition,
                                     &command, &policy, now_us);
```

Run `fw_mcu_tick` when sensor-monitor metadata is available, or `fw_mcu_step`
when the platform schedules acquisition itself. Both gate acquisition on ACTIVE
and poll the cycle/deadline decision before and after processing. Platform code
must execute drain/suspend/retention/sleep/wake transitions; these are integrated
in the host adapter. The ESP32 fixture currently exercises continuous mode with
a local publication sink, not physical Wi-Fi, NVS or physical deep sleep.

Policy is stored in an extension of the existing 256-byte checkpoint, bytes
207–230, within its CRC. Old records with extension byte 207 equal to zero retain
legacy behavior. New records use extension version 1. Older executables do not
understand this policy extension and must not resume these records. Restoring a
model policy requires reattaching executable model callbacks/context after boot;
no function pointer or interpreter arena is serialized.

The original reference schema and NC2 command are unchanged. The isolated
`contracts/mcu_policy.proto` extends Config with field 20 and ConfigAck with fields
6-8. Gateway helpers and generated Python bindings now select the policy
remotely through the same virtual MQTT path. See `protobuf_policy_and_sleep.md`.
This is an explicit extension to source behavior: the original ESP32 source did
not implement this combined local sensor inference coordinator.

## Verification

`make test` includes `tests/test_mcu_controller.c`: all three telemetry modes,
continuous/duty-cycled operation, complete DSP before mixed-mode sleep,
sensor suspend, whole-fleet disposal/file restore, policy CRC corruption,
failed-model deadline, every-N-window inference and exact packet retry after
disconnection. The policy fixture callback is a test double, not model evidence.
`make ml-test` additionally exercises all three modes with the trained TFLM
model, sensor/I2C/DSP, QoS1 MQTT and continuous/duty-cycled policies.

Final verification command (all targets passed):

```sh
make test gateway-test parity ml-test \
  PYTHON=/home/seven/asl/.venv/bin/python \
  ML_PYTHON=/home/seven/post_doc/paper_federative/.venv-tf/bin/python -j4
```

`results/mcu_controller_final_tests.log` records the full run.
`results/mcu_controller_sanitizers.log` records a separate C controller run with
AddressSanitizer and UndefinedBehaviorSanitizer (leak detection disabled due to
sandbox constraints). `results/mcu_controller_esp32_build.log` records the
successful ESP32-S3 rebuild. The binary fingerprint is recorded in
`results/mcu_controller_summary.json`; it has not been flashed or measured.
