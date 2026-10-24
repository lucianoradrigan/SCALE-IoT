"""Bounded byte stream contract shared by concentrator and uplink adapter."""
import binascii
import struct
from dataclasses import dataclass

HEADER = struct.Struct('<4sBBHQQHBBI')
UPLINK, PUBACK, CONFIG, CONFIG_RESULT, HELLO = range(1, 6)
DATA, ACK, INFER = range(1, 4)
MAX_PAYLOAD, MAX_FRAME = 512, 640


def valid_identity(identity):
    return 0 < len(identity) <= 63 and all(33 <= ord(c) <= 126 and c not in '/+#' for c in identity)


@dataclass(frozen=True)
class Frame:
    kind: int
    epoch: int
    token: int = 0
    node: int = 65535
    virtual_us: int = 0
    channel: int = 0
    identity: str = ''
    payload: bytes = b''
    flags: int = 0

    def encode(self):
        identity = self.identity.encode('ascii')
        if self.kind not in range(1, 6) or len(self.payload) > MAX_PAYLOAD or (identity and not valid_identity(self.identity)):
            raise ValueError('Invalid bridge frame')
        wire = HEADER.pack(b'NBG1', self.kind, self.flags, self.node, self.token,
                           self.virtual_us, len(self.payload), self.channel, len(identity), self.epoch)
        wire += identity + self.payload
        return wire + struct.pack('<H', binascii.crc_hqx(wire, 65535))


class Decoder:
    def __init__(self):
        self.buffer = bytearray()
        self.errors = 0

    def feed(self, data):
        if len(self.buffer) + len(data) > 65536:
            raise ValueError('Bridge input exceeds bounded buffer')
        self.buffer.extend(data)
        frames = []
        while len(self.buffer) >= HEADER.size:
            magic, kind, flags, node, token, virtual_us, length, channel, idlen, epoch = HEADER.unpack_from(self.buffer)
            total = HEADER.size + idlen + length + 2
            if magic != b'NBG1' or kind not in range(1, 6) or length > MAX_PAYLOAD or idlen > 63 or total > MAX_FRAME:
                del self.buffer[0]; self.errors += 1; continue
            if len(self.buffer) < total:
                break
            wire = bytes(self.buffer[:total])
            if binascii.crc_hqx(wire[:-2], 65535) != struct.unpack_from('<H', wire, total-2)[0]:
                del self.buffer[0]; self.errors += 1; continue
            del self.buffer[:total]
            try:
                identity = wire[32:32+idlen].decode('ascii')
                if identity and not valid_identity(identity):
                    raise ValueError('Invalid identity')
                frames.append(Frame(kind, epoch, token, node, virtual_us, channel,
                                    identity, wire[32+idlen:-2], flags))
            except (UnicodeError, ValueError):
                self.errors += 1
        return frames


def topic_for(frame):
    suffix = {DATA: 'data', ACK: 'config/ack', INFER: 'infer/result'}.get(frame.channel)
    if frame.kind != UPLINK or not suffix or not valid_identity(frame.identity):
        raise ValueError('Unsupported uplink route')
    if not frame.payload or (frame.channel == DATA and frame.payload[0] not in (2, 4)) or (frame.channel == INFER and frame.payload[0] != 7):
        raise ValueError('Unexpected payload kind')
    return f'/topic/nebulaedge/{frame.identity}/{suffix}'
