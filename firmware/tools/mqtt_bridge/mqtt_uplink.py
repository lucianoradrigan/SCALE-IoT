"""One physical MQTT 3.1.1 session for many virtual nodes.

Dependency-free bounded QoS1 subset over TCP (optional TLS). The concentrator
owns uplink storage; no C PUBACK is emitted until the real broker PUBACK arrives.
This is a prototype transport, not a general-purpose MQTT client library.
"""
import argparse
from collections import OrderedDict
import json
import os
from pathlib import Path
import select
import socket
import ssl
import struct
import subprocess
import sys
import time
from gateway_wire import Frame, Decoder, UPLINK, PUBACK, CONFIG, CONFIG_RESULT, HELLO, topic_for, valid_identity

MAX_MQTT = 2048
MAX_CONFIGS = 64


def text(value):
    data = value.encode('utf-8')
    return struct.pack('!H', len(data)) + data


def packet(header, body=b''):
    if len(body) > MAX_MQTT:
        raise ValueError('MQTT packet too large')
    n = len(body); remaining = bytearray()
    while True:
        digit = n % 128; n //= 128
        remaining.append(digit | (128 if n else 0))
        if not n:
            return bytes([header]) + remaining + body


def packets(buffer):
    result = []
    while len(buffer) >= 2:
        pos = 1; size = 0; scale = 1
        while True:
            if pos >= len(buffer):
                return result
            if pos > 4:
                raise ValueError('Invalid MQTT remaining length')
            digit = buffer[pos]; size += (digit & 127) * scale; scale *= 128; pos += 1
            if size > MAX_MQTT:
                raise ValueError('MQTT receive bound exceeded')
            if not digit & 128:
                break
        if len(buffer) < pos+size:
            break
        result.append((buffer[0], bytes(buffer[pos:pos+size])))
        del buffer[:pos+size]
    return result


