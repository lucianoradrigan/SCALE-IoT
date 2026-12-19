"""Check live native inference against TFLite and the unchanged gateway codec."""
import os
os.environ.setdefault("TF_CPP_MIN_LOG_LEVEL", "3")
os.environ.setdefault("CUDA_VISIBLE_DEVICES", "-1")
os.environ.setdefault("MPLCONFIGDIR", "/tmp/nebula-ml-matplotlib")
import hashlib
import json
from pathlib import Path
import sys
sys.dont_write_bytecode = True
import numpy as np
import tensorflow as tf
root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root.parent / "03_REPOSITORIO_ORIGINAL/Nebula-edge-refactoring/raspberry/server"))
from codec import DataCodec
sys.path.insert(0, str(root / "tools/mqtt_bridge"))
from mcu_transport import forward_mcu_payload
manifest = json.loads((root / "ml/artifacts/model_manifest.json").read_text())
blob = (root / "ml/artifacts/nebula_vibration_v1_int8.tflite").read_bytes()
assert len(blob) < 1000000 and hashlib.sha256(blob).hexdigest() == manifest["model_sha256"]
interpreter = tf.lite.Interpreter(model_content=blob, num_threads=1,
    experimental_op_resolver_type=tf.lite.experimental.OpResolverType.BUILTIN_REF)
interpreter.allocate_tensors()
input_detail = interpreter.get_input_details()[0]
outs = interpreter.get_output_details()
rows = np.genfromtxt(root / "results/ml_live_features.csv", delimiter=",", names=True)
worst = 0.0
for row in rows:
    node = int(row["node"])
    raw = np.array([row[f"f{i}"] for i in range(20)], np.float32)
    normalized = ((raw - np.array(manifest["mean"], np.float32)) / np.array(manifest["std"], np.float32)).astype(np.float32)
    interpreter.set_tensor(input_detail["index"], normalized.reshape(1, 20))
    interpreter.invoke()
    probabilities = interpreter.get_tensor(outs[manifest["output_fault_index"]]["index"])[0]
    severity = float(interpreter.get_tensor(outs[manifest["output_severity_index"]]["index"])[0, 0])
    wire = (root / f"results/ml_node_{node}_infer.pb").read_bytes()
    topic, forwarded = forward_mcu_payload(f"virtual-{node}", "infer/result", wire)
    assert forwarded == wire and topic == f"/topic/nebulaedge/virtual-{node}/infer/result"
    result, kind = DataCodec.deserialize_typed_packet(wire)
    assert result.id_device == f"virtual-{node}" and result.model_version == 1 and result.config_version_applied == 1
    assert result.status == 0 and result.input_kind == 2 and result.request_id == 0
    assert result.pred_fault == int(row["label"]) == int(probabilities.argmax())
    delta = max(abs(severity - result.severity), float(np.max(np.abs(probabilities - result.probs))))
    worst = max(worst, delta)
    assert delta <= 1 / 256 + 1e-6
    assert result.inference_us == result.feature_us == 0  # Virtual time is not CPU wall time.
    assert len(result.features) == 20 and np.allclose(np.array(result.features, np.float32), raw, rtol=1e-6, atol=1e-7)
print(f"PASS three live MCU InferResult protobuf packets -> original DataCodec; TFLM/TFLite max_abs={worst:.9g}")

ack = DataCodec.deserialize_config_ack((root / "results/ml_config_ack.pb").read_bytes())
rejected = DataCodec.deserialize_config_ack((root / "results/ml_config_reject.pb").read_bytes())
assert ack.applied and ack.config_version == 2 and ack.model_version_active == 1
assert not rejected.applied and rejected.config_version == 3 and rejected.model_version_active == 1
print("PASS original ConfigAck reports actual resident model and negative ACK for unavailable model version")
