#ifndef NEBULA_FLEET_GATEWAY_H
#define NEBULA_FLEET_GATEWAY_H
#include "fw_protobuf.h"
#ifndef NEBULA_MAX_NODES
#define NEBULA_MAX_NODES 32u
#endif
#define FW_GATEWAY_DEPTH 4u
#define FW_GATEWAY_PAYLOAD 512u
#define FW_GATEWAY_FRAME_MAX 640u
#define FW_GATEWAY_HEADER 32u
typedef enum { FW_GATEWAY_DATA=1,FW_GATEWAY_ACK=2,FW_GATEWAY_INFER=3 } fw_gateway_channel_t;
typedef enum { FW_BRIDGE_UPLINK=1,FW_BRIDGE_PUBACK=2,FW_BRIDGE_CONFIG=3,
    FW_BRIDGE_CONFIG_RESULT=4,FW_BRIDGE_HELLO=5 } fw_bridge_type_t;
typedef struct {
    uint64_t token,capture_us,delivery_us;
    uint16_t virtual_id,length,node;
    uint8_t channel;uint8_t payload[FW_GATEWAY_PAYLOAD];
} fw_gateway_event_t;
typedef struct {
    char identity[FW_DEVICE_ID_MAX+1];
    fw_gateway_event_t queue[FW_GATEWAY_DEPTH],last;
    unsigned head,count;uint8_t registered,last_valid;
    uint64_t accepted,duplicates,full;
} fw_gateway_node_t;
typedef struct {
    fw_gateway_node_t nodes[NEBULA_MAX_NODES];
    uint32_t epoch;unsigned count,cursor,leased_node;uint8_t leased;
    uint64_t next_token,confirmed,rejected,stale_acks;
} fw_fleet_gateway_t;
typedef struct {
    uint32_t epoch;uint64_t token,virtual_us;
    uint16_t node,length;uint8_t type,flags,channel;
    char identity[FW_DEVICE_ID_MAX+1];uint8_t payload[FW_GATEWAY_PAYLOAD];
} fw_bridge_message_t;
void fw_fleet_gateway_init(fw_fleet_gateway_t *,uint32_t epoch);
fw_status_t fw_fleet_gateway_register(fw_fleet_gateway_t *,unsigned,const char *identity);
fw_status_t fw_fleet_gateway_find(const fw_fleet_gateway_t *,const char *,unsigned *node);
/* completed=1 means this exact DUP was already confirmed upstream. */
fw_status_t fw_fleet_gateway_offer(fw_fleet_gateway_t *,unsigned,uint16_t virtual_id,int dup,
    fw_gateway_channel_t,const uint8_t *,size_t,uint64_t capture_us,uint64_t now,int *completed);
fw_status_t fw_fleet_gateway_peek(fw_fleet_gateway_t *,fw_bridge_message_t *);
fw_status_t fw_fleet_gateway_confirm(fw_fleet_gateway_t *,uint32_t epoch,uint64_t token,fw_gateway_event_t *);
fw_status_t fw_gateway_identity(const uint8_t *protobuf,size_t,char out[FW_DEVICE_ID_MAX+1]);
fw_status_t fw_bridge_encode(const fw_bridge_message_t *,uint8_t *,size_t,size_t *);
fw_status_t fw_bridge_decode(fw_bridge_message_t *,const uint8_t *,size_t);
#endif
