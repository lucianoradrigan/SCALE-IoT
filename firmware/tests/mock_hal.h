#ifndef MOCK_HAL_H
#define MOCK_HAL_H
#include <stdint.h>
#include <stddef.h>
extern uint32_t mock_read_count, mock_fail_data_on_read, mock_no_data_once;
extern uint32_t mock_packet_count, mock_sample_packets, mock_features_packets;
extern uint32_t mock_infer_packets;
extern uint8_t mock_chip_id, mock_initialization_success;
extern uint8_t mock_last_packet[128];
extern size_t mock_last_packet_len;
void mock_reset(void);
void mock_next_sample(int16_t ax, int16_t ay, int16_t az, int16_t gx, int16_t gy, int16_t gz);
extern uint8_t mock_sensor_regs[256];
extern int32_t mock_fail_config_at_reg;
extern uint32_t mock_config_writes;
#endif
