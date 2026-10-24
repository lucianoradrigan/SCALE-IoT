#include <stdio.h>
#include <stdlib.h>
#include "fleet.h"
#include "inertial_training_profiles.h"
static fleet_t fleet;
static float window[FEATURES_WINDOW_SIZE],features[FEATURES_COUNT];
static features_context_t dsp;
int main(int argc,char **argv) {
    unsigned recordings=argc>1?(unsigned)strtoul(argv[1],NULL,10):48;
    unsigned windows=argc>2?(unsigned)strtoul(argv[2],NULL,10):4;
    if(recordings<10||recordings>1000||windows<1||windows>64)return 2;
    printf("recording,seed,label,severity,window,rpm");for(unsigned i=0;i<20;i++)printf(",f%u",i);puts("");
    for(unsigned r=0;r<recordings;r++)for(unsigned label=0;label<3;label++) {
        /* Same nuisance seed across labels; all labels from one seed stay in
         * the same split. Consecutive windows never cross train/test. */
        uint32_t seed=1009u+7919u*r;float severity;
        inertial_config_t physical=inertial_training_config(seed,label,&severity);
        fleet_init(&fleet,1,seed);host_node_t *n=&fleet.nodes[0];host_bind(n);
        if(sensor_set_regressor(&n->sensor,&physical)!=FW_OK)return 3;
        bmi270_settings_t settings={16000,4000,8,500,4};
        if(bmi270_min_reconfigure(&n->app.imu,&settings)!=FW_OK)return 4;
        /* Warm up AR state and both sensor groups before recording. */
        n->now=50000;sensor_advance(&n->sensor,n->now);
        for(unsigned w=0;w<windows;w++) {
            for(unsigned k=0;k<2048;k++) {
                n->now+=625;sensor_advance(&n->sensor,n->now);bmi270_sample_t sample;
                if(bmi270_min_read(&n->app.imu,&sample)!=FW_OK)return 5;
                window[k]=sample.acc_ms2[0];
            }
            if(features_extract_ctx(&dsp,window,2048,1600,(float)(physical.rotor_hz*60),features))return 6;
            printf("%u,%u,%u,%.9g,%u,%.9g",r,seed,label,severity,w,physical.rotor_hz*60);
            for(unsigned k=0;k<20;k++)printf(",%.9g",features[k]);
            puts("");
        }
    }
    return ferror(stdout)?7:0;
}
