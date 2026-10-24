#include <limits.h>
#include <math.h>
#include <string.h>
#include "inertial_regressor.h"
#define TAU 6.283185307179586476925286766559
static int32_t clamp32(int64_t v){return v>INT32_MAX?INT32_MAX:v<INT32_MIN?INT32_MIN:(int32_t)v;}
inertial_config_t inertial_synthetic_config(uint32_t seed) {
    inertial_config_t c={0};c.profile=INERTIAL_VIBRATION;c.seed=seed;c.period_us=125;c.ar_q15=28672;
    c.bias[2]=1000000; /* Gravity along sensor Z in this synthetic orientation. */
    const int32_t noise[]={12000,9000,6000,180000,140000,110000},amp[]={220000,130000,70000,12000000,7000000,3500000};
    memcpy(c.innovation,noise,sizeof noise);memcpy(c.amplitude,amp,sizeof amp);c.rotor_hz=30.0;
    return c;
}
inertial_config_t inertial_default_config(uint32_t seed){return inertial_synthetic_config(seed);}
int inertial_regressor_init(inertial_regressor_t *s,const inertial_config_t *c) {
    if(!s||!c||c->profile>INERTIAL_TRACE||c->profile<INERTIAL_AR1||!c->period_us||
       c->period_us>1000000||c->ar_q15>=32768||!isfinite(c->rotor_hz)||c->rotor_hz<0||c->rotor_hz>1000)return -1;
    if(c->profile==INERTIAL_VIBRATION&&c->rotor_hz*4.0*c->period_us>=1000000.0)return -1;
    for(unsigned i=0;i<6;i++)if(c->innovation[i]<0||c->innovation[i]>1000000||c->amplitude[i]<0||c->amplitude[i]>100000000||c->white_noise[i]<0||c->white_noise[i]>1000000)return -1;
    if(c->profile==INERTIAL_TRACE) {
        if(!c->trace||c->trace_count<2||c->trace[0].time_us!=0)return -1;
        for(size_t i=1;i<c->trace_count;i++)if(c->trace[i].time_us<=c->trace[i-1].time_us)return -1;
    }
    memset(s,0,sizeof(*s));s->config=*c;s->rng=c->seed;s->noise_rng=c->seed^0xa511e9b3u;
    if(c->profile==INERTIAL_TRACE)s->output=c->trace[0].signal;
    else {for(unsigned i=0;i<3;i++){s->output.acc_ug[i]=c->bias[i];s->output.gyr_udps[i]=c->bias[i+3];}}
    return 0;
}
static int32_t axis(const inertial_signal_t *s,unsigned i){return i<3?s->acc_ug[i]:s->gyr_udps[i-3];}
int inertial_regressor_step(inertial_regressor_t *s) {
    if(!s||!s->config.period_us||s->time_us>UINT64_MAX-s->config.period_us)return -1;
    s->time_us+=s->config.period_us;s->tick++;
    if(s->config.profile==INERTIAL_TRACE) {
        size_t last=s->config.trace_count-1;
        while(s->trace_index<last&&s->config.trace[s->trace_index+1].time_us<=s->time_us)s->trace_index++;
        if(s->trace_index==last){s->output=s->config.trace[last].signal;return 0;}
        const inertial_trace_point_t *a=&s->config.trace[s->trace_index],*b=a+1;
        double t=(double)(s->time_us-a->time_us)/(double)(b->time_us-a->time_us);
        for(unsigned i=0;i<6;i++) {
            int64_t v=llround((double)axis(&a->signal,i)+(axis(&b->signal,i)-(double)axis(&a->signal,i))*t);
            if(i<3)s->output.acc_ug[i]=clamp32(v);else s->output.gyr_udps[i-3]=clamp32(v);
        }
        return 0;
    }
    double phase=TAU*fmod((double)s->time_us*1e-6*s->config.rotor_hz,1.0);
    for(unsigned i=0;i<6;i++) {
        s->rng=1664525u*s->rng+1013904223u;
        uint32_t span=(uint32_t)s->config.innovation[i]*2u+1u;
        int32_t noise=(int32_t)((s->rng>>8)%span)-s->config.innovation[i];
        s->residual[i]=clamp32((int64_t)s->residual[i]*s->config.ar_q15/32768+noise);
        int64_t value=(int64_t)s->config.bias[i]+s->residual[i];
        if(s->config.profile==INERTIAL_VIBRATION) {
            double offset=(double)i*TAU/7.0;
            value+=llround(s->config.amplitude[i]*(sin(phase+offset)+0.2*sin(2*phase+offset)));
        }
        if(s->config.white_noise[i]) {
            s->noise_rng=1664525u*s->noise_rng+1013904223u;
            uint32_t span=2u*(uint32_t)s->config.white_noise[i]+1;
            value+=(int32_t)((s->noise_rng>>8)%span)-s->config.white_noise[i];
        }
        if(i<3)s->output.acc_ug[i]=clamp32(value);else s->output.gyr_udps[i-3]=clamp32(value);
    }
    return 0;
}

const char *inertial_profile_origin(inertial_profile_t profile) {
    switch(profile) {
    case INERTIAL_AR1:case INERTIAL_VIBRATION:return "SYNTHETIC_NOT_FITTED";
    case INERTIAL_TRACE:return "TRACE_REPLAY_NOT_FITTED";
    default:return "INVALID_PROFILE";
    }
}
