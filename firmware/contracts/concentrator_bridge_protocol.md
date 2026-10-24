# Concentrator to physical uplink bridge: NBG1, version 1

The portable concentrator holds per-node queues and publishes only virtually
delivered MCU protobuf packets. The bridge uses one real MQTT connection with
multiple node topics. The following framed byte stream is independent of UART,
SPI, USB, AXI-stream or host pipes. It is not the radio MAC protocol and is not
the protobuf payload format. No GPIO/RTL implementation is implied by this file.

All header integers and CRC are little endian. Maximum payload: 512 bytes;
identity: 0–63 topic-safe printable ASCII bytes; maximum valid frame: 609 bytes
inside a 640-byte implementation bound. There is no implicit null terminator.

| Offset | Size | Field |
|---|---:|---|
| 0 | 4 | ASCII `NBG1` |
| 4 | 1 | Message type |
| 5 | 1 | Flags |
| 6 | 2 | Zero-based node registry index, or 65535 for identity-routed Config |
| 8 | 8 | Lease token / Config request token |
| 16 | 8 | Virtual delivery timestamp in microseconds |
| 24 | 2 | Payload length |
| 26 | 1 | Channel: 1=data, 2=config/ack, 3=infer/result |
| 27 | 1 | Identity length |
| 28 | 4 | Concentrator boot/link epoch |
| 32 | variable | Identity bytes, then unchanged payload bytes |
| end−2 | 2 | CRC16-CCITT-FALSE over header, identity and payload |

Types:

1. UPLINK: concentrator → bridge. Lease token, node, epoch, identity, channel and
   original MCU bytes. QoS1 is implicit. Timestamp is when virtual delivery made
   the packet eligible. Repeating a lease does not dequeue or reassign it.
2. PUBACK: bridge → concentrator, after the external broker's matching QoS1
   PUBACK. Echo token, node and epoch; flags/channel/identity/payload are empty.
   Stale epoch/token/node acknowledgements cannot release another record.
3. CONFIG: bridge → concentrator. Topic-derived identity, opaque Config protobuf,
   request token; flag bit 0 is retained. Index may be 65535; registry resolves it.
4. CONFIG_RESULT: concentrator → bridge. Echo request token/epoch/identity; four
   little-endian signed bytes contain `fw_status_t`. This acknowledges local
   routing/cache admission, not MCU application. ConfigAck is a separate uplink.
5. HELLO: concentrator → bridge. Boot epoch and a two-byte little-endian node
   count. It precedes opening/subscribing the external MQTT session in the host
   adapter. Epoch changes invalidate old lease/config acknowledgements.

The epoch is a caller-supplied boot generation (host demo derives it from
monotonic time and PID), not a cryptographic nonce. It must change after a real
concentrator restart; token counters must not wrap within one epoch.

The portable C core assumes one serialized API owner; the host event loop
provides it. A concurrent hardware/interrupt port needs its own arbitration
and clock-domain crossing FIFOs.

The stream decoder accepts partial and concatenated frames, validates length
and CRC and resynchronizes after malformed bytes. Producers must preserve a
frame until the receiver has accepted all its bytes. Host stdout/stdin are
nonblocking, with bounded response/input buffers. A hardware ready/valid or
FIFO adapter must supply equivalent byte ordering and backpressure. UART/SPI
flow control and the selected FPGA pins are not implemented yet.

The concentrator does not release an uplink merely because it was read over
this link. One stable lease is outstanding globally; the physical broker
PUBACK releases it and advances round-robin arbitration. The bridge caches its
most recent confirmed lease to answer an internal-link duplicate without
republishing. This is at-least-once delivery, not exactly-once persistence.
Cold process/FPGA reset loses RAM queues unless a separate persistent layer is
provided; logical node SD backlogs are distinct from concentrator RAM.
