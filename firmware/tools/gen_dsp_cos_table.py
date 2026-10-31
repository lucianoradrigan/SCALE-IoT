"""Genera components/mcu/dsp/nebulaedge_cos_q31.h: cos(2*pi*i/2048) en Q31, i = 0..512.

La DSP entera (nebulaedge_features_int.c) saca de esta tabla de cuarto de onda la
ventana de Hann, los twiddles de la FFT y los de la recombinación de la FFT real.
Uso, desde la raíz de firmware/: python3 tools/gen_dsp_cos_table.py
"""
import math
from pathlib import Path

N = 2048
vals = []
for i in range(N // 4 + 1):
    v = round(math.cos(2 * math.pi * i / N) * 2**31)
    vals.append(min(v, 2**31 - 1))
lines = [', '.join(str(v) for v in vals[j:j + 6]) for j in range(0, len(vals), 6)]
out = Path(__file__).resolve().parents[1] / 'components/mcu/dsp/nebulaedge_cos_q31.h'
out.write_text(
    '/* Generado por tools/gen_dsp_cos_table.py; no editar a mano.\n'
    ' * cos(2*pi*i/2048) en Q31 (1.0 satura a 2^31-1), i = 0..512. */\n'
    '#define FEATURES_COS_Q31_LEN 513\n'
    'static const int32_t FEATURES_COS_Q31[FEATURES_COS_Q31_LEN] = {\n    '
    + ',\n    '.join(lines) + '\n};\n')
print(f'wrote {out} ({len(vals)} entries)')
