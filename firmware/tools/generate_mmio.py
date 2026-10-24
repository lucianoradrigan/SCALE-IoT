"""Generate the portable C MMIO constants from the shared contract."""
from pathlib import Path
import json
p = Path(__file__).resolve().parents[1]
m = json.loads((p / 'contracts/mmio_map.json').read_text())
c = ['/* Generated from contracts/mmio_map.json. */', '#ifndef NEBULA_MMIO_H', '#define NEBULA_MMIO_H', f"#define FW_MMIO_BASE 0x{m['base']:08x}u"]
for name, offset in m['register_offsets'].items():
    c.append(f'#define {name} 0x{offset:03x}u')
c.append('#endif')
(p / 'include/mmio.h').write_text('\n'.join(c) + '\n')
