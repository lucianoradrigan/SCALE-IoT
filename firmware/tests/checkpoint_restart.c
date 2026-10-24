#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fleet.h"
static fleet_t fleet;
int main(int argc,char **argv) {
    if(argc!=3)return 2;
    if(!strcmp(argv[1],"save")) {
        fleet_init(&fleet,1,42);host_node_t *n=&fleet.nodes[0];
        fw_node_command_t c={0};c.sensor=(fw_control_cmd_t){7,4000,4000,2,125,4,1,1,1800000,10};
        c.sleep_time_s=1;c.sleep_window_size=1;c.time_client=1700000000;
        host_bind(n);assert(fw_config_service_apply(&n->services,&n->app,&n->acquisition,&c,0)==FW_OK);
        assert(fleet_checkpoint_path(&fleet,0,argv[2])==FW_OK);fleet_advance(&fleet,30000);
        assert(n->services.power.state==FW_POWER_SLEEP&&n->persist_writes==1);
        puts("PASS process A: atomic checkpoint saved during sensor-suspended sleep");return 0;
    }
    if(!strcmp(argv[1],"resume")) {
        fleet_init_at(&fleet,1,42,500000);host_node_t *n=&fleet.nodes[0];
        assert(fleet_resume_file(&fleet,0,argv[2])==FW_OK);
        assert(n->services.power.state==FW_POWER_SLEEP&&!n->app.imu.configured);
        fleet_advance(&fleet,n->wake_at_us+1250);
        assert(n->services.power.state==FW_POWER_ACTIVE&&n->services.power.wakes==1);
        assert(n->app.cfg.config_version==7&&n->app.cfg.acc_range_g==2&&n->app.cfg.gyr_range_dps==125);
        assert(n->sensor.regs[0x41]==0&&n->sensor.regs[0x43]==4&&n->sensor.regs[0x7d]==6);
        assert(fw_clock_epoch(&n->services.clock,n->now)==1700000001);
        assert(!n->app.window_fill&&!n->tx.count);
        puts("PASS process B: configuration/clock restored; actual I2C reinitialization; fresh DSP/radio queues");return 0;
    }
    return 2;
}
