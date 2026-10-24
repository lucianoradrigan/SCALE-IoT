# Trained synthetic vibration fixture and on-MCU inference

A real TensorFlow model is trained, converted to TensorFlow Lite INT8 and executed by the actual TensorFlow Lite Micro reference runtime. Firmware remains C through `ml_firmware_infer`; the small C++ runtime adapter follows the original ESP32 runner's C-interface/C++-implementation design. This is not a replacement classifier written as rules, exported constant predictions or a Python inference shortcut.

## Delivered artifacts

| Artifact | Meaning |
|---|---|
| `artifacts/nebula_vibration_v1_int8.tflite` | Actual trained model, **6328 bytes**, below a strict decimal 1000000-byte maximum |
| `artifacts/nebula_vibration_v1.keras` | Saved training model; 1268 parameters |
| `artifacts/trained_model.c/.h` | Aligned immutable model bytes and normalization/shape metadata, linked into MCU flash/rodata |
| `artifacts/model_manifest.json` | Provenance, SHA-256/CRC32, splits, classes, tensor indices, metrics and sampling contract |
| `artifacts/model_manifest.pb` | Original-schema ModelManifest with SHA-256, normalization and golden self-test; exported for `esp32-virtual-1` |
| `artifacts/dataset.csv` | 576 feature windows generated through the actual C physical/sensor/driver/DSP pipeline |
| `artifacts/holdout.csv/.npz` | 120 held-out raw-feature vectors and TensorFlow Lite reference outputs |
| `artifacts/training_history.json` | Executed validation-loss history |
| `../build/esp32/nebula_sensor_inference.bin` | Compiled/linked ESP32-S3 functional-fixture firmware; **not flashed or run on a board** |

The model's SHA-256 is `0ca8b5f243504b7943b003493890235c29086b2000904ca5163434d23de67385`. The maximum applies to the `.tflite` weights/graph artifact, not runtime code or total firmware RAM. The compiled ESP32-S3 image is 258736 bytes in the recorded build; `results/ml_esp32_build_summary.json` records its hash and verifies that the exact `.tflite` bytes occur inside the image.

## Data and model contract

The data source is the same `components/signal_source/inertial_regressor.c` already used by the testbench, not a new Python simulation. Its existing AR(1) residual and fundamental/second harmonic remain. An optional `white_noise[6]` adds independent bounded uniform measurement noise in physical micro-units, with a separate deterministic RNG. Its default is zero, preserving the existing default/AR oracle outputs. It applies to generated AR/vibration profiles; trace replay remains unchanged. No BMI270 noise-density calibration or measured machine data is implied.

`components/signal_source/inertial_training_profiles.c` defines three **synthetic fixture conditions**, not validated bearing diagnoses:

1. `nominal`: ordinary vibration plus background AR and white noise.
2. `increased_vibration`: amplified harmonic vibration, with otherwise comparable background noise.
3. `elevated_noise`: increased AR noise with nominal harmonic vibration.

Each source seed varies gain, noise, severity recipe and shaft speed (27–33 Hz). The same nuisance seed is used for the three class variants, and all variants/windows for that recording stay in one split. Severity is a generator parameter in [0,1], not a measured wear/remaining-life estimate. Independent white-noise bounds are 0.0075–0.0125 g for acceleration and 0.075–0.125 degrees/s for gyro; these are experiment settings, not sensor specifications. Stronger AR innovation defines the noise class. Default physical-source parameters are still synthetic and not fitted.

`ml/generate_dataset.c` runs this path for every sample:

```text
six-axis C physical source -> BMI270 range quantization/register bank
 -> binary I2C HAL reads -> portable MCU driver conversion
 -> original C vibration features -> training CSV
```

The model uses the original feature-set-v1 **20 acc-X features**, not a six-axis raw-input network. The virtual sensor still generates/serves all six binary channels. Its sampling contract is 2048 consecutive accel samples at **1600 Hz**, gyro at 400 Hz, accelerometer ±8 g and gyro ±500 degrees/s. The model validates feature-set/window shape, sampling rate and 1620–1980 RPM at invocation. The fixture and node configuration provide RPM; it is not estimated from sensor readings. The higher ODR keeps the implemented order bands below Nyquist for this shaft-speed range. Each inference window spans 1.28 virtual seconds. The training generator warms up the source/sensor for 50 ms.

