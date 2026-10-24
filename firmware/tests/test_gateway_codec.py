"""MCU owns Config decode, sensor conversion, Data_2 and ConfigAck packing.

Python only creates gateway requests, decodes responses and checks captured bus
bytes against independent physical-unit quantization and unit conversion.
"""
from pathlib import Path
import itertools
import math
import struct
import subprocess
import sys
import tempfile
sys.dont_write_bytecode=True
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'tools/mqtt_bridge'))
import schema_pb2 as schema
from mcu_transport import forward_mcu_payload
original=root.parent/'03_REPOSITORIO_ORIGINAL/Nebula-edge-refactoring/raspberry/server'
sys.path.insert(0,str(original))
from codec import DataCodec

def run(config, extra=b'', network=False):
    with tempfile.TemporaryDirectory() as tmp:
        inp=Path(tmp)/'config.pb';out=Path(tmp)/'mcu.bin'
        inp.write_bytes(config.SerializeToString()+extra)
        subprocess.run([str(root/'tests/gateway_roundtrip'),str(inp),str(out)]+(['network'] if network else []),check=True)
        data=out.read_bytes();ack_len,sample_len=struct.unpack_from('<II',data)
        ack=data[8:8+ack_len];sample=data[8+ack_len:8+ack_len+sample_len]
        evidence=data[8+ack_len+sample_len:]
        return ack,sample,evidence

for (odr,gyro,version,epoch),network in itertools.product(
        [(400,500,7,1700000000),(1600,125,128,0),(800,2000,2147483647,4294967295)],
        (False,True)):
    config=schema.Config(id_device='virtual-1',config_version=version,acc_sampling=odr,
                         gyro_sensibility=gyro,send_interval_s=1,time_client=epoch,
                         ssid='external-network',passwd='fixture-only',mqtt_broker='mqtt://gateway')
    # Unknown protobuf field 99, varint=1; C must skip it without changing semantics.
    ack_wire,wire,evidence=run(config,b'\x98\x06\x01',network)
    ack=DataCodec.deserialize_config_ack(ack_wire)
    assert ack.id_device=='virtual-1' and ack.applied and ack.config_version==version
    assert ack.time_client==epoch and ack.model_version_active==0
    topic,forwarded=forward_mcu_payload('virtual-1','data',wire)
    assert forwarded==wire and topic=='/topic/nebulaedge/virtual-1/data'
    sample,kind=DataCodec.deserialize_typed_packet(forwarded)
    assert kind==schema.PACKET_TYPE_DATA_2 and sample.id_device=='virtual-1'
    assert sample.config_version_applied==version and sample.time_client==epoch
    raw=struct.unpack_from('<6h',evidence);physical=struct.unpack_from('<6i',evidence,12)
    ranges=[8000000]*3+[gyro*1000000]*3
    for i in range(6):
        magnitude=abs(physical[i]*32768)//ranges[i]
        expected=magnitude if physical[i]>=0 else -magnitude
        expected=max(-32768,min(32767,expected))
        assert raw[i]==expected,(network,odr,gyro,version,i,raw,physical,expected)
    for value,count in zip((sample.acc_x,sample.acc_y,sample.acc_z),raw[:3]):
        assert math.isclose(value,count*8*9.80665/32768,rel_tol=2e-6,abs_tol=1e-6)
    for value,count in zip((sample.gyr_x,sample.gyr_y,sample.gyr_z),raw[3:]):
        assert math.isclose(value,count*gyro*math.pi/(180*32768),rel_tol=2e-6,abs_tol=1e-6)
    assert sample.mag_x==sample.mag_y==sample.mag_z==0
    # Decode native MCU bytes with the unmodified generated schema too.
    pb=schema.Data_2();pb.ParseFromString(wire[1:]);assert pb.acc_x==sample.acc_x

bad=schema.Config(id_device='virtual-1',config_version=1,protocol_conf=schema.PROTOCOL_BLE,
                  acc_sampling=400,gyro_sensibility=500)
ack,_,_=run(bad);assert not DataCodec.deserialize_config_ack(ack).applied
bad.protocol_conf=0;bad.model_version=1
ack,_,_=run(bad);assert not DataCodec.deserialize_config_ack(ack).applied
print('PASS direct + virtual Wi-Fi/MQTT QoS 1: original protobuf -> MCU C decode -> six-axis binary I2C -> MCU SI conversion + C protobuf -> original DataCodec; bridge is byte-for-byte transport only')
