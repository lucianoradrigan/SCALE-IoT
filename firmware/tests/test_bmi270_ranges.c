#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "fleet.h"
#include "bmi270_profile.h"
static fleet_t f;
static int16_t expected_raw(int32_t input,double lsb) {
    double raw=trunc((double)input/1000000.0*lsb);
    if(raw>32767)raw=32767;
    if(raw< -32768)raw= -32768;
    return (int16_t)raw;
}
int main(int argc,char **argv) {
    int csv=argc==2&&!strcmp(argv[1],"--csv");
    const uint16_t acc[]={2,4,8,16},gyr[]={125,250,500,1000,2000};
    const double as[]={16384,8192,4096,2048},gs[]={262.144,131.072,65.536,32.768,16.384};
    const unsigned gc[]={4,3,2,1,0};
    unsigned cases=0;
    if(csv)puts("acc_range_g,gyr_range_dps,acc_lsb_per_g,gyr_lsb_per_dps,acc_reg,gyr_reg,physical_cases,status");
    for(unsigned ai=0;ai<4;ai++)for(unsigned gi=0;gi<5;gi++) {
        const bmi270_range_profile_t *ap=bmi270_acc_profile(acc[ai]),*gp=bmi270_gyr_profile(gyr[gi]);
        assert(ap&&gp&&ap->register_code==ai&&gp->register_code==gc[gi]);
        assert(fabs(bmi270_sensitivity_lsb(ap)-as[ai])<1e-9);
        assert(fabs(bmi270_sensitivity_lsb(gp)-gs[gi])<1e-9);
        /* Include +/-1g and +/-100 dps (the same physical signal at all ranges),
         * zero, half-scale, full-scale and one-micro-unit over full-scale. */
        int32_t ax[]={0,1000000,-1000000,(int32_t)acc[ai]*500000,
            -(int32_t)acc[ai]*500000,(int32_t)acc[ai]*1000000,
            -(int32_t)acc[ai]*1000000,(int32_t)acc[ai]*1000000+1,
            -(int32_t)acc[ai]*1000000-1};
        int32_t gx[]={0,100000000,-100000000,(int32_t)gyr[gi]*500000,
            -(int32_t)gyr[gi]*500000,(int32_t)gyr[gi]*1000000,
            -(int32_t)gyr[gi]*1000000,(int32_t)gyr[gi]*1000000+1,
            -(int32_t)gyr[gi]*1000000-1};
        for(unsigned t=0;t<9;t++) {
            fleet_init(&f,1,123);host_node_t *n=&f.nodes[0];host_bind(n);
            bmi270_settings_t settings={4000,4000,acc[ai],gyr[gi],4};
            assert(bmi270_min_reconfigure(&n->app.imu,&settings)==FW_OK);
            assert(n->sensor.regs[0x41]==ai&&n->sensor.regs[0x43]==gc[gi]);
            inertial_config_t cfg=inertial_synthetic_config(123);cfg.profile=INERTIAL_AR1;
            for(unsigned k=0;k<6;k++){cfg.innovation[k]=0;cfg.amplitude[k]=0;}
            for(unsigned k=0;k<3;k++){cfg.bias[k]=ax[t];cfg.bias[k+3]=gx[t];}
            assert(sensor_set_regressor(&n->sensor,&cfg)==FW_OK);
            sensor_advance(&n->sensor,2500);n->now=2500;
            inertial_regressor_t before=n->sensor.physical;
            bmi270_sample_t sample;assert(bmi270_min_read(&n->app.imu,&sample)==FW_OK);
            assert(memcmp(&before,&n->sensor.physical,sizeof before)==0);
            int16_t ea=expected_raw(ax[t],as[ai]),eg=expected_raw(gx[t],gs[gi]);
            for(unsigned k=0;k<3;k++) {
                assert(sample.acc_raw[k]==ea&&sample.gyr_raw[k]==eg);
                assert(n->last_sensor_bytes[k*2]==(uint8_t)(uint16_t)ea);
                assert(n->last_sensor_bytes[k*2+1]==(uint8_t)((uint16_t)ea>>8));
                assert(n->last_sensor_bytes[6+k*2]==(uint8_t)(uint16_t)eg);
                assert(n->last_sensor_bytes[7+k*2]==(uint8_t)((uint16_t)eg>>8));
                assert(fabs(sample.acc_ms2[k]-ea/as[ai]*9.80665)<0.00005);
                assert(fabs(sample.gyr_rads[k]-eg/gs[gi]*0.017453292519943295)<0.00001);
            }
            if(t==5||t==7)assert(sample.acc_raw[0]==32767&&sample.gyr_raw[0]==32767);
            if(t==6||t==8)assert(sample.acc_raw[0]==-32768&&sample.gyr_raw[0]==-32768);
            cases++;
        }
        if(csv)printf("%u,%u,%.0f,%.3f,%u,%u,9,PASS\n",acc[ai],gyr[gi],as[ai],gs[gi],ai,gc[gi]);
    }
    assert(!bmi270_acc_profile(3)&&!bmi270_gyr_profile(150));
    uint8_t invalid=7;uint8_t original=f.nodes[0].sensor.regs[0x43];
    assert(sensor_write(&f.nodes[0].sensor,0x43,&invalid,1)==FW_E_ARG);
    assert(f.nodes[0].sensor.regs[0x43]==original);
    if(!csv)printf("PASS BMI270 nominal sensitivity/range sweep: 20 combinations, %u physical cases, 6 axes; binary I2C and MCU conversion\n",cases);
    return 0;
}
