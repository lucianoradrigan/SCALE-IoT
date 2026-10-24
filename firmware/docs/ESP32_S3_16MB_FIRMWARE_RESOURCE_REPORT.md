# ESP32-S3 with 16 MiB flash: reduced firmware resource and power report

Date: 2026-10-23. Project: Nebula FPGA IoT Testbench.

## 1. Scope and physical reference

This report assumes an **ESP32-S3-WROOM-1-N16**, with 16 MiB flash and no PSRAM.
The user specified flash capacity, not an exact module marking; N16 is an
explicit reference assumption. N16R2/N16R8 variants require a different memory
and standby-power profile. Here “16 MB flash” means 16,777,216 bytes, or 128 Mbit;
it does not mean 16 MB of SRAM.

| Hardware property | Reference specification / project use |
|---|---|
| Main processor | Two 32-bit Xtensa LX7 cores; single-precision FPU |
| CPU clock | Hardware supports up to 240 MHz; this build uses **160 MHz** |
| Internal main SRAM | 512 KiB, shared between data and instructions; not all available as heap |
| ROM | 384 KiB, fixed chip firmware; not application flash |
| RTC SRAM | 8 KiB FAST + 8 KiB SLOW, separately managed |
| External flash | 16 MiB; reference module uses Quad SPI; compiled flash clock 80 MHz |
| External PSRAM | None assumed; disabled in the build |
| Connectivity | 2.4 GHz Wi-Fi 802.11b/g/n and Bluetooth LE; physical radios are not exercised by the fixture |
| Sensor interface | I2C; current virtual BMI transactions have a 400 kHz budget |
| Reference module | PCB antenna; 18.0 × 25.5 × 3.1 mm; −40 to 85 °C |
| Module supply | 3.0–3.6 V, nominal 3.3 V; separate BMI power model assumes 1.8 V |

