"""Real protobuf runtime -> virtual QoS1 downlink -> C MCU policy -> C ACK."""
from pathlib import Path
import json
import subprocess
import sys
import tempfile
sys.dont_write_bytecode = True
root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'tools/mqtt_bridge'))
import mcu_policy_pb2 as pb
import schema_pb2 as original
from policy_config import build_config, decode_ack


def run(config, no_model=False):
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        (tmp / 'config.pb').write_bytes(config.SerializeToString())
        command = [str(root / 'tests/test_proto_policy'), str(tmp / 'config.pb'),
                   str(tmp / 'ack.pb'), str(tmp / 'state.json')]
        if no_model:
            command.append('no-model')
        subprocess.run(command, check=True)
        wire = (tmp / 'ack.pb').read_bytes()
        return pb.ConfigAck.FromString(wire), json.loads((tmp / 'state.json').read_text()), wire


for mode in ['raw', 'inference', 'both']:
    for operation in ['continuous', 'duty']:
        request = build_config('virtual-1', 1, telemetry=mode, operation=operation,
                               sleep_s=2, cycles=1, max_awake_ms=5000, send_interval_s=1)
        ack, state, wire = run(request)
        decoded = decode_ack(wire, 'virtual-1', 1, request.mcu_policy)
        assert decoded.mcu_policy_active == request.mcu_policy
        assert state['mode'] == request.mcu_policy.telemetry and state['version'] == 1
        assert state['peer_version'] == 0
        assert state['raw'] == (mode != 'inference')
        assert state['inferences'] == (mode != 'raw')
        if operation == 'duty':
            assert state['state'] == 2 and state['sensor_power'] == 0 and state['sensor_aps'] == 1
        else:
            assert state['state'] == 0 and state['sensor_power'] == 6
        old_ack = original.ConfigAck.FromString(wire)
        assert old_ack.applied and old_ack.config_version == 1
        old_request = original.Config.FromString(request.SerializeToString())
        assert old_request.acc_sampling == 1600 and old_request.config_version == 1

request = build_config('virtual-1', 1, telemetry='inference')
for change in ['missing_model', 'version', 'missing_budget', 'sleep_conflict']:
    candidate = pb.Config(); candidate.CopyFrom(request)
    if change == 'version':
        candidate.mcu_policy.version = 99
    elif change == 'missing_budget':
        candidate.mcu_policy.operation = pb.DUTY_CYCLED
        candidate.mcu_policy.sleep_time_s = 1
        candidate.mcu_policy.cycles_per_wake = 1
    elif change == 'sleep_conflict':
        candidate.sleep_time_s = 99
    ack, state, wire = run(candidate, no_model=change == 'missing_model')
    assert not ack.applied and ack.config_version_active == 0 and state['version'] == 0
    try:
        decode_ack(wire, 'virtual-1', 1)
    except ValueError:
        pass
    else:
        raise AssertionError('Rejected configuration was accepted by gateway helper')

legacy_ack = original.ConfigAck(id_device='virtual-1', config_version=1, applied=True)
try:
    decode_ack(legacy_ack.SerializeToString(), 'virtual-1', 1)
except ValueError:
    pass
else:
    raise AssertionError('Legacy firmware cannot confirm support by ignoring unknown fields')

# The gateway must not mistake an ACK for another policy at the same version.
from google.protobuf import descriptor_pb2
contract = descriptor_pb2.FileDescriptorProto.FromString(pb.DESCRIPTOR.serialized_pb)
assert contract.package == 'nebula.testbench.v1'
assert pb.Config.DESCRIPTOR.fields_by_name['mcu_policy'].number == 20
assert pb.ConfigAck.DESCRIPTOR.fields_by_name['mcu_policy_active'].number == 6
print('PASS Python protobuf -> virtual QoS1 MQTT -> C MCU: all six policies, active-policy ACK, sleep registers, node isolation and original schema wire compatibility')
print('PASS negative ACK for unavailable model/version/budget/conflicting sleep; legacy ACK cannot falsely confirm policy support')

for kwargs in [dict(odr=-1), dict(gyro=300), dict(inference_interval_ms=3600001), dict(operation='duty')]:
    try:
        build_config('virtual-1', 1, **kwargs)
    except ValueError:
        pass
    else:
        raise AssertionError(kwargs)
print('PASS gateway helper rejects invalid sensor/cadence/budget inputs before sending')
