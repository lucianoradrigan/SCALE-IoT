#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fleet.h"
#include "energy_model.h"
static fleet_t f;
int main(void) {
    puts("operation,node_id,virtual_us,mcu_sleep_us,bmi_suspend_us,bmi_configuration_us,radio_sleep_us,reads,mcu_energy_j,sensor_energy_j,radio_energy_j,total_energy_j,energy_profile,calibrated");
    for(unsigned duty=0;duty<2;duty++) {
        fleet_init(&f,4,457);assert(fleet_enable_network(&f,1)==FW_OK);
        for(unsigned i=0;i<4;i++) {
            f.nodes[i].app.cfg.stream_samples=0;
            fw_proto_config_t c={0};snprintf(c.id_device,sizeof c.id_device,"virtual-%u",i+1);
            c.config_version=1;c.acc_sampling=1600;c.gyro_sensibility=500;c.send_interval_s=1;
            c.has_policy=1;c.policy_version=1;c.policy.telemetry=FW_TELEMETRY_RAW;
            c.policy.operation=duty?FW_RUN_DUTY_CYCLED:FW_RUN_CONTINUOUS;
            c.policy.sleep_time_s=duty?2:0;c.policy.cycles_per_wake=1;c.policy.max_awake_ms=5000;
            uint8_t bytes[FW_PROTOBUF_MAX];size_t len=0;
            assert(fw_proto_config_encode(&c,bytes,sizeof bytes,&len)==FW_OK);
            assert(gateway_protobuf_config(&f,i,bytes,len,1)==FW_OK);
        }
        fleet_advance(&f,6000000);
        for(unsigned i=0;i<4;i++) {
            host_node_t *n=&f.nodes[i];fw_energy_result_t e;
            assert(n->app.cfg.config_version==1);
            assert(fw_energy_estimate(&fw_datasheet_sleep_energy_profile,n->services.power.state_us,n->sensor.power_state_us,n->link.state_us,&e)==FW_OK);
            printf("%s,%u,%llu,%llu,%llu,%llu,%llu,%llu,%.12g,%.12g,%.12g,%.12g,%s,%u\n",
                duty?"duty":"continuous",i+1,(unsigned long long)f.now,
                (unsigned long long)n->services.power.state_us[FW_POWER_SLEEP],
                (unsigned long long)n->sensor.power_state_us[BMI270_SENSOR_SUSPEND],
                (unsigned long long)n->sensor.power_state_us[BMI270_SENSOR_CONFIGURATION],
                (unsigned long long)n->link.state_us[FW_RADIO_SLEEP],(unsigned long long)n->sensor.reads,
                e.mcu_j,e.sensor_j,e.radio_j,e.total_j,fw_datasheet_sleep_energy_profile.profile_id,
                fw_datasheet_sleep_energy_profile.calibrated);
        }
    }
    return 0;
}
