# BMI270 P0 functional profile

Address 0x68, CHIP_ID 0x24. Registers: 0x00 CHIP_ID; 0x03 DRDY acc bit7 / gyro bit6; 0x0c–0x11 acc XYZ; 0x12–0x17 gyro XYZ; 0x18–0x1a sensortime (24 bits, nominal 39.0625 us); 0x21 init status; 0x40/41 ACC_CONF/range; 0x42/43 GYR_CONF/range; 0x59 virtual init shortcut; 0x7c/7d power; 0x7e soft reset.

ODR codes 5..12 map to 12.5..1600 Hz; accelerometer range codes 0..3 mean 2/4/8/16 g. Gyro codes 0..4 mean 2000/1000/500/250/125 dps. Registers store signed little-endian int16. Input acceleration is milli-g; range conversion uses 32768 counts/full scale and saturates. The AR process advances first when physical and sensor ticks coincide. Configuration restarts only the affected sampling deadline. Reset preserves external physical state.

One output sample, no FIFO. Each acc commit while DRDY is already set increments overwritten. A 6/12-byte read latches one functional snapshot and clears acc DRDY (12 also clears gyro). Repeated raw burst reads increment duplicate count. Different accel/gyro ODRs naturally produce different axis timestamps; atomic register snapshot does not imply equal acquisition times.

Only one-byte writes and 1..16-byte reads are supported. Invalid address/register writes fail. No INIT_DATA upload, filter transfer function, selftest or physical startup timing. P1 interface: open-drain SCL/SDA with explicit START/address/ACK/register/repeated-START/data/NACK/STOP; sample_tick must not mutate an in-progress snapshot. This interface is specified, not implemented.

Correction relative to v0.2: PWR_CTRL bit1 enables gyro, bit2 enables acceleration and bit3 enables temperature. Driver init writes 0x06, matching original toggle_sensors(0,1,1,0); 0x0c must not enable gyro. A dedicated test isolates these bits. Gyro 3200 Hz alternates 312/313 us deadlines for an exact mean period of 312.5 us; the driver rejects gyro 12.5 Hz.

Physical source is now the standalone six-axis components/signal_source/inertial_regressor.c. Sensor quantization uses each accelerometer axis in micro-g and each gyro axis in micro-degrees/s, not copies of one scalar. The monitor stores the physical vector at each commit separately from model state at read time. The 12-byte burst contains six signed int16 little-endian words; MCU scaling occurs only after the I2C read. Exact example: ±8g gives 1g -> 4096 -> bytes 00 10 -> MCU 9.80665 m/s². See inertial_regressor.md for units and physical profiles.
