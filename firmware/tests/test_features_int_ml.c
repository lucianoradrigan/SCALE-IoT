#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "fleet.h"
#include "inertial_training_profiles.h"
#include "ml_backend.h"
#include "trained_model.h"
/* Model-level regression of the integer node DSP: the actual int8 TFLM model
 * must give the same class, and severity/probabilities within one output LSB
 * (1/256), whether it is fed the double reference features or the integer
 * ones. 200 recordings x 3 labels x 2 windows from the training generator;
 * recordings 48..199 were never in dataset.csv. */
#define N FEATURES_WINDOW_SIZE
static features_context_t ref_ctx;
static features_raw_context_t raw_ctx;
static int16_t raw[N];
static float x[N];
static fleet_t fleet;
static ml_context_t ml;

int main(void) {
    setbuf(stdout,NULL);
    assert(ml_context_load(&ml,nebula_model_data,nebula_model_size,&nebula_model_spec)==ML_READY);
    const unsigned n_classes=nebula_model_spec.n_classes;
    unsigned windows=0,correct_ref=0,correct_int=0;
    double sev_max=0,prob_max=0;
    for(unsigned rec=0;rec<200;rec++)for(unsigned label=0;label<3;label++){
        uint32_t seed=1009u+7919u*rec;float severity;
        inertial_config_t physical=inertial_training_config(seed,label,&severity);
        fleet_init(&fleet,1,seed);host_node_t *node=&fleet.nodes[0];host_bind(node);
        assert(sensor_set_regressor(&node->sensor,&physical)==FW_OK);
        bmi270_settings_t settings={16000,4000,8,500,4};
        assert(bmi270_min_reconfigure(&node->app.imu,&settings)==FW_OK);
        node->now=50000;sensor_advance(&node->sensor,node->now);
        float rpm=(float)(physical.rotor_hz*60),s=bmi270_min_acc_ms2_per_lsb(&node->app.imu);
        for(unsigned w=0;w<2;w++){
            for(unsigned k=0;k<N;k++){
                node->now+=625;sensor_advance(&node->sensor,node->now);bmi270_sample_t sample;
                assert(bmi270_min_read(&node->app.imu,&sample)==FW_OK);
                x[k]=sample.acc_ms2[0];raw[k]=sample.acc_raw[0];
            }
            float ref[FEATURES_COUNT],got[FEATURES_COUNT],p_ref[ML_MAX_CLASSES];
            assert(features_extract_ctx(&ref_ctx,x,N,1600,rpm,ref)==0);
            assert(features_extract_raw(&raw_ctx,raw,N,s,1600,rpm,got)==0);
            assert(ml_context_invoke(&ml,ref,1600,rpm)==ML_READY);
            uint8_t class_ref=ml.last_class;float sev_ref=ml.last_severity;
            memcpy(p_ref,ml.last_probabilities,sizeof p_ref);
            assert(ml_context_invoke(&ml,got,1600,rpm)==ML_READY);
            if(ml.last_class!=class_ref)
                printf("FAIL rec %u label %u window %u: class %u vs %u\n",rec,label,w,ml.last_class,class_ref);
            assert(ml.last_class==class_ref);
            sev_max=fmax(sev_max,fabs(ml.last_severity-sev_ref));
            for(unsigned c=0;c<n_classes;c++)prob_max=fmax(prob_max,fabs(ml.last_probabilities[c]-p_ref[c]));
            correct_ref+=class_ref==label;correct_int+=ml.last_class==label;windows++;
        }
    }
    assert(sev_max<=1.0/256+1e-6&&prob_max<=1.0/256+1e-6&&correct_int==correct_ref);
    printf("PASS integer DSP through actual TFLM: %u windows, class identical %u/%u, severity max diff %.6g, "
           "probability max diff %.6g, accuracy %.2f%% (reference %.2f%%)\n",windows,windows,windows,
           sev_max,prob_max,100.0*correct_int/windows,100.0*correct_ref/windows);
    return 0;
}
