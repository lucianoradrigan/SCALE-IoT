#include <limits.h>
#include <stddef.h>
#include "bmi270_profile.h"
/* Keep nominal sensitivities as exact rational values. The register chapter's
 * rounded gyro labels (16.4 etc.) are not used as scale calibration values. */
const bmi270_range_profile_t bmi270_acc_ranges[4]={
    {2,0,32768,2},{4,1,32768,4},{8,2,32768,8},{16,3,32768,16}
};
const bmi270_range_profile_t bmi270_gyr_ranges[5]={
    {125,4,32768,125},{250,3,32768,250},{500,2,32768,500},
    {1000,1,32768,1000},{2000,0,32768,2000}
};
const bmi270_range_profile_t *bmi270_acc_profile(uint16_t range) {
    for(unsigned i=0;i<4;i++)if(bmi270_acc_ranges[i].full_scale==range)return &bmi270_acc_ranges[i];
    return NULL;
}
const bmi270_range_profile_t *bmi270_gyr_profile(uint16_t range) {
    for(unsigned i=0;i<5;i++)if(bmi270_gyr_ranges[i].full_scale==range)return &bmi270_gyr_ranges[i];
    return NULL;
}
int16_t bmi270_quantize_micro(int32_t input,const bmi270_range_profile_t *p) {
    if(!p||!p->sensitivity_den)return 0; /* Internal caller requires a valid profile. */
    int64_t raw=(int64_t)input*p->sensitivity_num/((int64_t)1000000*p->sensitivity_den);
    if(raw>INT16_MAX)raw=INT16_MAX;
    if(raw<INT16_MIN)raw=INT16_MIN;
    return (int16_t)raw;
}
double bmi270_sensitivity_lsb(const bmi270_range_profile_t *p) {
    return p&&p->sensitivity_den?(double)p->sensitivity_num/p->sensitivity_den:0.0;
}
