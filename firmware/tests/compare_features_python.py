"""Compare the C NebulaEdge DSP (float and int16-count entry points) against upstream Python.

Run from package root: python3 tests/compare_features_python.py
Uses upstream reference copied by the audit in reference/features_orig.py.
Requires numpy, C compiler; needs no proprietary datasets.
"""
import ctypes
import importlib.util
from pathlib import Path
import subprocess
import tempfile
import numpy as np

root = Path(__file__).resolve().parents[1]
refpath = root / 'reference' / 'features_orig.py'
spec = importlib.util.spec_from_file_location('nebula_features_ref', refpath)
ref = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ref)
with tempfile.TemporaryDirectory() as td:
    so = str(Path(td) / 'features.so')
    subprocess.run(['cc', '-std=c11', '-O2', '-shared', '-fPIC', '-I', str(root / 'include'),
                    str(root / 'components/mcu/dsp/nebulaedge_features.c'), '-o', so, '-lm'], check=True)
    lib = ctypes.CDLL(so)
    lib.features_extract.argtypes = [ctypes.POINTER(ctypes.c_float), ctypes.c_size_t,
                                     ctypes.c_float, ctypes.c_float, ctypes.POINTER(ctypes.c_float)]
    lib.features_extract.restype = ctypes.c_int
    x = np.arange(2048, dtype=np.float32)
    samples = [np.sin(2 * np.pi * 37 * x / 2048).astype(np.float32),
               np.zeros(2048, dtype=np.float32),
               (0.35 * np.cos(2*np.pi*91*x/2048) + 0.07*np.sin(2*np.pi*143*x/2048)).astype(np.float32)]
    out = (ctypes.c_float * 20)()
    worst_abs = 0.0
    for i, w in enumerate(samples):
        rc = lib.features_extract(w.ctypes.data_as(ctypes.POINTER(ctypes.c_float)), 2048,
                                  1600.0, 1800.0, out)
        assert rc == 0
        py = ref.extract(w, 1600.0, 1800.0)
        c = np.array(list(out), dtype=np.float32)
        max_abs = float(np.max(np.abs(np.asarray(py) - c)))
        worst_abs = max(worst_abs, max_abs)
        assert np.allclose(py, c, rtol=0.005, atol=0.00005), (i, max_abs, py, c)
        print(f'case {i}: max abs={max_abs:.9g}')
    print(f'PASS Python-vs-C synthetic parity (max abs = {worst_abs:.9g})')
    # MCU path: raw int16 counts + scale per count; Python sees the same physical values.
    lib.features_extract_i16.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_int16), ctypes.c_size_t,
                                         ctypes.c_float, ctypes.c_float, ctypes.c_float, ctypes.POINTER(ctypes.c_float)]
    lib.features_extract_i16.restype = ctypes.c_int
    ctx = ctypes.create_string_buffer(16384)
    scale = np.float32(8 / 32768 * 9.80665)
    worst_abs = 0.0
    for i, w in enumerate(samples):
        counts = np.clip(np.round(w * 30 / scale), -32768, 32767).astype(np.int16)
        rc = lib.features_extract_i16(ctypes.addressof(ctx), counts.ctypes.data_as(ctypes.POINTER(ctypes.c_int16)),
                                      2048, scale, 1600.0, 1800.0, out)
        assert rc == 0
        py = ref.extract(counts.astype(np.float32) * scale, 1600.0, 1800.0)
        c = np.array(list(out), dtype=np.float32)
        max_abs = float(np.max(np.abs(np.asarray(py) - c)))
        worst_abs = max(worst_abs, max_abs)
        assert np.allclose(py, c, rtol=0.005, atol=0.00005), (i, max_abs, py, c)
    print(f'PASS Python-vs-C int16-count parity (max abs = {worst_abs:.9g})')