Sources: [ESP32-S3 datasheet v2.2](https://documentation.espressif.com/esp32_s3_datasheet_en.pdf)
and [ESP32-S3-WROOM-1/1U datasheet v1.8, N16 variant](https://documentation.espressif.com/esp32-s3-wroom-1_wroom-1u_datasheet_en.pdf),
consulted 2026-10-23. The small RISC-V ULP is distinct from the main Xtensa cores.
The future FPGA RISC-V MCU is a functional port, not a cycle-identical ESP32.

Machine-readable assumptions are in `contracts/mcu_esp32_s3_16mb.json`. This is
descriptive metadata; it does not turn the host testbench into an Xtensa ISA
simulator or configure its synthetic operation counter to 160 MHz.

## 2. Evidence and what the build represents

A separate 16 MiB profile was compiled using ESP-IDF 6.0.2:
`platforms/esp32_s3/sdkconfig.16mb.defaults` and `build_16mb.sh`. The previous 4 MiB
build is preserved. Outputs are under `build/esp32_16mb/`; the log is
`results/esp32_s3_16mb_build.log`. No hardware was flashed or queried.

The ESP32 executable is a **continuous-inference functional fixture**: real C
DSP and TFLM kernels, trained model in flash, transactional virtual BMI sensor,
and a local publication sink. The native host build exercises all coordinator
modes, remote Config and virtual Wi-Fi/MQTT. These are different evidence scopes.
Physical ESP32 Wi-Fi/MQTT, a remote Config receiver, NVS persistence and physical
deep sleep are not linked into this target fixture. Linker garbage collection
removes unused configuration entry points. Consequently the linked image below
is a baseline, not a measured size for a complete production networking port.

Sizes come from the Xtensa ELF/map and target compiler, not host `sizeof` or the
ELF file's on-disk debug size. Runtime heap peak, stack high-water marks and real
execution latency remain unmeasured. Sources and reproducible outputs:

- `results/esp32_s3_16mb_resources.json`: binary fingerprint, target object sizes and memory regions.
- `results/esp32_s3_16mb_size.json`: ESP-IDF size report.
- `results/esp32_s3_16mb_archives.csv`: linked archive contributions.
- `results/esp32_s3_16mb_partitions.csv`: actual decoded partition table.
- `results/esp32_s3_coordinator_modes.csv`: six host-mode runs with actual TFLM.

## 3. Flash occupation and partition limits

| Item | Bytes | Interpretation |
|---|---:|---|
| Physical reference flash | 16,777,216 | Module capacity |
| Application binary | **260,464** | 1.552% of physical flash |
| Current factory app partition | 1,048,576 | A larger chip does not automatically enlarge this partition |
| Binary occupation of app partition | 24.840% | Remaining image capacity: 788,112 bytes |
| Current trained INT8 model | 6,328 | Already included in the application binary; do not add twice |
| Maximum accepted model file | 1,000,000 | API bound, not a guarantee that every such model fits the arena or app partition |

The factory app starts at 0x10000 and ends at 0x110000. NVS occupies 24 KiB and
PHY initialization 4 KiB. The default table leaves 15,663,104 bytes after the
factory partition unallocated, not automatically available to application
storage. Bootloader, partition table and reserved gaps also occupy addresses.
There are no OTA slots or dedicated model partitions in this profile.

Replacing the 6,328-byte embedded model with a 1,000,000-byte embedded model
would approximately increase the current image to 1,254,136 bytes, before code
or alignment changes. That would exceed the current 1 MiB app partition, even
though the physical flash is 16 MiB. A production model/OTA plan must enlarge
or redesign partitions and validate runtime operator/arena requirements.

RAW, INFERENCE and BOTH are runtime policies of shared code. Selecting RAW does
not erase model bytes, and sleeping does not shrink flash usage. A deliberately
separate RAW-only build could omit code/model storage, but no such size reduction
is claimed or measured in this report.

## 4. SRAM allocation: linked baseline and per-node objects

| Linker region | Static used | Linker-reported free | Meaning |
|---|---:|---:|---|
| DIRAM | 87,365 B | 254,395 B of a 341,760 B reported region | Includes .bss, .data and RAM-resident code |
| Dedicated IRAM region | 16,384 B | 0 B in this region | Vectors and executable code; this does not mean all SRAM is full |
| Main SRAM sum above | **103,749 B (101.32 KiB)** | Not a measured heap value | About 19.79% of nominal 512 KiB |
| RTC SLOW | 36 B | 8,156 B | Existing SDK reservation |
| RTC FAST | 24 B | 8,168 B | Existing SDK reservation |

The size tool reports configured usable regions; reserved areas, caches and
boot/system constraints explain why these totals differ from nominal SRAM.
Of the DIRAM total, .bss is 45,312 B, .data is 12,170 B and RAM code is 29,883 B.
The main task has an **8,192-byte configured stack**, allocated at runtime;
FreeRTOS task control blocks, idle/timer stacks, heap allocations and any future
Wi-Fi/TCP/MQTT/TLS buffers must also fit. The 254,395 B linker remainder is not
an observed free-heap or worst-case headroom figure.

The following sizes were compiled for the **32-bit Xtensa ABI**:

| Object type / purpose | Bytes |
|---|---:|
| `acquisition` | 48 |
| `command` | 44 |
| `controller` | 560 |
| `dsp` | 12,292 |
| `fw_app` | 21,448 |
| `ml_context` | 20,736 |
| `policy` | 32 |
| `radio_queue` | 2,344 |
| `sensor` | 656 |
| `services` | 240 |

The linked `app` and `model` globals are 21,448 B and 20,736 B respectively:
**42,184 B together**. The virtual sensor fixture adds 656 B plus an 8-byte clock.
Some control/queue types above are size probes for future integration; their
presence in this table does not mean the ESP32 fixture allocates those objects.

Within `fw_app_t`, the DSP scratch context is 12,292 B, the 2048-float input
window is 8,192 B, the feature vector is 80 B and the controller is 560 B.
These are nested allocations, already included in the 21,448 B object. The
512-byte pending-result buffer is likewise included in the controller.

`ml_context_t` reserves a 16,384-byte tensor arena, 4,096-byte interpreter storage
and target metadata/alignment. The current model reports 2,528 arena bytes used
in native tests; **the entire 16 KiB arena remains reserved**. This is not a
physical-board heap measurement. The host ABI context size differs from Xtensa,
so native host `sizeof` values must not be used as ESP32 SRAM measurements.

## 5. Coordinator modes and resource behavior

| Runtime policy | Sensor and CPU work | Publication | Sleep trigger |
|---|---|---|---|
| RAW / continuous | Read and convert samples; DSP may remain enabled by `features_mode`; no model calls | Original Data2 at configured interval | No scheduled sleep |
| INFERENCE / continuous | Acquire full windows, real DSP and eligible TFLM invocations | Results only | No scheduled sleep |
| BOTH / continuous | Same DSP/inference plus sample publication | Data2 and results | No scheduled sleep |
| RAW / duty | Same RAW path during active period | Samples | Required admitted samples or active deadline |
| INFERENCE / duty | Complete actual feature/inference window | Results | Required admitted results or active deadline |
| BOTH / duty | Complete actual feature/inference window and sample work | Both | At least one sample and result per cycle, or active deadline |

All six policies retain the existing statically allocated application and model
buffers. The linked baseline footprint does not change when a policy flag
changes. Allocated memory is not the same as memory actively accessed: RAW
avoids model execution but does not release its static arena. No dynamic SRAM
peak by policy is claimed. Changes to sensor configuration or accepted policy
reset incomplete work according to the coordinator's configuration contract.

Power lifecycle:

```mermaid
flowchart LR
    A[ACTIVE: acquire / DSP / infer / publish] --> D[DRAIN: finish accepted transport work]
    D --> B[BMI: engines off + advanced power save verified]
    B --> P[Persist configuration and settle]
    P --> S[MCU + radio sleep; BMI suspended]
    S --> W[Wake: restore config and sensor]
    W --> A
```

During emulated sleep, MCU work counters and I2C accesses stop and the BMI stops
committing samples. The external physical signal generator continues. On real
ESP32 deep sleep, ordinary SRAM is not a persistent store: model context,
windows and transport state must be recreated; only explicitly retained data
can survive. The current 256-byte CRC checkpoint is a serialization contract,
not a claim that it is already stored using `RTC_DATA_ATTR` or physical NVS.
The 60 B linked RTC baseline does not include an implemented application sleep
checkpoint. Dynamic MCU/radio queues are drained with bounded failure handling.

### Coordinator power states and memory residency

| State | Flash | Main SRAM behavior | Current hybrid MCU coefficient | Sensor / radio treatment |
|---|---|---|---:|---|
| ACTIVE | Same installed image | Static buffers reserved; read/DSP/inference touch different subsets | 2 mW, synthetic | BMI active; radio follows actual virtual link states |
| DRAIN | Same installed image | Buffers and queues retained while finishing admissions | 2 mW, synthetic | BMI remains active until verified suspend; radio drains |
| SETTLE | Same installed image | CPU/system still awake; buffers reserved | 2 mW, synthetic | BMI suspended; radio disconnected; default fast profile has zero settle duration |
| SLEEP | Nonvolatile image retained | Physical main SRAM is not retained by default; host objects remain allocated for simulation | 0.0231 mW, datasheet anchor | BMI 0.0063 mW; no separate radio sleep term |
| WAKE | Boot/read/reload from flash | Host resets application/sensor; physical port must also recreate model state | 3 mW, synthetic | Account sensor reconfiguration and radio wake/reassociation separately |
| FAULT | Same installed image | Existing state remains allocated; no guaranteed release | 1 mW, synthetic | Use actual remaining sensor/radio states; not automatically low power |

These coefficients are inputs to `components/mcu/instrumentation/energy_model.c`, not measured ESP32
phase powers. In particular the synthetic active coefficient must not be used
to size a real supply or battery. SRAM figures in section 4 describe linked
reservations while powered, not powered retention across physical deep sleep.
A 16 MiB flash configuration changes storage capacity; it does not independently
supply a different RAM/phase power coefficient.

## 6. Estimated power by mode: reproducible host results

Each row below is a separate **12-second virtual experiment**, one node, same
nominal regressor seed, 1600 Hz acceleration / 400 Hz gyro, ±8 g / ±500 dps,
2048-sample windows, current trained model, MQTT QoS1, raw interval 1 s,
inference every window. Duty mode uses one cycle per wake, 5 s sleep and a 5 s
maximum active budget. These settings are selected through retained protobuf.
The host network seed is 655; the nominal physical fixture seed is 634529.
The fast timing profile uses zero settle delay and a 1 ms wake gate, not measured
ESP32 boot timing. Counts include modeled startup and wake behavior. The model
interpreter remains resident in the host across virtual sleep; physical model
reload and flash-access energy are not measured or resolved by this experiment.

| Telemetry / operation | Sensor reads | Real TFLM calls | MCU sleep fraction | Hybrid average power (mW) | Hybrid energy (J) |
|---|---:|---:|---:|---:|---:|
| RAW / continuous | 19,193 | 0 | 0.000% | 13.280082 | 0.159360984 |
| RAW / duty | 7 | 0 | 99.849% | 0.081365 | 0.000976385 |
| INFERENCE / continuous | 19,193 | 9 | 0.000% | 13.274942 | 0.159299298 |
| INFERENCE / duty | 4,097 | 2 | 78.588% | 2.881727 | 0.034580725 |
| BOTH / continuous | 19,193 | 9 | 0.000% | 13.294205 | 0.159530460 |
| BOTH / duty | 4,097 | 2 | 78.586% | 2.888434 | 0.034661212 |

**These averages are not estimates calibrated to a physical ESP32 board.** They
are outputs of the explicitly labeled hybrid testbench profile
`datasheet-sleep-v1-active-synthetic-uncalibrated`: active MCU is still 2 mW and
active radio terms remain synthetic. DSP and TFLM currently share that same
ACTIVE coefficient; their extra physical execution energy is not separately
resolved. These figures verify state accounting and policy effects, not true
ESP32 active consumption or inference energy savings.

A RAW cycle is one admitted sample; an INFERENCE/BOTH cycle requires a full
2048-sample feature window. Therefore the duty rows do not hold captured
information volume constant. They must not be interpreted as an efficiency
ranking at equal sensing workload. Broker receipts also include control/notice
publications; they are not telemetry-only counts.

The power calculation is `E = sum(P_state * duration_state)` independently for
MCU, sensor and radio; `P_average = E_total / 12 s`. Full component energies and
durations are in the CSV. Real instruction counts and ESP32 wall-clock timing
are not inferred from virtual host timestamps.

## 7. Physical electrical reference and a calibration-ready interpretation

| Phase / condition | Datasheet reference at 3.3 V | Converted reference power |
|---|---:|---:|
| RF clock-gated, 160 MHz, dual-core idle | 27.6–42.3 mA | 91.08–139.59 mW |
| RF clock-gated, 160 MHz, one core executing 32-bit accesses | 39.9–54.6 mA | 131.67–180.18 mW |
| Wi-Fi HT20 receive, peripheral clocks off / CPU idle | 88 mA | 290.4 mW |
| Wi-Fi HT20 MCS7 TX at 18.5 dBm | 283 mA peak reference | 933.9 mW |
| Deep sleep, RTC memory retained, RTC peripherals and ULP off | 7 µA | 23.1 µW |
| Deep sleep with RTC peripherals retained | 8 µA | 26.4 µW |

References: ESP32-S3 datasheet tables 5-7, 5-9 and 5-10, linked above. The two
CPU-current columns reflect different peripheral-clock conditions; the range
is not a statistical uncertainty interval. The CPU-access benchmark is not a
measurement of our DSP/TFLM code. TX values cannot be treated as average node
power. These are **whole-chip operating references**: do not add an extra CPU
current to Wi-Fi values as if the radio were a separate ESP32 chip.

The BMI reference profile uses 685 µA × 1.8 V = 1.233 mW for both sensors in
normal mode and 3.5 µA × 1.8 V = 6.3 µW in suspend. Engines off with APS disabled
is configuration mode, 120 µA × 1.8 V = 216 µW. Source:
[Bosch BMI270 datasheet rev. 1.6, tables 2 and 6](https://www.bosch-sensortec.com/media/boschsensortec/downloads/datasheets/bst-bmi270-ds000.pdf).

Thus the profile's chip-plus-BMI **sleep reference is 29.4 µW**, before flash,
regulator, board, pull-up, LED and supply-conversion overhead. It uses separate
3.3 V MCU and 1.8 V sensor rails; it is not a measured common-rail board current.
Radio sleep adds zero separately because its off-state is already included in
the ESP32 sleep anchor. A 16 MiB flash chip has its own vendor-specific active
and standby behavior; capacity alone is insufficient to choose that current.

For calibrated estimates, instrument the specified board at 160 MHz, record
actual durations and currents for read/DSP/TFLM/TX/RX/wake/idle/sleep, flash
state and regulator overhead, then evaluate held-out modes. A duty-cycle model
should use `E_cycle = E_capture + E_DSP + E_infer + E_TX/RX + E_wake + P_sleep*T_sleep`
with non-overlapping chip states. Association, retransmissions and mode changes
must be included. Increased flash capacity does not imply increased SRAM or a
known proportional power change.

## 8. Reproduction and remaining measurements

Build the separate target with ESP-IDF activated:

```sh
platforms/esp32_s3/build_16mb.sh
```

Generate the host mode evidence:

```sh
make ml-build
./build/ml/report_mcu_modes > results/esp32_s3_coordinator_modes.csv
```

Extract target-ABI resources with tools on PATH or explicit prefixes:

```sh
python tools/report_esp32_resources.py \
  --tool-prefix /path/to/xtensa-esp32s3-elf- \
  --idf-python /path/to/esp-idf-python
```

The report script asserts the 16 MiB / 160 MHz / no-PSRAM configuration and
cross-checks probed object sizes against linked globals. It records SHA-256 of
the map and binary so a later build cannot silently reuse these numbers.
The current image SHA-256 is `4093f22839c4b8190f6f74002a336cc2f17b97c965175cb595d549dc5f8f3489`.

Executed: independent 16 MiB compilation/link, map/archive/partition extraction,
Xtensa ABI probes and six native policy experiments with real model invocation.
Remaining: physical flashing, free/minimum heap and largest block, task stack
high-water marks, actual DSP/inference/read latencies, physical sensor/network
integration and measured current. No battery-life or peak dynamic SRAM claim
is made from the present evidence. The original repositories remain untouched.


## Optional SPI SD extension

The node now supports a private SPI SD block connection; see
[SD interface](spi_sd_node.md). It is not instantiated by the ESP32 inference
fixture and unused driver code is removed by the linker; current resource
metrics remain the no-card fixture baseline. The Xtensa driver object is 32 B
plus sector-buffer stack use. A host card endpoint/backing image is testbench
memory, not physical ESP32 card storage. Flash capacity remains 16 MiB; card
capacity is a separate device. Power tables above exclude SD and must not be
presented as complete node power when a card is attached. The rebuild with SD
modules compiled is recorded in `results/sd_spi_esp32_build.log`.


## Subsequent communication-policy build

The store-and-forward update adds communication fields/capability state to the
portable application configuration. The separate `build/esp32_16mb_buffered`
fixture compiles to 260,560 B with 103,765 B static main SRAM, `fw_app_t` 21,464 B
and `fw_mcu_policy_t` 52 B. Its model context remains 20,736 B. Evidence is in
`results/esp32_s3_buffered_resources.json`; the earlier baseline tables and build
are preserved as dated evidence, not silently overwritten. The new fixture
still does not instantiate physical SD/network adapters; its linked size is
not a full production buffered node budget. SD power is still uncalibrated.
