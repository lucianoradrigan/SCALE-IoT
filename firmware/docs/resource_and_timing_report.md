# Native host resource and timing evidence

Compiler: Ubuntu GCC 15.2.0, C11 -O2. Current `sizeof(fw_app_t)=20816`, `sizeof(host_node_t)=28240`, `sizeof(fleet_t)=113000` on this ABI. The app includes its 8192-byte sample window, 80-byte feature result and 12292-byte FFT context; host nodes also contain sensor/regressor state, monitoring evidence and bounded 512-byte radio descriptors. Native ELF sections are recorded in results/native_size.txt and include test fixtures/host fleet, not just MCU code.

Current per-function GCC -fstack-usage reports are results/fw_app.su, fw_protobuf.su, config_service.su and nebulaedge_features.su. Examples: fw_app_step 304 bytes (dynamic,bounded), fw_proto_data2 272, fw_proto_config_ack 240, fw_proto_config_decode 192. These are native per-function estimates, not a complete call-chain high-water mark; libm/library calls and a different ABI can change them. Earlier app.su/features.su are historical snapshots before MCU protobuf was added.

Scenario CSVs execute six virtual seconds for 1/2/4 logical nodes, seed 42, now using default MCU protobuf. CPU counts are synthetic operation proxies, and native DSP/protobuf execution does not advance an instruction-accurate virtual CPU. I2C budget is byte-clock accounting, not elapsed blocked CPU time. Virtual radio latency is model output; wall timestamp only identifies export time. Energy is an explicitly synthetic estimate by state.

No ESP32 or RISC-V instruction/cycle performance, real gateway latency, physical power or FPGA resource measurement is claimed. FPGA deployment is outside the requested software scope.
