> Legacy/internal diagnostic protocol only. Default telemetry now uses MCU-packed original protobuf. See protobuf_mcu.md. Never forward A5/CRC diagnostics as Data_2.

# Internal data frame v1

Little endian: 0xa5 u8, version=1 u8, type u8 (1 raw, 2 features, 3 inference), flags u8, node_id u16, sequence u32, virtual_time_us u32, payload length u16, payload, CRC16-CCITT-FALSE u16. Maximum 128 bytes. Raw payload is six int16 (acc then gyro); feature payload is 20 IEEE754 binary32 values in original feature order. No inference payload is emitted by P0.

This inherited wire lacks 64-bit timestamps/config version/message QoS. A new version is needed before bridge integration; never interpret it as Data_2 protobuf. MQTT conversion must preserve units and identities; ConfigAck externally has no type byte, whereas Data_2 has 0x02 followed by protobuf. Original schema is preserved under reference/.