There are 48 nuisance recordings, three conditions and four nonoverlapping windows per condition: 576 windows. Recording IDs/seeds, rather than neighboring windows, are split with seed 2026: 28 recordings / 336 windows train, 10 / 120 validation, 10 / 120 test. Mean/std and INT8 representative calibration use training windows only. A grouped holdout prevents same-recording leakage; it does not establish generalization to real machines or an independent physical source family.

The training script calls the **unchanged original** `ml/train.py::build_model(20,3,trunk=(32,16))` through a read-only import. The original two-head architecture is reused: Dense(32,ReLU), Dropout(0.2), Dense(16,ReLU), then sigmoid severity and softmax classification. Normalization `(raw-mean)/std` remains outside TFLite, matching the original ESP32 runner and avoiding quantization loss from very different raw-feature scales. TensorFlow 2.21.0 converts internal operations to INT8 with float32 input/output. Output indices are determined from shapes, not assumed Keras order. The only runtime operators are FullyConnected, Logistic, Softmax, Quantize and Dequantize.

Training used seed 314159 and CPU execution; 119 epochs were executed with validation-based weight restoration. `results/ml_training.log` and the manifest contain the actual metrics:

| Test | Executed result |
|---|---|
| TensorFlow Lite synthetic holdout | 120/120 correct; severity MAE 0.04393484 |
| Native TensorFlow Lite Micro, same holdout | 120/120 correct; severity MAE 0.04390229 |
| Native versus TFLite probabilities | maximum absolute difference 0 |
| Native versus TFLite severity | maximum absolute difference 0.00390625, one quantized output step |
| Three live nodes with new source seeds | two real DSP/TFLM inferences each; correct fixture classes; MQTT PUBACKs observed |

This accuracy describes an intentionally separable synthetic fixture. It must not be reported as real fault-detection accuracy. Model parameters and preprocessing are never replaced by known labels or precomputed model outputs in firmware.

## C firmware integration

`include/ml_backend.h` exposes private `ml_context_t` instances. Zero-initialize each context before first use. `ml_context_load()` checks the 1 MB bound, immutable model lifetime/alignment, CRC32, FlatBuffer/schema, supported metadata and tensor shapes, then allocates tensors in the provided context arena. A model failing size/integrity/FlatBuffer preflight leaves an existing model active; failure during replacement allocation deactivates that context. CRC is accidental-corruption detection; it does not authenticate a downloadable model.

Each context reserves a 16 KB arena and 4 KB runtime-object storage. The executed host run uses **2528 arena bytes**; its complete fixed context is **20752 bytes** on this 64-bit host. These are separate from the firmware's DSP/window storage. They are not measured ESP32 memory use or FPGA resource results. The same immutable model bytes can be shared by multiple independent node contexts. The runtime uses placement construction and caller-owned storage, with no model copy or heap arena. Detach firmware bindings before unloading or destroying a context.

Configure the firmware for the trained sensor profile, attach the callback and let the MCU acquire data normally:

```c
static ml_context_t model;
ml_context_load(&model, nebula_model_data, nebula_model_size, &nebula_model_spec);
/* Check ML_READY before attaching. Configure acc=1600 Hz, gyro=400 Hz,
 * ranges=8 g/500 dps and RPM within the model contract. */
cfg.infer_with_context = ml_firmware_infer;
cfg.infer_context = &model;
cfg.model_version = 1;
```

`fw_app_step()` invokes the backend only after actually acquiring a valid 2048-sample DSP window. Failed input/domain/invoke checks increment failures and do not fabricate a class. Legacy unconfigured `ml_init/ml_invoke` are compatibility entry points and report `ML_NO_MODEL`; real execution uses the explicit context API.

The MCU emits original typed **InferResult** protobuf (`0x07`), with model/config versions, class probabilities, severity and `input_kind=SENSOR`, routed to `/topic/nebulaedge/{identity}/infer/result`. The original Raspberry DataCodec decodes the actual native bytes. Internal feature diagnostics remain local. `inference_us` and `feature_us` are omitted/zero in host output: virtual time does not advance during native computation and is not a measured ESP32 latency. The existing host cycle accessor is an operation proxy; the ESP32 fixture reads its hardware counter when actually executed.

