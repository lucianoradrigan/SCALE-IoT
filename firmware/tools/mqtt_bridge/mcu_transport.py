"""Transport routing only: MCU payloads already contain final protobuf bytes."""

def forward_mcu_payload(identity, channel, payload):
    if not identity or any(c in identity for c in '/+#'):
        raise ValueError('Invalid node identity')
    if channel not in ('data','config/ack','infer/result') or not payload:
        raise ValueError('Unsupported or empty MCU payload')
    if channel=='data' and payload[0] not in (2,4):
        raise ValueError('Internal/debug frames are not original telemetry protobuf')
    if channel=='config/ack' and payload[0]!=0x0a:
        raise ValueError('ConfigAck must be MCU protobuf, not a legacy envelope')
    if channel=='infer/result' and payload[0]!=7:
        raise ValueError('InferResult must be MCU typed protobuf')
    return f'/topic/nebulaedge/{identity}/{channel}',bytes(payload)
