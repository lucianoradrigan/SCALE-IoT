#ifndef NEBULA_MCU_CONTROLLER_H
#define NEBULA_MCU_CONTROLLER_H
#include "fw_app.h"
#include "power_policy.h"
#include "config_service.h"
/* Run before acquisition and again after each application step. Platform code
 * owns queue drain, sleep notice, sensor suspend, persistence and wake restore.
 * A completed cycle means queue admission, NOT MAC ACK or MQTT PUBACK. */
/* Configuration entry point shared by local callers and the versioned
 * Config.mcu_policy protobuf extension. Duplicate snapshots are idempotent. */
fw_status_t fw_mcu_configure(fw_app_t *,fw_services_t *,fw_acquisition_t *,
    const fw_node_command_t *,const fw_mcu_policy_t *,uint64_t now_us);
fw_status_t fw_mcu_policy_validate(const fw_config_t *config);
fw_status_t fw_mcu_step(fw_app_t *,fw_power_t *,uint64_t now_us);
fw_status_t fw_mcu_tick(fw_app_t *,fw_power_t *,fw_acquisition_t *,
    uint64_t now_us,uint64_t sample_id,uint64_t commit_us);
void fw_mcu_publication(fw_app_t *app, int raw);
void fw_mcu_controller_poll(fw_app_t *app, fw_power_t *power, uint64_t now_us);
#endif
