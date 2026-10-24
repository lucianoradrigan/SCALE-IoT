"""Verify supplied source directories against their original ZIP payloads."""
from pathlib import Path
import zipfile
root=Path(__file__).resolve().parents[2]
for folder,archive in [
    ('03_REPOSITORIO_ORIGINAL','Nebula-edge-refactoring.zip'),
    ('04_FIRMWARE_CONFIGURABLE_V02','Nebula_FPGA_Firmware_Configurable_v02.zip')]:
    checked=0
    with zipfile.ZipFile(root/'06_ZIPS_DE_ORIGEN'/archive) as z:
        for item in z.infolist():
            if item.is_dir() or item.filename.startswith('__MACOSX/'):continue
            target=root/folder/item.filename
            assert target.is_file(),str(target)
            assert target.read_bytes()==z.read(item),f'Changed source: {target}'
            checked+=1
    print(f'PASS {folder}: {checked} archived files byte-identical')
