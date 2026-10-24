#ifndef FW_CONFIG_SERVICE_H
#define FW_CONFIG_SERVICE_H
#include "fw_control.h"
#include "acquisition.h"
#include "power_policy.h"
#include "device_clock.h"
/* Node-local settings omitted from the reduced v0.2 mailbox. */
typedef struct {
    fw_control_cmd_t sensor;
    uint32_t acquisition_period_us; /* zero derives from accelerometer ODR */
    uint32_t sleep_time_s,sleep_window_size,time_client;
    uint8_t retained;
} fw_node_command_t;
typedef struct {
    fw_clock_t clock;
    fw_power_t power;
    fw_node_command_t saved;
    uint32_t accepted,duplicates,rejected,sensor_recoveries;
    uint32_t saved_crc;
    uint64_t recovery_due_us;
    uint8_t saved_valid;
} fw_services_t;
#define FW_NODE_COMMAND_SIZE 66u
fw_status_t fw_node_command_encode(const fw_node_command_t *cmd,uint8_t out[FW_NODE_COMMAND_SIZE]);
fw_status_t fw_node_command_decode(fw_node_command_t *cmd,const uint8_t *bytes,size_t len);
fw_status_t fw_config_service_apply(fw_services_t *svc,fw_app_t *app,
    fw_acquisition_t *acq,const fw_node_command_t *cmd,uint64_t now);
fw_status_t fw_sensor_recover(fw_services_t *svc,fw_app_t *app,uint64_t now);
fw_status_t fw_config_restore(fw_services_t *svc,fw_app_t *app,fw_acquisition_t *acq,uint64_t now);
/* Original protobuf Config enters the MCU directly. ConfigAck is produced
 * here in C; retained is transport metadata, not a field invented in Config. */
fw_status_t fw_config_service_protobuf(fw_services_t *svc,fw_app_t *app,fw_acquisition_t *acq,
    const uint8_t *data,size_t len,int retained,uint64_t now,
    uint8_t *ack,size_t cap,size_t *ack_len);
#endif
