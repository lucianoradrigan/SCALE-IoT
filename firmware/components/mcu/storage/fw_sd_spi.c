#include <string.h>
#include "fw_sd_spi.h"
uint8_t fw_sd_crc7(const uint8_t *p,size_t n) {
    uint8_t crc=0;
    for(size_t i=0;i<n;i++)for(unsigned bit=0;bit<8;bit++) {
        unsigned feedback=((p[i]>>(7-bit))^(crc>>6))&1;
        crc=(uint8_t)((crc<<1)&0x7f);if(feedback)crc^=9;
    }
    return (uint8_t)((crc<<1)|1);
}
uint16_t fw_sd_crc16(const uint8_t *p,size_t n) {
    uint16_t crc=0;
    for(size_t i=0;i<n;i++) {
        crc^=(uint16_t)p[i]<<8;
        for(unsigned j=0;j<8;j++)crc=(uint16_t)((crc<<1)^((crc&0x8000)?0x1021:0));
    }
    return crc;
}
static fw_status_t byte(fw_sd_spi_t *d,uint8_t tx,uint8_t *rx) {
    uint8_t discard;return d->bus.transfer(d->bus.context,&tx,rx?rx:&discard,1);
}
static fw_status_t finish(fw_sd_spi_t *d,fw_status_t st) {
    fw_status_t end=d->bus.select(d->bus.context,0);
    if(st==FW_OK)st=end;
    if(end==FW_OK) {end=byte(d,0xff,NULL);if(st==FW_OK)st=end;}
    if(st!=FW_OK)d->errors++;
    return st;
}
static fw_status_t ready(fw_sd_spi_t *d) {
    for(unsigned i=0;i<FW_SD_POLL_BYTES;i++) {
        uint8_t b;fw_status_t st=byte(d,0xff,&b);if(st!=FW_OK)return st;
        if(b==0xff)return FW_OK;
    }
    return FW_E_TIMEOUT;
}
static fw_status_t command(fw_sd_spi_t *d,uint8_t cmd,uint32_t arg,uint8_t *r1) {
    fw_status_t st=d->bus.select(d->bus.context,1);if(st!=FW_OK)return st;
    st=ready(d);if(st!=FW_OK)return st;
    uint8_t b[6]={(uint8_t)(0x40|cmd),(uint8_t)(arg>>24),(uint8_t)(arg>>16),(uint8_t)(arg>>8),(uint8_t)arg,0};
    b[5]=fw_sd_crc7(b,5);uint8_t rx[6];
    st=d->bus.transfer(d->bus.context,b,rx,sizeof b);if(st!=FW_OK)return st;
    for(unsigned i=0;i<16;i++) {
        st=byte(d,0xff,r1);if(st!=FW_OK)return st;
        if(!(*r1&0x80))return FW_OK;
    }
    return FW_E_TIMEOUT;
}
static fw_status_t simple(fw_sd_spi_t *d,uint8_t cmd,uint32_t arg,uint8_t expected) {
    uint8_t r=0xff;fw_status_t st=command(d,cmd,arg,&r);
    if(st==FW_OK&&r!=expected)st=FW_E_IO;
    return finish(d,st);
}
fw_status_t fw_sd_spi_init(fw_sd_spi_t *d,const fw_spi_bus_t *bus) {
    if(!d||!bus||!bus->transfer||!bus->select||!bus->clock)return FW_E_ARG;
    /* Bus may be passed from d itself on wake. */
    fw_spi_bus_t saved=*bus;memset(d,0,sizeof *d);d->bus=saved;
    fw_status_t st=d->bus.clock(d->bus.context,FW_SD_INIT_HZ);if(st!=FW_OK)return st;
    st=d->bus.select(d->bus.context,0);if(st!=FW_OK)return st;
    for(unsigned i=0;i<10;i++)if((st=byte(d,0xff,NULL))!=FW_OK)return st;
    for(unsigned i=0;i<8;i++){st=simple(d,0,0,1);if(st==FW_OK)break;}
    if(st!=FW_OK)return st;
    uint8_t r=0xff,echo[4];st=command(d,8,0x1aa,&r);
    if(st==FW_OK&&r!=1)st=FW_E_UNAVAILABLE;
    for(unsigned i=0;i<4&&st==FW_OK;i++)st=byte(d,0xff,&echo[i]);
    if(st==FW_OK&&(echo[0]||echo[1]||echo[2]!=1||echo[3]!=0xaa))st=FW_E_ID;
    st=finish(d,st);if(st!=FW_OK)return st;
    for(unsigned i=0;i<64;i++) {
        st=simple(d,55,0,1);if(st!=FW_OK)return st;
        st=command(d,41,0x40000000,&r);st=finish(d,st);
        if(st!=FW_OK)return st;
        if(r==0)break;
        if(r!=1)return FW_E_IO;
    }
    if(r!=0)return FW_E_TIMEOUT;
    st=command(d,58,0,&r);
    if(st==FW_OK&&r)st=FW_E_IO;
    for(unsigned i=0;i<4&&st==FW_OK;i++)st=byte(d,0xff,&echo[i]);
    if(st==FW_OK&&(echo[0]&0xc0)!=0xc0)st=FW_E_UNAVAILABLE;
    st=finish(d,st);if(st!=FW_OK)return st;
    st=simple(d,59,1,0);if(st!=FW_OK)return st;
    st=d->bus.clock(d->bus.context,FW_SD_RUN_HZ);if(st==FW_OK)d->ready=1;
    return st;
}
fw_status_t fw_sd_spi_read(fw_sd_spi_t *d,uint32_t lba,uint8_t out[FW_SD_SECTOR_BYTES]) {
    if(!d||!out)return FW_E_ARG;
    if(!d->ready)return FW_E_INIT;
    uint8_t r=0xff;fw_status_t st=command(d,17,lba,&r);
    if(st==FW_OK&&r)st=FW_E_IO;
    if(st==FW_OK) {
        unsigned i=0;
        for(;i<FW_SD_POLL_BYTES;i++) {
            st=byte(d,0xff,&r);if(st!=FW_OK||r!=0xff)break;
        }
        if(st==FW_OK&&i==FW_SD_POLL_BYTES)st=FW_E_TIMEOUT;
        if(st==FW_OK&&r!=0xfe)st=FW_E_IO;
    }
    uint8_t block[FW_SD_SECTOR_BYTES],crc[2];
    for(unsigned i=0;i<sizeof block&&st==FW_OK;i++)st=byte(d,0xff,&block[i]);
    for(unsigned i=0;i<2&&st==FW_OK;i++)st=byte(d,0xff,&crc[i]);
    if(st==FW_OK&&fw_sd_crc16(block,sizeof block)!=(uint16_t)((uint16_t)crc[0]<<8|crc[1]))st=FW_E_IO;
    st=finish(d,st);
    if(st==FW_OK){memcpy(out,block,sizeof block);d->reads++;}
    return st;
}
fw_status_t fw_sd_spi_sync(fw_sd_spi_t *d) {
    if(!d)return FW_E_ARG;
    if(!d->ready)return FW_E_INIT;
    uint8_t r,status=0xff;fw_status_t st=command(d,13,0,&r);
    if(st==FW_OK)st=byte(d,0xff,&status);
    if(st==FW_OK&&(r||status))st=FW_E_IO;
    return finish(d,st);
}
fw_status_t fw_sd_spi_write(fw_sd_spi_t *d,uint32_t lba,const uint8_t data[FW_SD_SECTOR_BYTES]) {
    if(!d||!data)return FW_E_ARG;
    if(!d->ready)return FW_E_INIT;
    uint8_t r;fw_status_t st=command(d,24,lba,&r);
    if(st==FW_OK&&r)st=FW_E_IO;
    if(st==FW_OK)st=byte(d,0xfe,NULL);
    uint8_t discard[FW_SD_SECTOR_BYTES];
    if(st==FW_OK)st=d->bus.transfer(d->bus.context,data,discard,FW_SD_SECTOR_BYTES);
    uint16_t crc=fw_sd_crc16(data,FW_SD_SECTOR_BYTES);
    if(st==FW_OK)st=byte(d,(uint8_t)(crc>>8),NULL);
    if(st==FW_OK)st=byte(d,(uint8_t)crc,NULL);
    if(st==FW_OK)st=byte(d,0xff,&r);
    if(st==FW_OK&&(r&0x1f)!=5)st=FW_E_IO;
    if(st==FW_OK)st=ready(d);
    st=finish(d,st);
    if(st==FW_OK)st=fw_sd_spi_sync(d);
    if(st==FW_OK)d->writes++;
    return st;
}
