#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "fleet.h"
#include "energy_model.h"
static fleet_t f;
int main(int argc,char **argv) {
    unsigned count=argc>1?(unsigned)strtoul(argv[1],NULL,10):2;
    if(count<1||count>4)return 2;
    fleet_init(&f,count,42);f.loss_per_mille=argc>2?(unsigned)strtoul(argv[2],NULL,10):0;
    if(f.loss_per_mille>1000)return 2;
    fleet_advance(&f,6000000);
    const char *scenario=f.loss_per_mille?"S05_channel_loss":count>1?"S04_network_contention":"S01_single_ideal";
    puts("run_id,git_commit,seed,node_id,scenario,platform,clock_hz,model_version,config_version,event,sample_id,packet_id,t_virtual_us,t_wall_ns,cpu_cycles,status,delivered,retries,drops,overwritten,queue_full,bus_bytes,bus_budget_us,latency_mean_us,energy_j,mcu_energy_j,sensor_energy_j,radio_energy_j,energy_profile,signal_origin,training_dataset");
    struct timespec wall;timespec_get(&wall,TIME_UTC);
    for(unsigned i=0;i<count;i++) {
        host_node_t *n=&f.nodes[i];
        fw_energy_result_t energy;
        if(fw_energy_estimate(&fw_synthetic_energy_profile,n->services.power.state_us,
            n->sensor.power_state_us,n->link.state_us,&energy)!=FW_OK)return 3;
        printf("p0,unversioned,42,%u,%s,host_mock,0,0,%u,end,%llu,%llu,%llu,%llu,%llu,UNCALIBRATED_ESTIMATE,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%.3f,%.9f,%.9f,%.9f,%.9f,%s,%s,NONE\n",
            i+1,scenario,n->app.cfg.config_version,(unsigned long long)n->sensor.acc_id,
            (unsigned long long)n->delivered,(unsigned long long)f.now,
            (unsigned long long)wall.tv_sec*1000000000ull+(unsigned long long)wall.tv_nsec,
            (unsigned long long)n->cpu_ops,(unsigned long long)n->delivered,
            (unsigned long long)n->retries,(unsigned long long)n->drops,
            (unsigned long long)n->sensor.overwritten,(unsigned long long)n->queue_full,
            (unsigned long long)n->bus_bytes,(unsigned long long)n->bus_us,
            n->delivered?(double)n->latency_sum/n->delivered:0.0,energy.total_j,energy.mcu_j,energy.sensor_j,energy.radio_j,fw_synthetic_energy_profile.profile_id,inertial_profile_origin(n->sensor.physical.config.profile));
    }
    return 0;
}
