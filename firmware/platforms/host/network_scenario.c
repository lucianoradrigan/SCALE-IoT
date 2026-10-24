#include <stdio.h>
#include <stdlib.h>
#include "fleet.h"
#include "energy_model.h"
static fleet_t fleet;
int main(int argc,char **argv) {
    unsigned count=argc>1?(unsigned)strtoul(argv[1],NULL,10):8;
    if(!count||count>HOST_NODES)return 2;
    fleet_init(&fleet,count,42);if(fleet_enable_network(&fleet,1)!=FW_OK)return 3;
    fleet_advance(&fleet,6000000);
    puts("run_id,seed,node_id,platform,t_virtual_us,status,wifi_associations,wifi_disconnects,mqtt_connects,mqtt_reconnects,mqtt_publishes,broker_receipts,pubacks,collisions,phy_errors,queue_full,radio_drops,features_windows,mcu_energy_j,sensor_energy_j,radio_energy_j,energy_profile,trace_overflows");
    for(unsigned i=0;i<count;i++) {
        host_node_t *n=&fleet.nodes[i];fw_energy_result_t energy;
        if(fw_energy_estimate(&fw_synthetic_energy_profile,n->services.power.state_us,n->sensor.power_state_us,n->link.state_us,&energy)!=FW_OK)return 4;
        printf("wifi-mqtt-v1,42,%u,host_mock,%llu,UNCALIBRATED_MODEL,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%.9f,%.9f,%.9f,%s,%llu\n",i+1,
            (unsigned long long)fleet.now,(unsigned long long)n->wifi.associations,(unsigned long long)n->wifi.disconnects,
            (unsigned long long)n->mqtt.connects,(unsigned long long)n->mqtt.reconnects,(unsigned long long)n->mqtt.publishes,
            (unsigned long long)n->mqtt.broker_receipts,(unsigned long long)n->mqtt.pubacks,(unsigned long long)fleet.medium.actor[i].collisions,
            (unsigned long long)fleet.medium.actor[i].phy_errors,(unsigned long long)n->queue_full,(unsigned long long)n->drops,
            (unsigned long long)n->app.emitted_windows,energy.mcu_j,energy.sensor_j,energy.radio_j,fw_synthetic_energy_profile.profile_id,
            (unsigned long long)fleet.trace_overflows);
    }
    return 0;
}
