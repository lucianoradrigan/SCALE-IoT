#ifndef MQTT_SESSION_H
#define MQTT_SESSION_H
#include "radio_link.h"
typedef enum { MQTT_OFF,MQTT_CONNECTING,MQTT_SUBSCRIBING,MQTT_ONLINE,MQTT_RECONNECT } mqtt_state_t;
typedef struct {
    uint8_t type,qos,dup,session_present,retained;uint16_t packet_id,keepalive_s;
    char topic[128],client_id[64];const uint8_t *payload;size_t payload_len;
} mqtt_packet_t;
typedef struct {
    mqtt_state_t state;char client_id[64],config_topic[128],data_topic[128],ack_topic[128],infer_topic[128];
    fw_radio_queue_t outbox;uint16_t next_id,inflight_id,subscribe_id;
    uint8_t qos,waiting_puback,ping_pending,control_pending;
    uint64_t due_us,last_io_us,last_rx_us,ping_due_us;
    uint32_t keepalive_us,response_timeout_us,reconnect_us;
    uint64_t connects,reconnects,publishes,broker_receipts,pubacks,duplicates,timeouts,pings,queue_full,abandoned,unexpected;
} mqtt_session_t;
/* Bounded MQTT 3.1.1 packet subset; no TCP, TLS or socket dependency. */
fw_status_t mqtt_packet_decode(mqtt_packet_t *,const uint8_t *,size_t);
fw_status_t mqtt_packet_encode(uint8_t type,const char *text,uint16_t id,unsigned qos,int dup,
    const uint8_t *payload,size_t len,uint8_t *out,size_t cap,size_t *written);
fw_status_t mqtt_session_init(mqtt_session_t *,const char *,unsigned,uint64_t);
void mqtt_session_disconnect(mqtt_session_t *,uint64_t);
fw_status_t mqtt_session_publish(mqtt_session_t *,const uint8_t *,size_t,fw_payload_kind_t,uint64_t);
fw_status_t mqtt_session_receive(mqtt_session_t *,const uint8_t *,size_t,uint64_t);
#endif
