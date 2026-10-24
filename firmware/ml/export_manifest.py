"""Export an original-schema ModelManifest; no network or database writes."""
import argparse
import hashlib
import json
from pathlib import Path
import sys
sys.dont_write_bytecode = True
import numpy as np
root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "tools/mqtt_bridge"))
import schema_pb2 as schema
parser = argparse.ArgumentParser()
parser.add_argument("--id", default="esp32-virtual-1")
args = parser.parse_args()
metadata = json.loads((root / "ml/artifacts/model_manifest.json").read_text())
model = (root / "ml/artifacts/nebula_vibration_v1_int8.tflite").read_bytes()
holdout = np.load(root / "ml/artifacts/holdout.npz", allow_pickle=False)
message = schema.ModelManifest(id_device=args.id, model_version=1, size_bytes=len(model),
    chunk_size=256, n_chunks=(len(model)+255)//256, sha256=hashlib.sha256(model).digest(),
    n_features=20, n_classes=3, window_size=2048, fs_hz=1600, feature_set_version=1,
    output_severity_index=metadata["output_severity_index"], output_fault_index=metadata["output_fault_index"],
    feat_mean=metadata["mean"], feat_std=metadata["std"], test_input=holdout["raw_features"][0],
    test_output=[float(holdout["reference_severity"][0]), *holdout["reference_probabilities"][0]])
path = root / "ml/artifacts/model_manifest.pb"
path.write_bytes(message.SerializeToString())
parsed = schema.ModelManifest.FromString(path.read_bytes())
assert parsed.size_bytes == len(model) < 1000000 and parsed.sha256 == hashlib.sha256(model).digest()
print(f"PASS original ModelManifest protobuf: {len(model)} model bytes, {parsed.n_chunks} chunks, {len(parsed.test_input)} raw test features, {len(parsed.test_output)} golden outputs")
