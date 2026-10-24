# Verification matrix — actual P0 coverage

| ID | Status | Evidence / remaining gap |
|---|---|---|
| T01 | HOST PASS | init, registers/ranges, runtime writes in test_fw/test_config/test_p0; no bus waveforms |
| T02 | HOST PASS | exact full-state deterministic replay; independent Python AR oracle, 30000 ticks |
| T03 | HOST PASS | remote 400→1600 changes register commit count independently of physical clock |
| T04 | HOST PASS | 40 commits, 10 reads, 30 overwrites in 100 ms |
| T05 | PARTIAL | coherent transaction snapshot retained across next update; no mid-byte update test without timed bus |
| T06 | PARTIAL | injected I/O error/timeout, unchanged output and recovery; no electrical bus-busy/stuck-line test |
| T07 | HOST PASS | 20 real features, three Python golden vectors, private contexts; real CPU cycles unavailable |
| T08 | HOST PASS | irregular consumption discards partial window; no silent FFT on gaps |
| T09 | HOST PASS | gateway mock→RX→MCU→I2C→ACK, stale/CRC rejection; no MQTT |
| T10 | HOST PASS | bounded RX/TX, overflow, pending ACK; legacy data admission failure counters |
| T11 | PARTIAL | 2–4 private queues on non-overlapping serialized channel; no collision/DCF model |
| T12 | HOST PASS | ideal vs seeded PER and 100% failure; bounded retries and terminal drops |
| T13 | PARTIAL | remotely configured sleep suspends sensor and restores firmware config on wake; original transport/settle delays not reproduced |
| T14 | PARTIAL | offline actual Config/C firmware/Data_2 round-trip through original DataCodec passes; broker/network not run |
| T15 | PARTIAL | virtual timestamps, operation proxies, bus budgets and wall export separated; no full event latency distribution |
| T16 | PARTIAL | actual host scenarios 1,2,4; 8–64 not run; no RTL/resources |
| T17 | PARTIAL | illustrative PΔt energy export only, synthetic parameters; no calibration or detailed MCU states |
| T18 | NOT RUN | no RV32 toolchain/core/BSP/RTL |
| T19 | HOST PASS | independent config/window/FFT/sensor state; serialized C execution, no concurrent cores |
| T20 | UNAVAILABLE | explicit ML_NOT_IMPLEMENTED; no model/backend validation |

`make test parity` is the main reproducible command. AddressSanitizer + UBSan also passed for test_p0 with `ASAN_OPTIONS=detect_leaks=0`; default LeakSanitizer failed because ptrace prevents its operation in this environment (results/sanitizers.log). This is a tooling limitation, not a suppressed application assertion. No heap allocation exists in the P0 path. Full timed I2C, target IRQ and physical validation remain required.

During development, two test expectations were corrected: the ODR reconfiguration is applied at 125 us, so seven 625-us commits occur before 5 ms; a 100-Hz scenario must explicitly set its initial acquisition deadline to 10 ms. Final tests preserve the actual scheduler phase rather than pretending configuration happens at zero time.

## Updated software realism coverage

`test_services` adds idempotent original Config semantics, retained/fresh clock, failure recovery, configurable sleep, source-compatible sleep notice, sensor suspend/restart, CRC retention, radio state and energy conservation, actual power bits, exact gyro 3200-Hz schedule and enqueue metadata preservation. `make gateway-test` validates T14's codec subset offline against original DataCodec; no broker test is claimed. Source-equivalent timing, bit-level I2C and physical calibration remain partial. Results are in results/firmware_realism_tests.log; scope and current canonical status supersede the earlier P0 coverage snapshot above.

## Current inertial/protobuf validation

`test_inertial_pipeline` and the rewritten gateway test supersede the earlier bridge-reconstruction proof: actual original Config enters C, actual binary I2C bytes pass through the driver, and actual MCU-packed protobuf leaves C. Original DataCodec decodes the unchanged payloads. Independent physical-unit and signed-int16 reference checks cover all six axes and multiple ODR/range/version profiles. New logs: results/inertial_protobuf_tests.log and inertial_pipeline_sanitizers.log. The 6-axis AR oracle checks 180000 outputs; no physical calibration is implied.

All nominal BMI270 full-scale combinations are additionally verified by test_bmi270_ranges: 20 range pairs ×9 physical cases. Source parameters are explicitly synthetic/unfitted. See regressor_data_and_bmi270.md and results/bmi270_range_sensitivity.csv.
