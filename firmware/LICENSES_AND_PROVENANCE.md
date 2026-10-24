# Provenance

`include/`, `src/`, `tests/test_fw.c`, `tests/test_config.c`, mock HAL, Python comparator, `reference/` and legacy `contracts/verification/` originate in the supplied configurable firmware v0.2. DSP and Python feature definitions originate in the ESP32 repository. Source mapping and input hashes are under docs/. New host sensor/regressor/radio/fleet models and P0 tests implement the supplied plan.

The DSP refactor moves mutable FFT storage into features_context_t without changing numerical arithmetic. The old features_extract wrapper is retained solely for compatible serialized tests. All new technical comments/documentation are English; inherited Spanish comments are preserved as source provenance.

No standalone upstream license was found in the provided tree. No new license is assigned to copied code and no distribution rights are inferred. Consult source owners before external redistribution.

`tools/mqtt_bridge/schema_pb2.py` is an unmodified copy of the supplied Raspberry gateway generated protobuf source. New service policies derive from original main.c configuration/time handling, power.c discontinuous operation and protocols.c retained-message behavior; cross-validation imports the original DataCodec read-only.

New components/signal_source/inertial_regressor.c is synthetic physical signal generation and physical-unit trace replay; no recorded machine dataset or trained coefficients are claimed. New fw_protobuf.c implements a bounded original-schema wire subset because protobuf-c runtime headers are absent here; field constants are generated from the supplied original schema. The upstream DSP algorithm and driver conversions remain reused, while the old bridge-side response reconstruction is superseded.

The new optional TinyML runtime vendors unaltered Apache-2.0 TensorFlow Lite Micro / Espressif component sources from local cache, version 1.4.1 commit 5d505b5ffac8e60923bf29a0cc6e6348c84e3763. Copyright/license notices and per-file hashes are under third_party/esp-tflite-micro. New training reuses the original ml/train.py build_model function via read-only import; C DSP arithmetic remains reused. The physical regressor is still synthetic/not fitted. A separate downstream neural model is now actually trained on C-generated synthetic windows; model/data provenance and hashes are in ml/artifacts/model_manifest.json. No license grant is inferred for the original supplied project code.
