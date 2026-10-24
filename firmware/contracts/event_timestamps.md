# Time domains

Host fleet and sensor use monotonic uint64 microseconds; scheduling quantum 125 us. Sensor physical evolution cadence is 125 us independently of MCU reads. Config/control is polled before due acquisition. Deadline policy skips missed MCU deadlines, without fabricating historical reads. Output sample ID and commit time are monitor metadata.

`t_virtual_us` is simulated time. `t_wall_ns` is an independent UTC host timestamp at summary export, not an event latency. `cpu_cycles` is an inherited column holding a synthetic operation proxy in host_mock; clock_hz=0 makes its uncalibrated status explicit. Native DSP wall time is not charged as RV32 virtual time. I2C budget is a separate estimate, never added again to measured latency. Target timebase requires high-low-high coherent 64-bit reads and documented reset/CDC semantics.

MCU fw_time64_us now supplies monotonic host virtual time to firmware protobuf timestamp generation. Original protobuf time_client remains uint32 epoch seconds and is omitted when unsynchronized, rather than inventing wall-clock synchronization. Legacy diagnostic frame timestamps remain uint32 virtual microseconds. Regresor physical units are latched separately at accel and gyro register commit timestamps for audit correlation.
