#ifndef FW_RADIO_LINK_H
#define FW_RADIO_LINK_H
#include "fw_packets.h"
#define FW_RADIO_QUEUE 4u
#define FW_RADIO_MTU 512u
typedef enum {
    FW_PAYLOAD_INTERNAL,FW_PAYLOAD_DATA2_PROTOBUF,FW_PAYLOAD_ACK_PROTOBUF,FW_PAYLOAD_CONFIG_PROTOBUF,FW_PAYLOAD_WIFI,FW_PAYLOAD_MQTT,FW_PAYLOAD_INFER_PROTOBUF
} fw_payload_kind_t;
typedef struct {
    uint8_t data[FW_RADIO_MTU];size_t len;uint64_t created;unsigned tries;
    fw_payload_kind_t kind;uint8_t retained;
    uint64_t packet_id,deadline_us,delivered_us;
    uint16_t destination;uint8_t delivered_once,no_ack;
    uint32_t session_generation;
    uint32_t config_version;uint16_t acc_range_g,gyr_range_dps;
} fw_radio_frame_t;
typedef struct {
    fw_radio_frame_t frames[FW_RADIO_QUEUE];unsigned head,count;
} fw_radio_queue_t;
fw_status_t radio_push(fw_radio_queue_t *queue,const uint8_t *bytes,size_t len,uint64_t now);
fw_status_t radio_pop(fw_radio_queue_t *queue,fw_radio_frame_t *out);
typedef enum {
    FW_RADIO_IDLE,FW_RADIO_CCA,FW_RADIO_BACKOFF,FW_RADIO_TX,
    FW_RADIO_WAIT_ACK,FW_RADIO_RX,FW_RADIO_SLEEP,FW_RADIO_WAKE,FW_RADIO_DISCONNECTED,
    FW_RADIO_STATES
} fw_radio_state_t;
typedef struct {
    uint64_t packet_id,completed_us;fw_status_t status;uint8_t delivered;unsigned attempts;
} fw_radio_completion_t;
#define FW_COMPLETION_QUEUE 16u
typedef struct {
    fw_radio_completion_t frames[FW_COMPLETION_QUEUE];unsigned head,count;uint64_t overflows;
} fw_completion_queue_t;
void fw_radio_complete(fw_completion_queue_t *q,const fw_radio_completion_t *completion);
fw_status_t fw_radio_completion_pop(fw_completion_queue_t *q,fw_radio_completion_t *out);
typedef struct {
    fw_radio_state_t state;
    uint64_t last_us,due_us,state_us[FW_RADIO_STATES];
    uint64_t attempts,acknowledged,terminal_failures,rx_commands;
} fw_radio_activity_t;
void fw_radio_state(fw_radio_activity_t *radio,fw_radio_state_t state,uint64_t now);
#endif
