"""Superseded migration reference, NOT the active MCU data path.

Current MCU C receives Config and packs Data_2/ConfigAck. Use mcu_transport.py
for forwarding; these Python conversion helpers remain historical references.
"""
import math
import struct
import schema_pb2 as schema


def crc16(data):
    crc=0xffff
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc=((crc<<1)^0x1021 if crc&0x8000 else crc<<1)&0xffff
    return crc


def config_to_command(payload, identity, *, retained=False, acquisition_period_us=0,
                      features=True, raw=True, rpm=1800.0):
    config=schema.Config();config.ParseFromString(payload)
    if config.id_device!=identity:
        raise ValueError('Config identity mismatch')
    if config.protocol_conf!=schema.PROTOCOL_MQTT:
        raise ValueError('Only virtual MQTT telemetry profile is implemented; no silent protocol substitution')
    if config.model_version or config.infer_source:
        raise ValueError('A validated inference backend is not installed')
    if config.config_version<1 or config.acc_sampling not in (25,50,100,200,400,800,1600):
        raise ValueError('Unsupported version or sensor ODR')
    if config.gyro_sensibility not in (125,250,500,1000,2000):
        raise ValueError('Unsupported gyro range')
    if config.send_interval_s>3600 or config.sleep_time_s>86400 or not 0<=config.sleep_window_size<=1000000:
        raise ValueError('Configuration exceeds current bounded firmware profile')
    if not math.isfinite(rpm) or not 0<=rpm<=100000:
        raise ValueError('Invalid RPM')
    if not 0<=acquisition_period_us<=10000000 or (acquisition_period_us and acquisition_period_us<125):
        raise ValueError('Invalid MCU acquisition period')
    # Original init uses average=4, acceleration range=8g, gyro ODR=400 Hz.
    words=(config.config_version,config.acc_sampling*10,4000,8,config.gyro_sensibility,
           4,int(raw),1 if features else 2,round(rpm*1000),config.send_interval_s*1000,
           acquisition_period_us,config.sleep_time_s,config.sleep_window_size,
           config.time_client,int(retained))
    body=b'NC\x02\x00'+struct.pack('<15I',*words)
    return body+struct.pack('<H',crc16(body))


def ack_to_gateway(frame, identity, time_client=0):
    if len(frame)!=18 or frame[:2]!=b'\xac\x01' or crc16(frame[:16])!=int.from_bytes(frame[16:],'little'):
        raise ValueError('Invalid configuration ACK')
    requested,status,applied=struct.unpack_from('<IiI',frame,2)
    ack=schema.ConfigAck(id_device=identity,config_version=requested,
                         applied=status==0,time_client=time_client,model_version_active=0)
    return ack.SerializeToString(),applied


def sample_to_gateway(frame, identity, *, config_version, acc_range_g, gyr_range_dps,
                      time_client=0):
    if len(frame)!=30 or frame[:3]!=b'\xa5\x01\x01' or frame[14:16]!=b'\x0c\x00' or crc16(frame[:-2])!=int.from_bytes(frame[-2:],'little'):
        raise ValueError('Invalid sample frame')
    if acc_range_g not in (2,4,8,16) or gyr_range_dps not in (125,250,500,1000,2000):
        raise ValueError('Invalid captured range metadata')
    raw=struct.unpack_from('<6h',frame,16)
    acc=[value*acc_range_g*9.80665/32768 for value in raw[:3]]
    gyro=[value*gyr_range_dps*math.pi/(180*32768) for value in raw[3:]]
    pb=schema.Data_2(id_device=identity,acc_x=acc[0],acc_y=acc[1],acc_z=acc[2],
                     gyr_x=gyro[0],gyr_y=gyro[1],gyr_z=gyro[2],
                     config_version_applied=config_version,time_client=time_client)
    # BMM350 is absent from this profile. Its fields retain protobuf defaults,
    # matching the original producer's behavior for an unavailable sensor.
    return bytes([schema.PACKET_TYPE_DATA_2])+pb.SerializeToString()


def topic(identity, suffix):
    if not identity or any(char in identity for char in '/+#'):
        raise ValueError('Invalid topic identity')
    if suffix not in ('data','config','config/ack'):
        raise ValueError('Unsupported topic')
    return f'/topic/nebulaedge/{identity}/{suffix}'
