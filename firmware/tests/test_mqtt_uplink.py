"""Real MQTT byte streams over socketpair, with a minimal protocol fixture.

TCP socket creation is forbidden by this environment; this is deliberately not
called a Mosquitto or Wi-Fi test. A real C fleet process supplies all MCU data.
"""
from pathlib import Path
import json
import os
import select
import socket
import struct
import subprocess
import sys
import threading
import time
sys.dont_write_bytecode=True
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'tools/mqtt_bridge'))
from gateway_wire import Frame, Decoder, UPLINK, PUBACK, CONFIG, HELLO, DATA, topic_for
from mqtt_uplink import Uplink, packet, packets, text
import schema_pb2 as original
from policy_config import build_config


class StreamSocket:
    """Use fd I/O: the sandbox also denies sendto/recvfrom on Unix sockets."""
    def __init__(self, sock, timeout=None):
        self.sock=sock;self.timeout=timeout
    def fileno(self):
        return self.sock.fileno()
    def setblocking(self, flag):
        os.set_blocking(self.fileno(),flag)
    def send(self, data):
        return os.write(self.fileno(),data)
    def sendall(self, data):
        while data:
            count=self.send(data);data=data[count:]
    def recv(self, maximum):
        if self.timeout is not None and not select.select([self],[],[],self.timeout)[0]:
            raise socket.timeout()
        return os.read(self.fileno(),maximum)
    def close(self):
        self.sock.close()


class BrokerFixture:
    def __init__(self, configuration, fail_first=False):
        self.configuration=configuration;self.fail_first=fail_first
        self.clients=[];self.threads=[];self.received=[];self.errors=[];self.connections=0
        self.stopping=False;self.retried=False;self.fault_payload=None

    def connect(self):
        client,server=socket.socketpair()
        client=StreamSocket(client);server=StreamSocket(server,.1)
        self.connections+=1;index=self.connections
        thread=threading.Thread(target=self.serve,args=(server,index),daemon=True)
        self.threads.append(thread);thread.start()
        return client

    def serve(self,connection,index):
        buffer=bytearray();active=False
        try:
            while not self.stopping:
                try:
                    chunk=connection.recv(4096)
                except socket.timeout:
                    continue
                if not chunk:
                    break
                buffer.extend(chunk)
                for header,body in packets(buffer):
                    kind=header>>4
                    if kind==1:
                        assert body[:7]==b'\0\4MQTT\4'
                        assert body[7]==2
                        n=int.from_bytes(body[10:12],'big');identity=body[12:12+n].decode()
                        self.clients.append(identity);active=True
                        # Fragmentation is intentional.
                        connection.sendall(b'\x20');connection.sendall(b'\x02\0\0')
                    elif kind==8:
                        assert active and header==0x82 and body[:2]==b'\0\1'
                        n=int.from_bytes(body[2:4],'big');assert body[4:4+n].decode()=='/topic/nebulaedge/+/config'
                        assert body[-1]==1
                        connection.sendall(b'\x90\x03\0\1\1')
                        payload=self.configuration.SerializeToString()
                        # Real downlink Config is emitted with retained and QoS1.
                        connection.sendall(packet(0x33,text('/topic/nebulaedge/virtual-2/config')+b'\0\x63'+payload))
                    elif kind==3:
                        assert header&6==2
                        n=int.from_bytes(body[:2],'big');topic=body[2:2+n].decode()
                        identifier=body[2+n:4+n];payload=body[4+n:]
                        self.received.append((topic,payload,index,identifier))
                        if self.fail_first and index==1:
                            self.fault_payload=(topic,payload)
                            connection.close();return  # Accept publication, lose PUBACK.
                        if self.fault_payload==(topic,payload) and not self.retried:
                            self.retried=True;assert header&8
                        connection.sendall(packet(0x40,identifier))
                    elif kind==4:
                        assert body==b'\0\x63'  # Bridge's Config admission ACK.
                    elif kind==12:
                        connection.sendall(b'\xd0\0')
                    else:
                        raise AssertionError((header,body))
        except (BrokenPipeError,ConnectionResetError):
            pass
        except Exception as error:
            self.errors.append(repr(error))
        finally:
            connection.close()

    def stop(self):
        self.stopping=True
        for thread in self.threads:
            thread.join(timeout=.5)
        assert not self.errors,self.errors


def framing():
    sample=original.Data_2(id_device='virtual-1',acc_x=1.25)
    frame=Frame(UPLINK,4,19,0,25,DATA,'virtual-1',b'\2'+sample.SerializeToString())
    wire=frame.encode();decoder=Decoder();output=[]
    for value in b'junk'+wire:
        output.extend(decoder.feed(bytes([value])))
    assert output==[frame] and decoder.errors==4
    broken=bytearray(wire);broken[-1]^=1
    assert Decoder().feed(broken+wire)==[frame]
    assert topic_for(frame)=='/topic/nebulaedge/virtual-1/data'
    assert Decoder().feed(Frame(HELLO,4).encode())[0].epoch==4


