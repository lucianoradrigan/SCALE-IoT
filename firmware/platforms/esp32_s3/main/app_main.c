#include <inttypes.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "trained_model.h"
#include "virtual_hal.h"
#include "mcu_controller.h"
static ml_context_t model;
static fw_app_t app;
void app_main(void) {
    const char *tag="nebula-infer";
    ml_status_t loaded=ml_context_load(&model,nebula_model_data,nebula_model_size,&nebula_model_spec);
    if(loaded!=ML_READY){ESP_LOGE(tag,"Model load failed: %d",loaded);return;}
    ESP_LOGI(tag,"Model in flash: %u bytes; TFLM arena used: %u bytes",(unsigned)nebula_model_size,(unsigned)model.arena_used);
    for(unsigned label=0;label<3;label++) {
        float synthetic_severity;inertial_config_t physical=inertial_training_config(1009+7919*(70+label),label,&synthetic_severity);
        esp32_virtual_reset(&physical);
        fw_config_t cfg={0};cfg.node_id=1;cfg.acc_range_g=8;cfg.gyr_range_dps=500;
        cfg.acc_odr_x10=16000;cfg.gyr_odr_x10=4000;cfg.acc_avg=4;cfg.rpm=(float)(physical.rotor_hz*60);
        cfg.policy.telemetry=FW_TELEMETRY_INFERENCE;
        cfg.policy.operation=FW_RUN_CONTINUOUS;
        fw_power_t power={0};
        cfg.features_mode=1;cfg.infer_with_context=ml_firmware_infer;cfg.infer_context=&model;cfg.model_version=1;
        (void)snprintf(cfg.device_id,sizeof cfg.device_id,"esp32-virtual-1");
        if(fw_app_init(&app,&cfg)!=FW_OK){ESP_LOGE(tag,"Sensor/firmware initialization failed");return;}
        uint32_t seen=0;
        /* Virtual sensor time is independent of wall time and FreeRTOS ticks.
         * This is an on-device functional fixture, not a real-time ODR claim. */
        for(uint64_t now=625;now<=2600000;now+=625) {
            esp32_virtual_advance(now);(void)fw_mcu_step(&app,&power,now);
            if(app.inference_count!=seen) {
                seen=app.inference_count;
                ESP_LOGI(tag,"fixture=%s predicted=%u severity=%.6f p=[%.6f,%.6f,%.6f] window=%"PRIu32" infer_callback_cycles=%"PRIu32,
                    inertial_training_label(label),app.last_fault_class,app.last_severity,
                    app.last_probabilities[0],app.last_probabilities[1],app.last_probabilities[2],seen,app.last_inference_cycles);
            }
            if((now/625)%64==0)vTaskDelay(1);
        }
        if(app.inference_failures||seen<2)ESP_LOGE(tag,"Inference fixture failed");
    }
    ml_context_unload(&model);
    ESP_LOGI(tag,"Synthetic virtual-sensor fixture complete; no physical diagnostic claim");
}
