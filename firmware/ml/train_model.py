"""Train the original two-head architecture on the existing C sensor pipeline.

No measured data or physical diagnostic accuracy is claimed. Split units are
entire C-generator recordings/seeds, including all classes and windows.
"""
import os
os.environ.setdefault("CUDA_VISIBLE_DEVICES", "-1")
os.environ.setdefault("TF_CPP_MIN_LOG_LEVEL", "3")
os.environ.setdefault("TF_NUM_INTRAOP_THREADS", "1")
os.environ.setdefault("TF_NUM_INTEROP_THREADS", "1")
os.environ.setdefault("OMP_NUM_THREADS", "1")
os.environ.setdefault("MPLCONFIGDIR", "/tmp/nebula-ml-matplotlib")
os.environ.setdefault("TF_DETERMINISTIC_OPS", "1")
import hashlib
import importlib.util
import json
from pathlib import Path
import sys
import zlib
import numpy as np
import tensorflow as tf
sys.dont_write_bytecode = True
root = Path(__file__).resolve().parents[1]
out = root / "ml/artifacts"
out.mkdir(exist_ok=True)
original = root.parent / "03_REPOSITORIO_ORIGINAL/Nebula-edge-refactoring/ml"
sys.path.insert(0, str(original))
spec = importlib.util.spec_from_file_location("original_nebula_train", original / "train.py")
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
tf.keras.utils.set_random_seed(314159)
tf.config.threading.set_inter_op_parallelism_threads(1)
tf.config.threading.set_intra_op_parallelism_threads(1)
data = np.genfromtxt(out / "dataset.csv", delimiter=",", names=True)
assert len(data) >= 120 and np.isfinite(np.stack([data[f"f{i}"] for i in range(20)])).all()
recordings = np.unique(data["recording"].astype(int))
order = np.random.default_rng(2026).permutation(recordings)
cut1, cut2 = int(.6 * len(order)), int(.8 * len(order))
groups = dict(train=order[:cut1], validation=order[cut1:cut2], test=order[cut2:])
mask = {name: np.isin(data["recording"], ids) for name, ids in groups.items()}
assert not any((mask[a] & mask[b]).any() for a, b in [("train", "validation"), ("train", "test"), ("validation", "test")])
X_raw = np.stack([data[f"f{i}"] for i in range(20)], axis=1).astype(np.float32)
y = data["label"].astype(np.int32)
severity = data["severity"].astype(np.float32)
mean = X_raw[mask["train"]].mean(axis=0)
std = np.maximum(X_raw[mask["train"]].std(axis=0), 1e-6)
X = ((X_raw - mean) / std).astype(np.float32)
model = module.build_model(20, 3, trunk=(32, 16))
model.compile(optimizer=tf.keras.optimizers.Adam(2e-3),
              loss={"severity": "mse", "fault": "sparse_categorical_crossentropy"},
              loss_weights={"severity": 8.0, "fault": 1.0}, jit_compile=False)
