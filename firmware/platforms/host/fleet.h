#ifndef HOST_FLEET_H
#define HOST_FLEET_H
#include "sensor.h"
#include "fleet_gateway.h"
#include "sd_spi_model.h"
#include "fw_sd_spool.h"
#include "fw_communications.h"
#include "fw_control.h"
#include "acquisition.h"
#include "config_service.h"
#include "radio_link.h"
#include "fw_packets.h"
#include "virtual_medium.h"
#include "mqtt_session.h"
#define HOST_NODES NEBULA_MAX_NODES
#define HOST_QUEUE FW_RADIO_QUEUE
typedef fw_radio_frame_t frame_t;
typedef fw_radio_queue_t frame_queue_t;
typedef struct {
    fw_app_t app; sensor_t sensor;
    sd_spi_model_t sd_card;fw_sd_spi_t sd;
    uint8_t sd_enabled,sd_power_cut_on_sleep;uint32_t sd_init_errors;
    fw_sd_spool_t spool;fw_communications_t communication;
    fw_mcu_policy_t communication_policy;
    uint32_t communication_version,spool_blocked_ticks,spool_errors;
    uint64_t communication_arm_deadline;
    uint16_t spool_mqtt_id;
    uint8_t spool_enabled,communication_initialized,communication_armed;
    uint8_t spool_inflight,spool_acked;
    wifi_station_t wifi;mqtt_session_t mqtt;uint8_t network_enabled;
    fw_services_t services;
    fw_radio_activity_t link;
    frame_queue_t tx,rx,diagnostics;
    uint64_t diagnostic_frames,diagnostic_overflows;
    fw_completion_queue_t completions;
    uint64_t next_packet_id,completion_count,completion_failures,ack_due_us;
    fw_radio_completion_t last_completion;
    unsigned ack_copies;
    uint8_t config_restart_pending;uint64_t config_close_us,config_ready_us,wake_failures;
    char checkpoint_path[512];
    uint8_t checkpoint[256],checkpoint_valid,wake_restored;
    uint64_t sleep_at_us,wake_at_us,persist_writes,persist_errors;
    fw_status_t persistence_error;
    uint64_t config_sync_until_us; /* Bounded post-SUBACK retained-config grace. */
    uint32_t suspend_failures;uint64_t suspend_retry_us;
    uint64_t now,cpu_ops,bus_bytes,bus_us,nacks,timeouts;
    fw_acquisition_t acquisition;
    uint64_t delivered,drops,retries,queue_full,latency_sum,radio_tx_us,radio_idle_us;
    frame_t last_delivered,last_config_ack,last_sample,last_inference;
    uint64_t sleep_until,sleep_us; unsigned sleep_window,sent_since_sleep;
    uint32_t rng; unsigned backoff;
    fw_status_t fault;
    uint8_t pending_ack[FW_PROTOBUF_MAX];size_t pending_ack_len;unsigned ack_pending;
    uint8_t last_sensor_bytes[12],published_sensor_bytes[12];uint64_t last_sensor_id;
    inertial_signal_t published_physical;
} host_node_t;
#define HOST_TRACE_EVENTS 2048u
typedef struct {uint64_t time_us,packet_id;unsigned actor;vm_reason_t reason;char event[20];} host_radio_event_t;
typedef struct {
    host_node_t nodes[HOST_NODES]; unsigned count;
    uint64_t now,busy_until; int active;
    unsigned loss_per_mille,max_retries,ack_loss_per_mille;
    virtual_medium_t medium;
    fw_fleet_gateway_t gateway;uint8_t gateway_enabled;
    frame_queue_t downlink,concentrator;
    unsigned concentrator_manual;
    host_radio_event_t trace[HOST_TRACE_EVENTS];unsigned trace_count;uint64_t trace_overflows;
    frame_t retained[HOST_NODES];uint8_t retained_valid[HOST_NODES],retained_pending[HOST_NODES];
    uint8_t network_enabled,ap_online,broker_online;
    unsigned ap_capacity,ap_cursor;uint64_t next_beacon_us,beacon_interval_us,beacons_sent,ap_rejections;
    uint8_t ap_authenticated[HOST_NODES],ap_associated[HOST_NODES],broker_connected[HOST_NODES],broker_subscribed[HOST_NODES];
    uint32_t session_generation[HOST_NODES];uint16_t broker_last_id[HOST_NODES];
    unsigned puback_loss_per_mille;uint32_t broker_rng;
    uint64_t broker_publications,broker_duplicates,broker_puback_drops,network_queue_full;
    uint64_t next_cpu_us,next_packet_id,downlink_delivered,downlink_drops;
} fleet_t;
/* Optional private card image per node; caller owns backing lifetime. */
fw_status_t fleet_sd_attach(fleet_t *,unsigned,uint8_t *,uint32_t,int power_cut_on_sleep);
fw_status_t host_sd_prepare_sleep(host_node_t *);
fw_status_t host_sd_wake(host_node_t *);
fw_status_t fleet_sd_spool_enable(fleet_t *,unsigned,int format_reserved_image);
int host_radio_requested(const host_node_t *);
int host_spool_can_capture(host_node_t *);
void host_store_forward_tick(fleet_t *,unsigned);
void host_store_forward_ack(host_node_t *,uint16_t packet_id);
fw_status_t fleet_gateway_enable(fleet_t *,uint32_t epoch);
fw_status_t fleet_gateway_confirm(fleet_t *,uint32_t epoch,uint64_t token);
fw_status_t fleet_gateway_config(fleet_t *,const fw_bridge_message_t *);
void fleet_record_event(fleet_t *,unsigned,uint64_t,const char *,vm_reason_t);
fw_status_t fleet_enable_network(fleet_t *,unsigned);
fw_status_t fleet_set_link(fleet_t *,unsigned,const wifi_link_profile_t *);
fw_status_t fleet_set_hidden(fleet_t *,unsigned,unsigned,int);
void fleet_network_tick(fleet_t *);
fw_status_t fleet_network_receive(fleet_t *,unsigned,frame_t *,uint64_t);
fw_status_t fleet_network_config(fleet_t *,unsigned,const uint8_t *,size_t,int);
void host_bind(host_node_t *n);
void fleet_init(fleet_t *f,unsigned count,uint32_t seed);
void fleet_init_legacy(fleet_t *f,unsigned count,uint32_t seed);
void fleet_advance(fleet_t *f,uint64_t until);
fw_status_t gateway_config(fleet_t *f,unsigned node,const fw_control_cmd_t *cmd);
fw_status_t radio_pop(frame_queue_t *q,frame_t *out);
fw_status_t radio_push(frame_queue_t *q,const uint8_t *p,size_t n,uint64_t now);
fw_status_t gateway_node_config(fleet_t *fleet,unsigned node,const fw_node_command_t *cmd);
fw_status_t gateway_protobuf_config(fleet_t *fleet,unsigned node,const uint8_t *bytes,size_t len,int retained);
void host_tick(host_node_t *n);
fw_status_t fleet_trace_csv(const fleet_t *,const char *);
fw_status_t gateway_enqueue(fleet_t *,unsigned,const uint8_t *,size_t,fw_payload_kind_t,int);
fw_status_t fleet_checkpoint_path(fleet_t *,unsigned,const char *);
fw_status_t fleet_resume_file(fleet_t *,unsigned,const char *);
void fleet_init_at(fleet_t *,unsigned,uint32_t,uint64_t);
fw_status_t host_checkpoint_save(host_node_t *);
fw_status_t host_checkpoint_load(host_node_t *,const char *);
#endif
