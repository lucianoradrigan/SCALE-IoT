#include "bmi270_min.h"
#include "bmi270_profile.h"
#define G0 9.80665f
#define D2R 0.01745329251994329577f
static fw_status_t put(uint8_t reg,uint8_t val){return fw_i2c_write(BMI270_ADDR,reg,&val,1u);}
static uint8_t odr_code(uint16_t x10, int gyro){
    switch(x10){
    case 125:return gyro?0:5;case 250:return 6;case 500:return 7;
    case 1000:return 8;case 2000:return 9;case 4000:return 10;
    case 8000:return 11;case 16000:return 12;
    /* The gyro allows 3200Hz; accelerometer does not. */
    case 32000:return gyro?13:0;
    default:return 0;
    }
}
static uint8_t avg_code(uint8_t avg){
    switch(avg){case 0:return 0;case 2:return 1;case 4:return 2;
      case 8:return 3;case 16:return 4;case 32:return 5;
      case 64:return 6;case 128:return 7;default:return 0xff;}
}
fw_status_t bmi270_min_validate(const bmi270_settings_t *s){
    if(!s||!odr_code(s->acc_odr_x10,0)||!odr_code(s->gyr_odr_x10,1)
      ||avg_code(s->acc_avg)==0xff
      ||!bmi270_acc_profile(s->acc_range_g)||!bmi270_gyr_profile(s->gyr_range_dps))return FW_E_ARG;
    return FW_OK;
}
/* Exact register encodings used by the upstream ESP32 bmi270 driver.
 * This is configuration semantics, not a model of the analog filter transfer. */
fw_status_t bmi270_min_reconfigure(bmi270_dev_t *dev,const bmi270_settings_t *s){
    if(!dev||!dev->configured)return FW_E_INIT;
    if(bmi270_min_validate(s)!=FW_OK)return FW_E_ARG;
    const uint8_t acc_conf=(uint8_t)(((uint8_t)(8u|avg_code(s->acc_avg))<<4)|odr_code(s->acc_odr_x10,0));
    const uint8_t gyr_conf=(uint8_t)(0xa0u|odr_code(s->gyr_odr_x10,1));
    const uint8_t ar=bmi270_acc_profile(s->acc_range_g)->register_code;
    const uint8_t gr=bmi270_gyr_profile(s->gyr_range_dps)->register_code;
    fw_status_t st;
    if((st=put(0x40,acc_conf))!=FW_OK || (st=put(0x41,ar))!=FW_OK
       || (st=put(0x42,gyr_conf))!=FW_OK || (st=put(0x43,gr))!=FW_OK){
        dev->configured=0;return st;
    }
    dev->gyro_ready_seen=0;
    dev->settings=*s;dev->acc_range_g=s->acc_range_g;dev->gyr_range_dps=s->gyr_range_dps;
    return FW_OK;
}
fw_status_t bmi270_min_init_settings(bmi270_dev_t *dev,const bmi270_settings_t *s){
    if(!dev||bmi270_min_validate(s)!=FW_OK)return FW_E_ARG;
    dev->configured=0;dev->suspended=0;
    uint8_t id=0, init_status=0;
    fw_status_t st=fw_i2c_read(BMI270_ADDR,BMI270_REG_CHIP_ID,&id,1u);
    if(st!=FW_OK)return st;
    if(id!=BMI270_CHIP_ID)return FW_E_ID;
    /* Testbench-only, simplified BMI270 boot: not for physical BMI270. */
    if((st=put(0x7E,0xB6))!=FW_OK || (st=put(0x59,0x01))!=FW_OK
       || (st=put(0x7D,0x06))!=FW_OK || (st=put(0x7C,0x00))!=FW_OK)return st;
    dev->configured=1;
    st=bmi270_min_reconfigure(dev,s);
    if(st!=FW_OK)return st;
    st=fw_i2c_read(BMI270_ADDR,BMI270_REG_INIT_STATUS,&init_status,1u);
    if(st!=FW_OK || (init_status&0x0fu)!=1u){dev->configured=0;return st==FW_OK?FW_E_INIT:st;}
    return FW_OK;
}
fw_status_t bmi270_min_init(bmi270_dev_t *dev,uint16_t ag,uint16_t gd){
    const bmi270_settings_t settings={4000,4000,ag,gd,4};
    return bmi270_min_init_settings(dev,&settings);
}
fw_status_t bmi270_min_read(bmi270_dev_t *dev,bmi270_sample_t *out){
    if(!dev||!out)return FW_E_ARG;
    if(!dev->configured)return FW_E_INIT;
    uint8_t status=0;
    fw_status_t st=fw_i2c_read(BMI270_ADDR,BMI270_REG_STATUS,&status,1u);
    if(st!=FW_OK)return st;
    if((status&BMI270_STATUS_ACC_READY)==0)return FW_NO_DATA;
    /* A faster accelerometer can become ready before the first gyro sample
     * under new range/ODR settings. Never convert an old-range gyro register
     * with the new sensitivity. After the first fresh gyro sample, slower
     * gyro data may be reused between its independent ODR updates. */
    if(!dev->gyro_ready_seen&&!(status&BMI270_STATUS_GYR_READY))return FW_NO_DATA;
    uint8_t b[12];st=fw_i2c_read(BMI270_ADDR,BMI270_REG_DATA,b,sizeof b);
    if(st!=FW_OK)return st;
    bmi270_sample_t tmp;
    for(unsigned i=0;i<3;i++){
      uint16_t ua=(uint16_t)b[2*i]|((uint16_t)b[2*i+1]<<8);
      uint16_t ug=(uint16_t)b[6+2*i]|((uint16_t)b[7+2*i]<<8);
      tmp.acc_raw[i]=(int16_t)(ua<32768u?(int32_t)ua:(int32_t)ua-65536);
      tmp.gyr_raw[i]=(int16_t)(ug<32768u?(int32_t)ug:(int32_t)ug-65536);
      tmp.acc_ms2[i]=(float)tmp.acc_raw[i]*bmi270_acc_scale(dev);
      tmp.gyr_rads[i]=(float)tmp.gyr_raw[i]*bmi270_gyr_scale(dev);
    }
    dev->gyro_ready_seen=1;*out=tmp;return FW_OK;
}

float bmi270_acc_scale(const bmi270_dev_t *dev){return ((float)dev->acc_range_g/32768.0f)*G0;}
float bmi270_gyr_scale(const bmi270_dev_t *dev){return ((float)dev->gyr_range_dps/32768.0f)*D2R;}
fw_status_t bmi270_min_suspend(bmi270_dev_t *dev) {
    if(!dev)return FW_E_ARG;
    dev->configured=0;dev->suspended=0;dev->gyro_ready_seen=0;
    fw_status_t st=put(0x7d,0x00);if(st!=FW_OK)return st;
    st=put(0x7c,0x01);if(st!=FW_OK)return st;
    uint8_t registers[2]={0};
    st=fw_i2c_read(BMI270_ADDR,0x7c,registers,sizeof registers);
    if(st!=FW_OK)return st;
    if(!(registers[0]&1)||(registers[1]&0x0f))return FW_E_IO;
    dev->suspended=1;return FW_OK;
}