class Uplink:
    def __init__(self, child, host, port, client_id='nebula-fpga-bridge', tls=False,
                 cafile=None, username=None, password=None, ack_timeout=3.0, connector=None):
        self.child, self.host, self.port = child, host, port
        self.client_id, self.tls, self.cafile = client_id, tls, cafile
        self.username, self.password, self.ack_timeout = username, password, ack_timeout
        self.connector = connector
        self.socket = None; self.stage = 'offline'; self.retry_at = 0.0
        self.decoder = Decoder(); self.epoch = None
        self.net_in = bytearray(); self.net_out = bytearray(); self.to_child = bytearray()
        self.pending = None; self.last_confirmed = None; self.next_id = 2
        self.config_sequence = 1; self.configs = {}; self.config_cache = OrderedDict()
        self.last_io = time.monotonic(); self.response_at = 0.0
        self.stats = dict(connects=0, reconnects=0, publishes=0, pubacks=0,
                          config_accepted=0, config_rejected=0, protocol_errors=0,
                          upstream_wall_us_total=0, upstream_wall_us_max=0, bridge_backpressure=0)
        os.set_blocking(child.stdout.fileno(), False); os.set_blocking(child.stdin.fileno(), False)

    def queue_child(self, frame):
        wire = frame.encode()
        if len(self.to_child)+len(wire) > 65536:
            self.stats['bridge_backpressure'] += 1
            return False
        self.to_child.extend(wire)
        return True

    def finish_pending(self):
        if not self.pending or not self.pending.get('confirmed'):
            return
        frame=self.pending['frame']
        if self.queue_child(Frame(PUBACK,frame.epoch,frame.token,frame.node)):
            self.last_confirmed=(frame.epoch,frame.token);self.pending=None

    def disconnect(self):
        if self.socket is not None:
            self.socket.close()
        self.socket = None; self.stage = 'offline'; self.net_in.clear(); self.net_out.clear()
        self.retry_at = time.monotonic()+0.1
        if self.pending:
            self.pending['sent'] = False
        self.stats['reconnects'] += 1

    def connect(self):
        sock = self.connector() if self.connector else socket.create_connection((self.host, self.port), timeout=0.3)
        if self.tls:
            sock = ssl.create_default_context(cafile=self.cafile).wrap_socket(sock, server_hostname=self.host)
        sock.setblocking(False); self.socket = sock; self.stage = 'connack'
        flags = 2  # Clean session; pending uplinks remain in concentrator RAM.
        body = text(self.client_id)
        if self.username is not None:
            flags |= 128; body += text(self.username)
        if self.password is not None:
            flags |= 64; body += text(self.password)
        self.net_out.extend(packet(0x10, b'\0\4MQTT\4'+bytes([flags])+b'\0\x1e'+body))
        self.response_at = time.monotonic()+self.ack_timeout; self.stats['connects'] += 1

    def frame(self, frame):
        if frame.kind == HELLO:
            if self.epoch is not None and frame.epoch != self.epoch:
                self.pending = None; self.last_confirmed = None; self.configs.clear(); self.config_cache.clear()
                self.to_child.clear(); self.disconnect()
            self.epoch = frame.epoch
        elif frame.kind == UPLINK:
            topic = topic_for(frame); key = (frame.epoch, frame.token)
            if key == self.last_confirmed:
                self.queue_child(Frame(PUBACK, frame.epoch, frame.token, frame.node))
                return
            if self.pending:
                if key != (self.pending['frame'].epoch, self.pending['frame'].token):
                    raise ValueError('Concentrator changed outstanding lease')
                return
            self.epoch = frame.epoch
            self.pending = dict(frame=frame, topic=topic, id=self.next_id, attempts=0, sent=False, received_at=time.monotonic())
            self.next_id = self.next_id+1 if self.next_id<65535 else 2
        elif frame.kind == CONFIG_RESULT:
            item = self.configs.get(frame.token)
            if item is None or frame.epoch != self.epoch or len(frame.payload) != 4:
                return
            status = struct.unpack('<i', frame.payload)[0]
            if status in (-2, -6):  # Temporarily offline / bounded queue full.
                item['retry'] = time.monotonic()+0.1
                return
            if status == 0:
                self.stats['config_accepted'] += 1
            else:
                self.stats['config_rejected'] += 1
            if item['mqtt_id']:
                if self.socket is not None:
                    self.net_out.extend(packet(0x40, struct.pack('!H', item['mqtt_id'])))
                self.config_cache[item['mqtt_id']] = item['key']
                while len(self.config_cache)>MAX_CONFIGS:
                    self.config_cache.popitem(last=False)
            del self.configs[frame.token]

    def mqtt(self, header, body):
        kind = header >> 4
        if kind == 2 and self.stage == 'connack':
            if header != 0x20 or len(body)!=2 or body[0]>1 or body[1]:
                raise ValueError('Broker rejected CONNECT')
            self.net_out.extend(packet(0x82, b'\0\1'+text('/topic/nebulaedge/+/config')+b'\1'))
            self.stage = 'suback'; self.response_at = time.monotonic()+self.ack_timeout
        elif kind == 9 and self.stage == 'suback':
            if header != 0x90 or body != b'\0\1\1':
                raise ValueError('Broker did not grant QoS1 subscription')
            self.stage = 'ready'
        elif kind == 4:
            if header != 0x40 or len(body)!=2 or not int.from_bytes(body,'big'):
                raise ValueError('Invalid PUBACK')
            if self.pending and self.pending['sent'] and int.from_bytes(body,'big')==self.pending['id']:
                if not self.pending.get('confirmed'):
                    latency_us=int((time.monotonic()-self.pending['received_at'])*1000000)
                    self.stats['upstream_wall_us_total']+=latency_us
                    self.stats['upstream_wall_us_max']=max(self.stats['upstream_wall_us_max'],latency_us)
                    self.stats['pubacks']+=1
                self.pending['confirmed']=True
                self.finish_pending()
        elif kind == 3:
            qos = (header>>1)&3
            if qos>1 or len(body)<2:
                raise ValueError('Unsupported configuration PUBLISH')
            n = int.from_bytes(body[:2],'big'); pos = n+2
            if not n or pos>len(body):
                raise ValueError('Invalid configuration topic')
            topic = body[2:pos].decode('utf-8'); parts = topic.split('/')
            mqtt_id = 0
            if qos:
                if pos+2>len(body):
                    raise ValueError('Missing PUBLISH id')
                mqtt_id = int.from_bytes(body[pos:pos+2],'big'); pos += 2
                if not mqtt_id:
                    raise ValueError('Zero PUBLISH id')
            payload = body[pos:]
            valid = len(parts)==5 and parts[:3]==['','topic','nebulaedge'] and parts[4]=='config' and valid_identity(parts[3]) and 0<len(payload)<=512
            if not valid or self.epoch is None:
                self.stats['config_rejected'] += 1
                if mqtt_id:
                    self.net_out.extend(packet(0x40,struct.pack('!H',mqtt_id)))
                return
            key = (topic, payload, bool(header&1))
            if header&8 and mqtt_id in self.config_cache and self.config_cache[mqtt_id]==key:
                self.net_out.extend(packet(0x40,struct.pack('!H',mqtt_id))); return
            for item in self.configs.values():
                if mqtt_id and item['mqtt_id']==mqtt_id and item['key']==key:
                    return
            if len(self.configs)>=MAX_CONFIGS:
                raise ValueError('Configuration queue full; reconnect for broker retry')
            token = self.config_sequence; self.config_sequence += 1
            frame = Frame(CONFIG,self.epoch,token,identity=parts[3],payload=payload,flags=header&1)
            self.configs[token] = dict(frame=frame,mqtt_id=mqtt_id,key=key,retry=time.monotonic()+0.1)
            self.queue_child(frame)
        elif kind == 13 and header==0xd0 and not body:
            if self.stage=='ping':
                self.stage='ready'
        else:
            raise ValueError('Unexpected MQTT control packet')

    def run(self, duration):
        end = time.monotonic()+duration
        while time.monotonic()<end:
            now = time.monotonic()
            self.finish_pending()
            if self.child.poll() is not None:
                break
            if self.socket is None and self.epoch is not None and now>=self.retry_at:
                try:
                    self.connect()
                except (OSError, ValueError):
                    self.disconnect()
            if self.socket is not None:
                if self.stage in ('connack','suback','ping') and now>self.response_at:
                    self.disconnect()
                elif self.pending and not self.pending.get('confirmed') and self.pending['sent'] and now>self.pending['deadline']:
                    self.disconnect()
            if self.socket is not None and self.stage=='ready':
                if self.pending and not self.pending.get('confirmed') and not self.pending['sent']:
                    p = self.pending
                    self.net_out.extend(packet(0x32 | (8 if p['attempts'] else 0),text(p['topic'])+struct.pack('!H',p['id'])+p['frame'].payload))
                    p['sent']=True;p['attempts']+=1;p['deadline']=now+self.ack_timeout;self.stats['publishes']+=1
                elif now-self.last_io>10:
                    self.net_out.extend(packet(0xc0));self.stage='ping';self.response_at=now+self.ack_timeout
            for item in list(self.configs.values()):
                if now>=item['retry']:
                    self.queue_child(item['frame']);item['retry']=now+0.1
            reads=[self.child.stdout]; writes=[]
            if self.to_child:
                writes.append(self.child.stdin)
            if self.socket is not None:
                reads.append(self.socket)
                if self.net_out:
                    writes.append(self.socket)
            readable,writable,_=select.select(reads,writes,[],0.01)
            try:
                if self.child.stdout in readable:
                    data=os.read(self.child.stdout.fileno(),4096)
                    if not data:
                        break
                    for frame in self.decoder.feed(data):
                        self.frame(frame)
                if self.child.stdin in writable:
                    n=os.write(self.child.stdin.fileno(),self.to_child);del self.to_child[:n]
                if self.socket is not None and self.socket in writable:
                    n=self.socket.send(self.net_out);del self.net_out[:n];self.last_io=now
                if self.socket is not None and self.socket in readable:
                    data=self.socket.recv(4096)
                    if not data:
                        self.disconnect();continue
                    self.net_in.extend(data)
                    if len(self.net_in)>65536:
                        raise ValueError('MQTT receive buffer full')
                    for header,body in packets(self.net_in):
                        self.mqtt(header,body)
                    self.last_io=now
            except (ssl.SSLWantReadError, ssl.SSLWantWriteError):
                pass
            except (ConnectionError, OSError, ValueError, UnicodeError):
                self.stats['protocol_errors']+=1;self.disconnect()
        if self.socket is not None:
            self.socket.close();self.socket=None
        self.stats['framing_errors']=self.decoder.errors
        return self.stats


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host',default='127.0.0.1');parser.add_argument('--port',type=int,default=1883)
    parser.add_argument('--nodes',type=int,default=4);parser.add_argument('--duration',type=int,default=10)
    parser.add_argument('--firmware',default=str(Path(__file__).resolve().parents[2]/'platforms/host/gateway_host'))
    parser.add_argument('--sd', action='store_true', help='Attach a private reserved 128-sector SD image per simulated node')
    parser.add_argument('--client-id',default='nebula-fpga-bridge');parser.add_argument('--stats',type=Path)
    parser.add_argument('--tls',action='store_true');parser.add_argument('--cafile')
    parser.add_argument('--username');parser.add_argument('--password-env')
    args=parser.parse_args()
    if not valid_identity(args.client_id):
        parser.error('Client id must be 1-63 topic-safe printable ASCII characters')
    if not 1<=args.nodes<=32 or not 1<=args.duration<=86400 or not 1<=args.port<=65535:
        parser.error('Invalid node count, duration or port')
    password=os.environ[args.password_env] if args.password_env else None
    if password is not None and args.username is None:
        parser.error('A password requires a username')
    child=subprocess.Popen([args.firmware,str(args.nodes),str(args.duration),'1' if args.sd else '0'],stdin=subprocess.PIPE,stdout=subprocess.PIPE,bufsize=0)
    try:
        bridge=Uplink(child,args.host,args.port,args.client_id,args.tls,args.cafile,args.username,password)
        stats=bridge.run(args.duration+0.5)
    finally:
        child.stdin.close()
        try:
            child.wait(timeout=2)
        except subprocess.TimeoutExpired:
            child.terminate();child.wait(timeout=2)
        child.stdout.close()
    if args.stats:
        args.stats.write_text(json.dumps(stats,indent=2)+'\n')
    print(json.dumps(stats),file=sys.stderr)
    return child.returncode if child.returncode else 0


if __name__=='__main__':
    sys.exit(main())
