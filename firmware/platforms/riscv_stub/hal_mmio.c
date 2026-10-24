#include "fw_hal.h"
/* Example MMIO backend for an RV32 soft-core; requires matching HDL slave.
 * Does not bit-bang or implement an I2C state machine in C. */
#include "mmio.h"
#define R32(off) (*(volatile uint32_t *)(uintptr_t)(FW_MMIO_BASE + (off)))
#ifndef FW_MMIO_POLL_LIMIT
#define FW_MMIO_POLL_LIMIT 1000000u
#endif
static fw_status_t do_i2c(uint8_t addr,uint8_t reg,uint8_t *bytes,size_t n,int wr){
    if(!bytes||!n||n>16u||addr>=0x80u)return FW_E_ARG;
    R32(I2C_ADDR)=addr;R32(I2C_REG)=reg;R32(I2C_LEN)=(uint32_t)n;
    if(wr)for(size_t i=0;i<n;i++)R32(I2C_DATA+4u*i)=bytes[i];
    R32(I2C_CMD)=wr?2u:1u;
    uint32_t i;
    for(i=0;i<FW_MMIO_POLL_LIMIT && (R32(I2C_STATUS)&1u)==0u;i++){}
    if(i==FW_MMIO_POLL_LIMIT)return FW_E_TIMEOUT;
    if(R32(I2C_STATUS)&2u)return FW_E_IO;
    if(!wr)for(size_t j=0;j<n;j++)bytes[j]=(uint8_t)R32(I2C_DATA+4u*j);
    return FW_OK;
}
fw_status_t fw_i2c_read(uint8_t a,uint8_t r,uint8_t *p,size_t n){return do_i2c(a,r,p,n,0);}
fw_status_t fw_i2c_write(uint8_t a,uint8_t r,const uint8_t *p,size_t n){
    if(!p||!n||n>16)return FW_E_ARG;
    uint8_t b[16];for(size_t i=0;i<n;i++)b[i]=p[i];return do_i2c(a,r,b,n,1);
}
fw_status_t fw_send_bytes(const uint8_t *p,size_t n){
    if(!p||n==0)return FW_E_ARG;
    for(size_t k=0;k<n;k++){
        uint32_t i;
        for(i=0;i<FW_MMIO_POLL_LIMIT && (R32(LINK_STATUS)&1u)==0u;i++){}
        if(i==FW_MMIO_POLL_LIMIT)return FW_E_TIMEOUT;
        R32(LINK_DATA)=p[k];
    }
    return FW_OK;
}
uint32_t fw_time_us(void){return R32(TIME_US);}
uint32_t fw_cpu_cycles(void){return R32(CPU_CYCLES);}

uint64_t fw_time64_us(void){
    for(unsigned i=0;i<FW_MMIO_POLL_LIMIT;i++){
        uint32_t hi=R32(TIME_US_HI),lo=R32(TIME_US);
        if(hi==R32(TIME_US_HI))return ((uint64_t)hi<<32)|lo;
    }
    return 0; /* Unstable hardware clock snapshot; this target is not in P0. */
}
