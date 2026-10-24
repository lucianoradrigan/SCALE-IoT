"""Generated protobuf v2 -> virtual MQTT -> MCU -> active-policy ACK."""
from pathlib import Path
import subprocess
import sys
import tempfile
sys.dont_write_bytecode = True
root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root/'tools/mqtt_bridge'))
import mcu_policy_pb2 as pb
from policy_config import build_config, decode_ack

def run(request):
    with tempfile.TemporaryDirectory() as name:
        tmp=Path(name);(tmp/'request.pb').write_bytes(request.SerializeToString())
        subprocess.run([str(root/'tests/test_store_forward'),str(tmp/'request.pb'),str(tmp/'ack.pb')],check=True)
        return (tmp/'ack.pb').read_bytes()

for communication in ['live','sd-only','store-forward']:
    config=build_config('virtual-1',1,telemetry='raw',communication=communication,
        send_interval_s=1,upload_interval_ms=60000,upload_window_ms=10000,
        upload_max_records=100,upload_threshold_records=30)
    wire=run(config);ack=decode_ack(wire,'virtual-1',1,config.mcu_policy)
    assert ack.policy_supported_version==2 and ack.mcu_policy_active==config.mcu_policy
config=build_config('virtual-1',1,telemetry='raw',communication='store-forward')
config.mcu_policy.version=1
assert not pb.ConfigAck.FromString(run(config)).applied
config.mcu_policy.version=3
assert not pb.ConfigAck.FromString(run(config)).applied
print('PASS Python v1/v2 live, SD-only and store-forward -> MCU C over virtual QoS1; active policy matches; unsafe v1 and unsupported v3 rejected')
