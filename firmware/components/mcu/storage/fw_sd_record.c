#include <string.h>
#include "fw_sd_record.h"
static void put(uint8_t *p,uint64_t n,unsigned count){for(unsigned i=0;i<count;i++)p[i]=(uint8_t)(n>>(8*i));}
static uint64_t get(const uint8_t *p,unsigned count){uint64_t n=0;for(unsigned i=0;i<count;i++)n|=(uint64_t)p[i]<<(8*i);return n;}
fw_status_t fw_sd_record_store(fw_sd_spi_t *sd,uint32_t lba,uint32_t sequence,
    uint64_t time_us,const uint8_t *payload,size_t length) {
    if(!payload||!length||length>FW_SD_RECORD_MAX)return FW_E_ARG;
    uint8_t block[FW_SD_SECTOR_BYTES]={0};memcpy(block,"NSD1",4);
    put(block+4,sequence,4);put(block+8,time_us,8);put(block+16,length,2);
    memcpy(block+20,payload,length);put(block+510,fw_sd_crc16(block,510),2);
    return fw_sd_spi_write(sd,lba,block);
}
fw_status_t fw_sd_record_load(fw_sd_spi_t *sd,uint32_t lba,uint32_t *sequence,
    uint64_t *time_us,uint8_t *payload,size_t capacity,size_t *length) {
    if(!sequence||!time_us||!payload||!length)return FW_E_ARG;
    uint8_t block[FW_SD_SECTOR_BYTES];fw_status_t st=fw_sd_spi_read(sd,lba,block);
    if(st!=FW_OK)return st;
    size_t n=(size_t)get(block+16,2);
    if(memcmp(block,"NSD1",4)||!n||n>FW_SD_RECORD_MAX||block[18]||block[19]||
       get(block+510,2)!=fw_sd_crc16(block,510))return FW_E_IO;
    if(n>capacity)return FW_E_OVERFLOW;
    memcpy(payload,block+20,n);*length=n;*sequence=(uint32_t)get(block+4,4);*time_us=get(block+8,8);
    return FW_OK;
}
