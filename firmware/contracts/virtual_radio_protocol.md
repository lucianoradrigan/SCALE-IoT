# Virtual radio contract — shared host medium v3

Independent station/session extension: [virtual_wifi_mqtt.md](../docs/virtual_wifi_mqtt.md). Host node capacity is configurable (default 32), channel masks are uint64, and new descriptor kinds WIFI/MQTT carry internal management / actual bounded MQTT packet bytes. Session-generation and no-ACK broadcast metadata remain internal.

Current baseline design and tested fidelity: [radio/sleep profiles](../docs/radio_sleep_profiles.md).

Portable queues hold four complete frames, maximum 512 bytes. Atomic admission returns FW_E_OVERFLOW when full. Original Config protobuf enters MCU RX; MCU produces typed Data_2 and untyped ConfigAck protobuf (encoder bound 256 bytes). Payload kind, destination, packet ID, deadline, creation time, config version and sensor ranges are internal descriptors and never added to original wire messages. The isolated Config policy extension is described in contracts/mcu_policy.proto.

The event-driven shared medium includes both uplink and downlink, DIFS/SIFS, frozen slot backoff, contention windows, simultaneous collision, PHY packet errors, separate ACK loss, retries, descriptor deduplication and finite queue expiry. Default profile and limitations are defined in docs/radio_sleep_profiles.md and components/radio/virtual_medium.c. MCU polling is 125 us; radio airtime is no longer rounded to that quantum. No real MQTT PUBACK is implied by a MAC completion.

Completion entries contain packet_id, completed_us, terminal status, receiver-delivered flag and attempts. Their bounded queue has a separate overflow counter. Host firmware polls these independently of enqueue success. RX full/concentrator backpressure and disconnected/sleeping peers produce bounded failures. Firmware acquisition and DSP do not consume receiver-side precomputed results.

## Optional legacy commands

These compatibility formats remain supported by fleet_init_legacy; default fleet_init uses original protobuf.

RX Config payload: ten LE u32 words: version, accel ODR x10, gyro ODR x10, accel range g, gyro range dps, accel average, raw enabled, features mode, RPM x1000, raw publish interval ms; trailing LE CRC16-CCITT-FALSE over 40 bytes. Exactly 42 bytes. Per-node RX queue provides destination routing; no raw C struct serialization. Malformed length/CRC/field width yields a negative ACK with no configuration application.

ACK: 18 bytes: 0xac, version 1, requested config version u32, signed status i32, applied config version u32, reserved zero u16, trailing LE CRC16 over first 16 bytes. A pending ACK retries FIFO admission. Older versions return FW_E_VERSION; equal versions return FW_OK without applying changes, matching the original firmware. Sensor write failures invalidate the driver; subsequent valid reconfiguration reinitializes it.

MAC delivery in this host model is only a local event; no MQTT PUBACK is implied. No external protobuf compatibility is claimed. TX byte framing remains v0.2 as documented in `internal_packet_protocol.md`.

Extended node command v2: exactly 66 bytes. Prefix `N C 02 00`; 15 LE u32 words: the ten legacy settings above, acquisition_period_us, sleep_time_s, sleep_window_size, time_client, retained. Trailing CRC16 over the first 64 bytes. Zero acquisition period derives from ODR. Sleep zero disables discontinuous operation; zero window means one packet. Fresh time synchronizes before version comparison; retained time does not synchronize. Supported bounds are checked before software commit.

