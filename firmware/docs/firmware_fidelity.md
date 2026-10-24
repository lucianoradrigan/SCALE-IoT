# Firmware fidelity

Current stage-by-stage comparison: [esp32_firmware_parity_matrix.md](esp32_firmware_parity_matrix.md). Current radio/power specs and limitations: [radio_sleep_profiles.md](radio_sleep_profiles.md).

The deliverable is portable reduced C firmware and an executable host environment. Original DSP arithmetic, sensor range conversion and original protobuf interoperability are tested. Independent sensor ODR, MCU acquisition and publication remain distinct. Synthetic physical signals are not fitted measurements; I2C remains transactional.

Stages 10–11 now use a shared bidirectional medium and fast/source-derived power timing profiles. Optional CRC checkpoint files survive host process exit. Original MQTT constants are reproduced as gates, with explicit differences in task ordering, MAC/application backpressure and absence of real broker/session behavior. Host energy and CPU proxies are uncalibrated. FPGA deployment and synthesis are outside the current request.

The opt-in [virtual station/MQTT profile](virtual_wifi_mqtt.md) adds association/beacons/hidden stations, per-node links and packet/session behavior tested at 1–32 nodes. External TCP/TLS/broker and physical Wi-Fi remain separate.
