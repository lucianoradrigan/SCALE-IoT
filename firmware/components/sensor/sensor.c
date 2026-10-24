#include <string.h>
#include <limits.h>
#include "sensor.h"
#include "bmi270_profile.h"
static uint64_t period(uint8_t conf) {
    static const uint32_t periods[]={80000,40000,20000,10000,5000,2500,1250,625,312};
    unsigned c=conf&15u;
    return c>=5&&c<=13?periods[c-5]:2500;
}
static void store(uint8_t *p,int64_t v) {
    if(v>INT16_MAX)v=INT16_MAX;
    if(v<INT16_MIN)v=INT16_MIN;
    uint16_t u=(uint16_t)v;p[0]=(uint8_t)u;p[1]=(uint8_t)(u>>8);
}
void sensor_init(sensor_t *s,uint32_t seed) {
    memset(s,0,sizeof(*s));inertial_config_t cfg=inertial_synthetic_config(seed);
    (void)inertial_regressor_init(&s->physical,&cfg);
    s->regs[0x7c]=3; /* Hardware reset enables advanced power save. */
    s->regs[0]=0x24;s->regs[0x40]=0xaa;s->regs[0x42]=0xaa;
    s->next_physical=125;s->next_acc=s->next_gyr=2500;
}
fw_status_t sensor_set_regressor(sensor_t *s,const inertial_config_t *config) {
    if(!s||!config)return FW_E_ARG;
    inertial_regressor_t next;
    if(inertial_regressor_init(&next,config))return FW_E_ARG;
    s->physical=next;s->next_physical=s->now+config->period_us;return FW_OK;
}
void sensor_advance(sensor_t *s,uint64_t until) {
    if(until<s->now)return;
    unsigned power=((s->regs[0x7d]>>2)&1)|(s->regs[0x7d]&2);
    if(!power&&!(s->regs[0x7c]&1))power=BMI270_SENSOR_CONFIGURATION;
    s->power_state_us[power]+=until-s->now;
    while(s->now<until) {
        uint64_t t=s->next_physical;
        if(s->next_acc<t)t=s->next_acc;
        if(s->next_gyr<t)t=s->next_gyr;
        if(t>until)break;
        s->now=t;
        if(t==s->next_physical) {
            (void)inertial_regressor_step(&s->physical);s->generated++;s->next_physical+=s->physical.config.period_us;
        }
        if(t==s->next_acc) {
            if(s->regs[0x7d]&4) {
                if(s->regs[3]&0x80)s->overwritten++;
                memcpy(s->committed_physical.acc_ug,s->physical.output.acc_ug,sizeof s->committed_physical.acc_ug);
                unsigned range=2u<<(s->regs[0x41]&3);
                for(unsigned k=0;k<3;k++)
                    store(s->regs+0x0c+2*k,bmi270_quantize_micro(s->physical.output.acc_ug[k],bmi270_acc_profile((uint16_t)range)));
                s->regs[3]|=0x80;s->acc_id++;s->committed++;s->acc_commit_us=t;
            }
            s->next_acc+=period(s->regs[0x40]);
        }
        if(t==s->next_gyr) {
            if(s->regs[0x7d]&2) {
                memcpy(s->committed_physical.gyr_udps,s->physical.output.gyr_udps,sizeof s->committed_physical.gyr_udps);
                unsigned code=s->regs[0x43]&7;
                int32_t range=code<=4?(2000>>code):2000;
                for(unsigned k=0;k<3;k++)store(s->regs+0x12+2*k,bmi270_quantize_micro(s->physical.output.gyr_udps[k],bmi270_gyr_profile((uint16_t)range)));
                s->regs[3]|=0x40;s->gyr_id++;
            }
            uint64_t step=period(s->regs[0x42]);
            if((s->regs[0x42]&15)==13){s->gyr_half_phase^=1;step+=s->gyr_half_phase;}
            s->next_gyr+=step;
        }
    }
    s->now=until;
    uint32_t st=(uint32_t)((until*16u)/625u);
    s->regs[0x18]=(uint8_t)st;s->regs[0x19]=(uint8_t)(st>>8);s->regs[0x1a]=(uint8_t)(st>>16);
}
fw_status_t sensor_write(sensor_t *s,uint8_t reg,const uint8_t *p,size_t n) {
    if(!p||n!=1)return FW_E_ARG;
    /* Reserved range encodings are outside the functional profile. Reject
     * before mutation instead of silently substituting another full-scale. */
    if((reg==0x41&&*p>3)||(reg==0x43&&((*p&0xf0)||(*p&7)>4)))return FW_E_ARG;
    if(reg==0x7e&&*p==0xb6) {
        /* Sensor reset does not reset the external physical phenomenon. */
        memset(s->regs,0,sizeof s->regs);
        memset(&s->committed_physical,0,sizeof s->committed_physical);s->regs[0]=0x24;s->regs[0x7c]=3;
        s->regs[0x40]=s->regs[0x42]=0xaa;
        s->next_acc=s->next_gyr=s->now+2500;
    } else if(reg==0x59) {s->regs[0x21]=(*p==1);}
    else if(reg==0x40||reg==0x41||reg==0x42||reg==0x43||reg==0x7c||reg==0x7d) {
        uint8_t previous=s->regs[reg];s->regs[reg]=*p;
        if(reg==0x7d) {
            /* Disabled engines never leave a stale DRDY indication. Resume
             * starts a fresh ODR interval; physical settling is not modeled. */
            if(!(*p&4)||((previous^*p)&4))s->regs[3]&=0x7f;
            if(!(*p&2)||((previous^*p)&2))s->regs[3]&=0xbf;
            if((*p&4)&&!(previous&4))s->next_acc=s->now+period(s->regs[0x40]);
            if((*p&2)&&!(previous&2))s->next_gyr=s->now+period(s->regs[0x42]);
        }
        /* Configured ranges apply to future sensor commits, not to already
         * latched raw bytes. Clear validity until each axis group updates. */
        if(reg==0x40||reg==0x41)s->regs[3]&=0x7f;
        if(reg==0x42||reg==0x43)s->regs[3]&=0xbf;
        if(reg==0x40)s->next_acc=s->now+period(*p);
        if(reg==0x42){s->gyr_half_phase=0;s->next_gyr=s->now+period(*p);}
    } else return FW_E_IO;
    return FW_OK;
}
fw_status_t sensor_read(sensor_t *s,uint8_t reg,uint8_t *p,size_t n) {
    if(!p||n==0||n>16||(size_t)reg+n>256)return FW_E_ARG;
    memcpy(p,s->regs+reg,n);
    if(reg==0x0c&&n>=6) {
        if(s->read_id==s->acc_id)s->duplicates++;
        s->last_read_id=s->acc_id;s->read_commit_us=s->acc_commit_us;
        s->read_id=s->acc_id;s->reads++;s->regs[3]&=0x7f;
        if(n>=12)s->regs[3]&=0xbf;
    }
    return FW_OK;
}
