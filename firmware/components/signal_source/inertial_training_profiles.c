#include "inertial_training_profiles.h"
static uint32_t mix(uint32_t x){x^=x>>16;x*=0x7feb352du;x^=x>>15;x*=0x846ca68bu;x^=x>>16;return x;}
const char *inertial_training_label(unsigned label) {
    static const char *names[]={"nominal","increased_vibration","elevated_noise"};return label<3?names[label]:"invalid";
}
inertial_config_t inertial_training_config(uint32_t seed,unsigned label,float *severity) {
    inertial_config_t c=inertial_synthetic_config(seed);uint32_t bits=mix(seed);
    float level=(float)(bits%1001)/1000.0f;
    float gain=.80f+.40f*(float)((bits>>10)%1001)/1000.0f;
    float noise=.75f+.50f*(float)((mix(bits)>>8)%1001)/1000.0f;
    c.rotor_hz=27.0+6.0*(double)(mix(bits+1)%1001)/1000.0;
    if(severity)*severity=label?(.45f+.55f*level):0.0f;
    for(unsigned i=0;i<6;i++) {
        float amplitude=gain*(label==1?(2.0f+1.5f*level):1.0f);
        float innovation=noise*(label==2?(i<3?(6.0f+6.0f*level):(2.0f+2.0f*level)):1.0f);
        c.amplitude[i]=(int32_t)(c.amplitude[i]*amplitude);
        c.innovation[i]=(int32_t)(c.innovation[i]*innovation);
        /* Additional independent bounded white measurement noise, in the
         * same micro physical units as each channel. Not BMI270 calibration. */
        c.white_noise[i]=(int32_t)((i<3?10000.0f:100000.0f)*noise);
    }
    return c;
}