def ipc_backpressure():
    child=subprocess.Popen(['cat'],stdin=subprocess.PIPE,stdout=subprocess.PIPE,bufsize=0)
    try:
        bridge=Uplink(child,'unused',1883)
        frame=Frame(UPLINK,9,55,0,0,DATA,'virtual-1',b'\2\x0a\x09virtual-1')
        bridge.pending=dict(frame=frame,topic=topic_for(frame),id=2,sent=True,received_at=time.monotonic())
        bridge.to_child.extend(b'x'*65536)
        bridge.mqtt(0x40,b'\0\2')
        assert bridge.pending['confirmed'] and bridge.stats['pubacks']==1 and bridge.stats['bridge_backpressure']==1
        bridge.disconnect();assert bridge.pending['confirmed']
        bridge.to_child.clear();bridge.finish_pending()
        assert bridge.pending is None and bridge.last_confirmed==(9,55)
        bridge.frame(frame)
        replies=Decoder().feed(bridge.to_child)
        assert len(replies)==2 and all(x.kind==PUBACK and x.token==55 for x in replies)
    finally:
        child.stdin.close();child.wait(timeout=2);child.stdout.close()


def end_to_end(fail_first, full_features=False):
    configuration=build_config('virtual-2',7,telemetry='both' if full_features else 'raw',
        communication='store-forward' if full_features else 'live', upload_interval_ms=250,
        upload_window_ms=500, send_interval_s=1,odr=1600 if full_features else 800,gyro=500 if full_features else 250)
    broker=BrokerFixture(configuration,fail_first)
    duration=4 if full_features else 3
    firmware=root/('build/ml/gateway_host_ml' if full_features else 'platforms/host/gateway_host')
    child=subprocess.Popen([str(firmware),'4',str(duration),'1' if full_features else '0'],stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,bufsize=0,cwd=root)
    try:
        bridge=Uplink(child,'socketpair-fixture',1883,connector=broker.connect,ack_timeout=.5)
        stats=bridge.run(duration+.5)
    finally:
        child.stdin.close();child.wait(timeout=3);child.stdout.close();broker.stop()
    stderr=child.stderr.read().decode();child.stderr.close()
    assert child.returncode==0,stderr
    metrics=json.loads(stderr.strip().splitlines()[-1])
    if not stats['pubacks'] or not metrics['confirmed_upstream']:
        print('DEBUG',stats,metrics,broker.errors,broker.clients,len(broker.received),file=sys.stderr)
    assert stats['pubacks']>0 and metrics['confirmed_upstream']>0
    assert broker.clients and set(broker.clients)=={'nebula-fpga-bridge'}
    assert len(broker.clients)==(2 if fail_first else 1),(broker.clients,stats,broker.errors)
    assert stats['framing_errors']==0 and stats['config_accepted']>=1
    seen=set();ack_seen=False;infer_seen=set()
    for topic,payload,_,_ in broker.received:
        identity=topic.split('/')[3]
        if topic.endswith('/data') and payload[:1]==b'\2':
            data=original.Data_2.FromString(payload[1:]);assert data.id_device==identity;seen.add(identity)
            if data.id_device=='virtual-2' and data.config_version_applied:
                assert data.config_version_applied==7
        elif topic.endswith('/infer/result'):
            result=original.InferResult.FromString(payload[1:]);assert payload[0]==7 and result.id_device==identity
            assert result.input_kind==2 and result.status==0 and len(result.probs)==3
            infer_seen.add(identity)
        elif topic.endswith('/config/ack'):
            ack=original.ConfigAck.FromString(payload)
            assert ack.id_device=='virtual-2' and ack.config_version==7 and ack.applied
            ack_seen=True
    assert seen=={'virtual-1','virtual-2','virtual-3','virtual-4'},seen
    assert ack_seen
    if full_features and ('virtual-2' not in infer_seen or not metrics['sd_retired'] or not metrics['inferences']):
        print('DEBUG_FULL',stats,metrics,infer_seen,file=sys.stderr)
    if full_features:
        assert 'virtual-2' in infer_seen and metrics['sd_retired']>0 and metrics['inferences']>0
    if fail_first:
        assert broker.retried and stats['reconnects']>=1
    return dict(fail_first=fail_first,full_features=full_features,bridge=stats,concentrator=metrics,identities=sorted(seen),
                sessions=len(broker.clients),transport='OS socketpair MQTT stream, not TCP/Wi-Fi/Mosquitto')


framing()
ipc_backpressure()
results=[end_to_end(False),end_to_end(True)]
if '--with-ml' in sys.argv[1:]:
    assert (root/'build/ml/gateway_host_ml').exists(), 'Build the TFLM-enabled host first'
    results.append(end_to_end(False,True))
    print('PASS full TFLM + private SD nodes -> internal concentrator -> MQTT stream; gateway-selected store-forward and inference results')
summary_name='mqtt_uplink_ml_summary.json' if '--with-ml' in sys.argv[1:] else 'mqtt_uplink_summary.json'
(root/'results'/summary_name).write_text(json.dumps(results,indent=2)+'\n')
print('PASS byte-fragmented bridge framing; four actual MCU nodes -> one MQTT client -> protobuf decoding; targeted Config -> actual MCU ACK')
print('PASS lost broker PUBACK/disconnect: same leased publication retries with DUP and no premature node acknowledgement')
print('LIMIT: TCP bind/connect unavailable in sandbox; broker is a minimal MQTT protocol fixture over socketpair, not Mosquitto')
