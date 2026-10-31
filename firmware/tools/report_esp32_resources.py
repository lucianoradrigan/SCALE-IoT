"""Extract linked ESP32 resources and target-ABI object sizes without hardware."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--build', default='build/esp32_16mb')
parser.add_argument('--output-prefix', default='esp32_s3_16mb')
parser.add_argument('--tool-prefix', required=True, help='Path prefix ending in xtensa-esp32s3-elf-')
parser.add_argument('--idf-python', required=True)
args = parser.parse_args()
build = root / args.build
out = root / 'results'
mapfile = build / 'nebula_sensor_inference.map'
elf = build / 'nebula_sensor_inference.elf'
binary = build / 'nebula_sensor_inference.bin'
sizefile = out / f'{args.output_prefix}_size.json'
subprocess.run([args.idf_python, '-m', 'esp_idf_size', '--format', 'json2', str(mapfile), '-o', str(sizefile)], check=True)
objects = {'fw_app':'fw_app_t', 'ml_context':'ml_context_t', 'dsp':'features_raw_context_t',
           'policy':'fw_mcu_policy_t', 'controller':'fw_mcu_runtime_t', 'sensor':'sensor_t',
           'services':'fw_services_t', 'acquisition':'fw_acquisition_t',
           'radio_queue':'fw_radio_queue_t', 'command':'fw_node_command_t'}
source = '\n'.join(f'#include "{name}"' for name in ['fw_app.h','ml_backend.h','config_service.h','checkpoint.h','sensor.h','radio_link.h'])
source += '\n' + '\n'.join(f'unsigned char size_{name}[sizeof({kind})];' for name, kind in objects.items())
with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp);(tmp/'sizes.c').write_text(source)
    subprocess.run([args.tool_prefix+'gcc','-std=c11','-Icomponents/sensor', '-Icomponents/sd', '-Iinclude','-Icomponents/signal_source','-Iplatforms/host','-c',str(tmp/'sizes.c'),'-o',str(tmp/'sizes.o')],cwd=root,check=True)
    symbols = subprocess.check_output([args.tool_prefix+'nm','-S',str(tmp/'sizes.o')],text=True)
sizes = {}
for line in symbols.splitlines():
    parts = line.split()
    if len(parts)==4 and parts[3].startswith('size_'):
        sizes[parts[3][5:]] = int(parts[1],16)
linked_symbols = subprocess.check_output([args.tool_prefix+'nm','-S',str(elf)],text=True)
linked = {}
for line in linked_symbols.splitlines():
    parts = line.split()
    if len(parts)==4 and parts[3] in ('app','model','sensor','nebula_model_data'):
        linked[parts[3]] = int(parts[1],16)
assert linked['app']==sizes['fw_app'] and linked['model']==sizes['ml_context']
size = json.loads(sizefile.read_text())
layout = {row['name']:row for row in size['layout']}
config = (build/'sdkconfig').read_text()
assert 'CONFIG_ESPTOOLPY_FLASHSIZE="16MB"' in config
assert 'CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ=160' in config
assert '# CONFIG_SPIRAM is not set' in config
report = {
    'target':'ESP32-S3 / 16 MiB flash / no PSRAM / 160 MHz',
    'module_assumption':'ESP32-S3-WROOM-1-N16; no board identity detected',
    'date':'2026-10-23', 'build_directory':args.build,
    'binary_bytes':binary.stat().st_size,'binary_sha256':hashlib.sha256(binary.read_bytes()).hexdigest(),
    'map_sha256':hashlib.sha256(mapfile.read_bytes()).hexdigest(),
    'physical_flash_bytes':16*1024*1024,'physical_sram_bytes':512*1024,
    'application_partition_bytes':1024*1024,
    'image_percent_of_physical_flash':binary.stat().st_size/(16*1024*1024)*100,
    'image_percent_of_application_partition':binary.stat().st_size/(1024*1024)*100,
    'linked_memory':layout,'target_abi_sizes_bytes':sizes,'linked_symbol_sizes_bytes':linked,
    'static_main_sram_total_bytes':layout['DIRAM']['used']+layout['IRAM']['used'],
    'dynamic_heap_peak_bytes':None,'stack_high_water_mark_bytes':None,
    'main_task_configured_stack_bytes':8192,
    'model_bytes':linked['nebula_model_data'],
    'limitations':['Compiled functional virtual-sensor fixture, not flashed',
                   'Physical Wi-Fi/MQTT and remote Config receiver are not linked into this target fixture',
                   'Host mode energy uses synthetic active MCU/radio terms; not ESP32 power measurement',
                   'Linker free memory is not measured free heap; task stacks and dynamic allocations remain']}
(out/f'{args.output_prefix}_resources.json').write_text(json.dumps(report,indent=2)+'\n')
print(json.dumps({'image_bytes':report['binary_bytes'],'static_sram_bytes':report['static_main_sram_total_bytes'],'target_objects':sizes},indent=2))
