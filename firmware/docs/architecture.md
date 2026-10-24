# C physical sensor and MCU boundaries

components/signal_source/inertial_regressor.c produces six physical quantities before quantization. It contains no sensor addresses, ranges, ODR or I2C API. components/sensor/sensor.c is the distinct sampler/quantizer/register bank: ODR and power govern commits, and configured ranges map physical units into signed 16-bit words.

I2C HAL transfers actual binary uint8 register data. The reused bmi270_min driver assembles signed words and converts acceleration to m/s² and gyro to rad/s in MCU C. fw_app_step computes real original DSP and passes converted readings to fw_proto_data2, also C firmware. Normal outgoing messages are the original 0x02-prefixed Data_2 protobuf. The bridge only selects the node topic and forwards bytes unchanged.

Incoming original Config protobuf is enqueued with retained metadata, then decoded and applied inside the MCU configuration service. That service generates ConfigAck protobuf directly. Unknown network credential fields are bounded/skipped; the selected virtual sensor/MQTT profile rejects unsupported transport/model modes. Clock synchronization, idempotent versions, sensor recovery and sleep/wake are independent firmware services.

Physical evidence is latched at each sensor commit, not inferred from the newest physical state at read time. Accelerometer and gyro ODR can differ, so one coherent register burst can contain axis groups with different acquisition timestamps, as in an asynchronous sensor. This monitor metadata validates the path; it never replaces bytes consumed by MCU conversion.

fleet_init defaults to protobuf firmware. Explicit legacy mode remains for old CRC-frame tests. DSP feature diagnostics still use a distinct internal frame kind and cannot be forwarded to the original data topic. Virtual radio maintains bounded complete frames and a simplified channel; it has no real broker/physical Wi-Fi connection.

Host contexts are scheduled serially; native code executes actual DSP/protobuf but virtual CPU instruction time is not modeled. I2C is transactional, with byte-clock budget accounting. Energy uses synthetic state powers until calibrated. No FPGA deployment is required to execute or verify this software path.