The config service accepts `PROTOCOL_INFER=4` / `infer_source=2` only with an already attached resident model, and rejects unavailable model versions. ConfigAck reports its active version. Model transfer/chunk assembly, hot-swapping flash slots, remote C1-feature/C2-window request services, training on real measurements and physical calibration remain future work. The exported original ModelManifest facilitates those later steps; its existence does not claim the transfer protocol is implemented.

## Executable tests and reproduction

Native C/C++ inference needs a compiler, CMake and libm; training/independent reference validation additionally need TensorFlow/Python. Dependencies are in `ml/requirements.txt` (tested Python 3.11, TensorFlow 2.21.0, NumPy 2.4.6). This machine's existing TF environment was used read-only:

```sh
make ml-test ML_PYTHON=/home/seven/post_doc/paper_federative/.venv-tf/bin/python
make test parity gateway-test PYTHON=/home/seven/asl/.venv/bin/python
# Regenerate synthetic data, train, quantize and export immutable bytes:
make ml-train ML_PYTHON=/home/seven/post_doc/paper_federative/.venv-tf/bin/python
/home/seven/post_doc/paper_federative/.venv-tf/bin/python ml/export_manifest.py --id esp32-virtual-1
```

`results/ml_full_tests.log` records the complete regressions and original-codec cross-test. `results/ml_sanitizers.log` records a separate ASan/UBSan build/invocation; leak detection is disabled for the documented host ptrace restriction. The runtime and adapter consistently disable RTTI/exceptions, as in TFLM/ESP-IDF. The sanitizer command is:

```sh
cmake -S ml -B build/ml-asan -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer' \
  -DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer' \
  -DCMAKE_EXE_LINKER_FLAGS='-fsanitize=address,undefined'
cmake --build build/ml-asan -j4
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 ./build/ml-asan/test_ml
```

Tests verify model/input bounds, wrong feature/sampling/RPM specs, rejected corruption without replacing the active model, native/reference outputs, independent node contexts, actual sensor/DSP inference, original InferResult decoding and resident-model config/version ACKs. Live inference captures are `results/ml_node_*_infer.pb` and `results/ml_live_features.csv`.

## ESP32-S3 firmware build

`platforms/esp32_s3/` is a standalone ESP-IDF C application. It links the **same model and TFLM adapter** into flash, generates the same synthetic source on the ESP32, serves a transactional virtual BMI270 locally through the HAL, acquires binary data and runs original DSP plus inference. It requires no physical sensor for this functional fixture. Virtual sensor time is separate from wall time; the loop yields to FreeRTOS but does not claim real-time 1600 Hz acquisition. The fixture logs results on the console; its send HAL is a local functional sink, not an implemented on-board Wi-Fi/MQTT transport. Host tests cover the network integration separately.

With ESP-IDF activated, run `platforms/esp32_s3/build_local.sh`. The executed build used IDF 6.0.2 and Xtensa toolchain esp-15.2.0_20251204, with all generated files inside this project. `results/ml_esp32_build.log` records the successful build and partition check. The exact model bytes are verified inside the firmware image. No board was flashed, and no physical ESP32 inference latency/current or GPIO I2C test has been performed. Replacing the fixture HAL with hardware I2C can later connect the resident model to an external virtual sensor without changing DSP or model arithmetic.

## Upstream runtime and provenance

TensorFlow Lite Micro is C++ internally; a C application calls it through the provided C ABI, matching the original repository's design. See the [official TFLite Micro repository](https://github.com/tensorflow/tflite-micro) and [TensorFlow conversion documentation](https://github.com/tensorflow/tensorflow/blob/master/tensorflow/lite/g3doc/components/signal_source/convert/index.md).

The network was unavailable to shell Git, so runtime sources were copied **unaltered** from the existing read-only Espressif component cache: esp-tflite-micro 1.4.1, commit `5d505b5ffac8e60923bf29a0cc6e6348c84e3763`. `third_party/esp-tflite-micro/NEBULA_SOURCE.json` records hashes of 493 upstream files; its upstream license/copyright notices are retained. The build selects only the required reference kernels, not ESP-NN optimizations. Original project repositories remain unmodified.
