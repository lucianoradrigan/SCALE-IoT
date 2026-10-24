#ifndef FW_PACKETS_H
#define FW_PACKETS_H
#include <stddef.h>
#include <stdint.h>
#include "fw_hal.h"
/* Little-endian, no compiler padding or ABI dependencies. NOT protobuf/MQTT. */
#define FW_PACKET_V1 1u
#define FW_FRAME_MAX 128u
#define FW_TYPE_SAMPLE 1u
#define FW_TYPE_FEATURES 2u
#define FW_TYPE_INFER 3u
/* Wire: 0:A5, 1:version, 2:type, 3:flags, 4..5 node_id LE,
 * 6..9 seq LE, 10..13 virtual_time_us LE, 14..15 length LE,
 * 16.. payload, trailing 2 bytes CRC16-CCITT-FALSE LE. */
fw_status_t fw_packet_encode(uint8_t type,uint16_t node_id,uint32_t seq,
    uint32_t time_us,const uint8_t *payload,uint16_t payload_len,
    uint8_t *bytes,size_t capacity,size_t *length);
fw_status_t fw_packet_emit(uint8_t type, uint16_t node_id,
                            uint32_t seq, uint32_t time_us,
                            const uint8_t *payload, uint16_t payload_len);
uint16_t fw_crc16(const uint8_t *data, size_t len);
#endif
