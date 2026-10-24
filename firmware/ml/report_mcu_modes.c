/* Reproducible host estimates with real sensor/DSP/TFLM processing.
 * Native execution time is not mapped to ESP32 cycles or measured power. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fleet.h"
#include "trained_model.h"
#include "inertial_training_profiles.h"
#include "energy_model.h"
static fleet_t fleet;
static ml_context_t context;
int main(void) {
    puts("telemetry,operation,virtual_us,reads,model_invocations,broker_receipts,mqtt_pubacks,mcu_active_us,mcu_drain_us,mcu_sleep_us,mcu_wake_us,mcu_settle_us,mcu_fault_us,sensor_suspend_us,sensor_both_us,radio_sleep_us,mcu_j,sensor_j,radio_j,total_j,average_power_mw,arena_used_bytes,profile,calibrated");
    for(unsigned mode=1;mode<=3;mode++)for(unsigned duty=0;duty<2;duty++) {
        memset(&context,0,sizeof context);
        assert(ml_context_load(&context,nebula_model_data,nebula_model_size,&nebula_model_spec)==ML_READY);
        fleet_init(&fleet,1,655);host_node_t *n=&fleet.nodes[0];host_bind(n);
        float severity;inertial_config_t physical=inertial_training_config(1009+7919*80,0,&severity);
        assert(sensor_set_regressor(&n->sensor,&physical)==FW_OK);
        n->app.cfg.stream_samples=0;n->app.cfg.rpm=(float)(physical.rotor_hz*60);
        n->app.cfg.infer_with_context=ml_firmware_infer;n->app.cfg.infer_context=&context;n->app.cfg.model_version=1;
        assert(fleet_enable_network(&fleet,1)==FW_OK);
        fw_proto_config_t config={0};strcpy(config.id_device,"virtual-1");
        config.config_version=1;config.acc_sampling=1600;config.gyro_sensibility=500;config.send_interval_s=1;
        config.model_version=mode==1?0:1;config.infer_source=mode==1?0:2;
        config.has_policy=1;config.policy_version=1;config.policy.telemetry=(fw_telemetry_t)mode;
        config.policy.operation=duty?FW_RUN_DUTY_CYCLED:FW_RUN_CONTINUOUS;
        config.policy.cycles_per_wake=1;config.policy.sleep_time_s=duty?5:0;
        config.policy.max_awake_ms=5000;config.policy.inference_every_windows=1;
        uint8_t bytes[FW_PROTOBUF_MAX];size_t length=0;
        assert(fw_proto_config_encode(&config,bytes,sizeof bytes,&length)==FW_OK);
        assert(gateway_protobuf_config(&fleet,0,bytes,length,1)==FW_OK);
        fleet_advance(&fleet,12000000);
        assert(n->app.cfg.config_version==1&&context.failures==0);
        fw_energy_result_t energy;
        assert(fw_energy_estimate(&fw_datasheet_sleep_energy_profile,n->services.power.state_us,
            n->sensor.power_state_us,n->link.state_us,&energy)==FW_OK);
        printf("%s,%s,%llu,%llu,%llu,%llu,%llu",
            mode==1?"raw":mode==2?"inference":"both",duty?"duty":"continuous",
            (unsigned long long)fleet.now,(unsigned long long)n->sensor.reads,
            (unsigned long long)context.invocations,(unsigned long long)n->mqtt.broker_receipts,
            (unsigned long long)n->mqtt.pubacks);
        for(unsigned i=0;i<FW_POWER_STATES;i++)printf(",%llu",(unsigned long long)n->services.power.state_us[i]);
        printf(",%llu,%llu,%llu,%.12g,%.12g,%.12g,%.12g,%.9g,%zu,%s,%u\n",
            (unsigned long long)n->sensor.power_state_us[BMI270_SENSOR_SUSPEND],
            (unsigned long long)n->sensor.power_state_us[3],(unsigned long long)n->link.state_us[FW_RADIO_SLEEP],
            energy.mcu_j,energy.sensor_j,energy.radio_j,energy.total_j,
            energy.total_j/(fleet.now/1e6)*1000,context.arena_used,
            fw_datasheet_sleep_energy_profile.profile_id,fw_datasheet_sleep_energy_profile.calibrated);
        ml_context_unload(&context);
    }
    return 0;
}
