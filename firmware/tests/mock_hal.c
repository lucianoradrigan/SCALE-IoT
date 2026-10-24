#include <string.h>
#include "fw_hal.h"
#include "fw_packets.h"
#include "mock_hal.h"
uint32_t mock_read_count,mock_fail_data_on_read,mock_no_data_once;
uint32_t mock_packet_count,mock_sample_packets,mock_features_packets,mock_infer_packets;
uint8_t mock_chip_id,mock_initialization_success;
uint8_t mock_last_packet[128];size_t mock_last_packet_len;
static uint32_t mock_t,mock_cycles;
uint8_t mock_sensor_regs[256];
int32_t mock_fail_config_at_reg;
uint32_t mock_config_writes;
static uint32_t mock_odr_x10=4000u;
static uint8_t data[12];
static uint8_t sample_ready;
void mock_reset(void){
    mock_read_count=mock_fail_data_on_read=mock_no_data_once=0;
    mock_packet_count=mock_sample_packets=mock_features_packets=mock_infer_packets=0;
    mock_chip_id=0x24;mock_initialization_success=1;mock_last_packet_len=0;
    mock_t=mock_cycles=0;sample_ready=0;memset(data,0,sizeof(data));
    memset(mock_sensor_regs,0,sizeof(mock_sensor_regs));
    mock_fail_config_at_reg=-1;mock_config_writes=0;mock_odr_x10=4000u;
}
void mock_next_sample(int16_t ax,int16_t ay,int16_t az,int16_t gx,int16_t gy,int16_t gz){
    int16_t v[6]={ax,ay,az,gx,gy,gz};
    for(int i=0;i<6;i++){
        uint16_t u=(uint16_t)v[i];data[2*i]=(uint8_t)u;data[2*i+1]=(uint8_t)(u>>8);
    }
    mock_t+=10000000u/mock_odr_x10;mock_cycles+=2100;sample_ready=1;
}
fw_status_t fw_i2c_write(uint8_t addr,uint8_t reg,const uint8_t *src,size_t n){
    if(addr!=0x68||!src||n!=1)return FW_E_IO;
    if(mock_fail_config_at_reg==(int32_t)reg){mock_fail_config_at_reg=-1;return FW_E_IO;}
    mock_sensor_regs[reg]=src[0];mock_config_writes++;
    if(reg==0x40){
        const uint8_t c=src[0]&0x0f;
        static const uint16_t odrs[]={125,250,500,1000,2000,4000,8000,16000};
        if(c>=5 && c<=12)mock_odr_x10=odrs[c-5];
    }
    return FW_OK;
}
fw_status_t fw_i2c_read(uint8_t addr,uint8_t reg,uint8_t *dst,size_t n){
    if(addr!=0x68||!dst)return FW_E_IO;
    mock_read_count++;mock_cycles+=800;
    if(reg==0 && n==1){dst[0]=mock_chip_id;return FW_OK;}
    if(reg==0x21 && n==1){dst[0]=mock_initialization_success?0x01:0x00;return FW_OK;}
    if(reg==3 && n==1){dst[0]=(mock_no_data_once||!sample_ready)?0x10:0xD0;mock_no_data_once=0;return FW_OK;}
    if(reg==0x0C && n==12){
        if(mock_fail_data_on_read){mock_fail_data_on_read=0;return FW_E_IO;}
        if(!sample_ready)return FW_E_IO;
        memcpy(dst,data,12);sample_ready=0;return FW_OK;
    }
    return FW_E_IO;
}
fw_status_t fw_send_bytes(const uint8_t *p,size_t n){
    if(!p||n>sizeof(mock_last_packet)||n<18)return FW_E_IO;
    if(fw_crc16(p,n-2)!=(uint16_t)(p[n-2]|p[n-1]<<8))return FW_E_IO;
    mock_packet_count++;mock_sample_packets+=(p[2]==FW_TYPE_SAMPLE);
    mock_features_packets+=(p[2]==FW_TYPE_FEATURES);
    mock_infer_packets+=(p[2]==FW_TYPE_INFER);
    memcpy(mock_last_packet,p,n);mock_last_packet_len=n;
    return FW_OK;
}
uint32_t fw_time_us(void){return mock_t;}
uint32_t fw_cpu_cycles(void){return mock_cycles++;}

uint64_t fw_time64_us(void){return mock_t;}