indices = np.flatnonzero(mask["train"])
rng = np.random.default_rng(314159)
best_loss, best_weights, patience = float("inf"), None, 0
history = []
for epoch in range(160):
    for batch in np.array_split(rng.permutation(indices), max(1, len(indices) // 32)):
        model.train_on_batch(X[batch], {"severity": severity[batch], "fault": y[batch]})
    sv, pr = [v.numpy() for v in model(X[mask["validation"]], training=False)]
    val_y = y[mask["validation"]]
    loss = float(8 * np.mean((sv.ravel() - severity[mask["validation"]]) ** 2)
                 - np.mean(np.log(np.clip(pr[np.arange(len(pr)), val_y], 1e-9, 1))))
    history.append(dict(epoch=epoch + 1, validation_loss=loss))
    if loss < best_loss - 1e-5:
        best_loss, best_weights, patience = loss, model.get_weights(), 0
    else:
        patience += 1
    if epoch % 20 == 0:
        print(f"epoch={epoch+1} validation_loss={loss:.6f}", flush=True)
    if patience >= 25:
        break
model.set_weights(best_weights)
model.save(out / "nebula_vibration_v1.keras")
converter = tf.lite.TFLiteConverter.from_keras_model(model)
converter.optimizations = [tf.lite.Optimize.DEFAULT]
def representative():
    for row in X[mask["train"]]:
        yield [row.reshape(1, 20)]
converter.representative_dataset = representative
converter.target_spec.supported_ops = [tf.lite.OpsSet.TFLITE_BUILTINS_INT8]
blob = converter.convert()
assert len(blob) < 1000000
(out / "nebula_vibration_v1_int8.tflite").write_bytes(blob)
interpreter = tf.lite.Interpreter(model_content=blob, num_threads=1,
    experimental_op_resolver_type=tf.lite.experimental.OpResolverType.BUILTIN_REF)
interpreter.allocate_tensors()
inp = interpreter.get_input_details()[0]
outs = interpreter.get_output_details()
i_sev = next(i for i, v in enumerate(outs) if list(v["shape"]) == [1, 1])
i_fault = next(i for i, v in enumerate(outs) if list(v["shape"]) == [1, 3])
assert inp["dtype"] == np.float32 and all(v["dtype"] == np.float32 for v in outs)
test = np.flatnonzero(mask["test"])
probabilities, severities = [], []
for row in X[test]:
    interpreter.set_tensor(inp["index"], row.reshape(1, 20))
    interpreter.invoke()
    severities.append(float(interpreter.get_tensor(outs[i_sev]["index"])[0, 0]))
    probabilities.append(interpreter.get_tensor(outs[i_fault]["index"])[0].copy())
probabilities, severities = np.array(probabilities), np.array(severities)
fp_sev, fp_prob = [v.numpy() for v in model(X[test], training=False)]
confusion = np.zeros((3, 3), dtype=int)
for actual, predicted in zip(y[test], probabilities.argmax(axis=1)):
    confusion[actual, predicted] += 1
manifest = dict(
    model_version=1, origin="SYNTHETIC_C_REGRESSOR_NOT_MEASURED", dataset="dataset.csv",
    dataset_sha256=hashlib.sha256((out / "dataset.csv").read_bytes()).hexdigest(),
    model_sha256=hashlib.sha256(blob).hexdigest(), model_crc32=zlib.crc32(blob), model_bytes=len(blob),
    maximum_model_bytes=1000000, tensorflow_version=tf.__version__, numpy_version=np.__version__,
    architecture_source=str((original / "train.py").relative_to(root.parent)),
    architecture_source_sha256=hashlib.sha256((original / "train.py").read_bytes()).hexdigest(),
    architecture="original two-head Dense(32,relu),Dropout(0.2),Dense(16,relu); sigmoid severity + softmax(3)",
    parameter_count=model.count_params(), operators=[v["op_name"] for v in interpreter._get_ops_details()],
    classes=["nominal", "increased_vibration", "elevated_noise"],
    feature_set_version=1, n_features=20, n_classes=3, window_size=2048, fs_hz=1600, min_rpm=1620, max_rpm=1980,
    sensor=dict(acc_range_g=8, gyr_range_dps=500, acc_odr_hz=1600, gyr_odr_hz=400, physical_period_us=125),
    preprocessing="(raw_features - training_mean) / training_std, outside TFLite as in original runner",
    mean=mean.tolist(), std=std.tolist(), output_severity_index=i_sev, output_fault_index=i_fault,
    input_dtype="float32", internal_quantization="int8", output_dtype="float32",
    split_seed=2026, training_seed=314159,
    splits={name: dict(recordings=ids.tolist(), windows=int(mask[name].sum())) for name, ids in groups.items()},
    epochs=len(history), validation_loss=best_loss,
    metrics=dict(tflite_test_accuracy=float(np.mean(probabilities.argmax(axis=1) == y[test])),
                 tflite_severity_mae=float(np.mean(np.abs(severities - severity[test]))),
                 keras_test_accuracy=float(np.mean(fp_prob.argmax(axis=1) == y[test])),
                 keras_severity_mae=float(np.mean(np.abs(fp_sev.ravel() - severity[test]))),
                 keras_tflite_probability_max_abs=float(np.max(np.abs(fp_prob - probabilities))),
                 confusion_matrix=confusion.tolist()),
    limits=["synthetic labels and severity recipe; not real machine diagnoses",
            "holdout is by nuisance seed/recording, not random neighboring windows",
            "training/validation/test use the same synthetic signal family",
            "model size excludes firmware/runtime/arena; no ESP32 timing or energy measured"])
(out / "model_manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
(out / "training_history.json").write_text(json.dumps(history, indent=2) + "\n")
np.savez_compressed(out / "holdout.npz", raw_features=X_raw[test], rpm=data["rpm"][test],
                    labels=y[test], severity=severity[test], reference_probabilities=probabilities,
                    reference_severity=severities, recording=data["recording"][test])
# Native fixtures preserve raw inputs; C performs the normalization/inference.
with (out / "holdout.csv").open("w") as stream:
    stream.write("label,severity,rpm," + ",".join(f"f{i}" for i in range(20)) + ",reference_severity,p0,p1,p2\n")
    for j, k in enumerate(test):
        values = [int(y[k]), severity[k], data["rpm"][k], *X_raw[k], severities[j], *probabilities[j]]
        stream.write(",".join(f"{v:.9g}" for v in values) + "\n")
header = '''/* Generated by ml/train_model.py from the trained TFLite artifact. */
#ifndef NEBULA_TRAINED_MODEL_H
#define NEBULA_TRAINED_MODEL_H
#include "ml_backend.h"
#ifdef __cplusplus
extern "C" {
#endif
extern const uint8_t nebula_model_data[];
extern const size_t nebula_model_size;
extern const ml_model_spec_t nebula_model_spec;
#ifdef __cplusplus
}
#endif
#endif
'''
(out / "trained_model.h").write_text(header)
def floats(values):
    return ",".join(f"{float(v):.9e}f" for v in values)
with (out / "trained_model.c").open("w") as stream:
    stream.write('/* Generated immutable model; weights stay in flash/rodata. */\n#include "trained_model.h"\n_Alignas(16) const uint8_t nebula_model_data[]={\n')
    for offset in range(0, len(blob), 16):
        stream.write(",".join(f"0x{v:02x}" for v in blob[offset:offset+16]) + ",\n")
    stream.write('};\nconst size_t nebula_model_size=sizeof nebula_model_data;\n')
    stream.write('const ml_model_spec_t nebula_model_spec={\n')
    stream.write(f'.version=1,.feature_set_version=1,.n_features=20,.n_classes=3,.window_size=2048,\n.output_severity_index={i_sev},.output_fault_index={i_fault},.model_crc32={zlib.crc32(blob)}u,.model_bytes={len(blob)},\n.fs_hz=1600,.min_rpm=1620,.max_rpm=1980,\n')
    stream.write('.mean={' + floats(mean) + '},\n.std={' + floats(std) + '}\n};\n')
print(json.dumps(dict(model_bytes=len(blob), parameter_count=model.count_params(), **manifest["metrics"]), indent=2), flush=True)
