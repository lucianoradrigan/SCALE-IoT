#include <string.h>
#include "fw_sd_spool.h"
static void put(uint8_t *p,uint64_t v,unsigned n){for(unsigned i=0;i<n;i++)p[i]=(uint8_t)(v>>(8*i));}
static uint64_t get(const uint8_t *p,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;i++)v|=(uint64_t)p[i]<<(8*i);return v;}
uint32_t fw_sd_spool_count(const fw_sd_spool_t *s){return s&&s->mounted?s->tail-s->head:0;}
static fw_status_t persist(fw_sd_spool_t *s,uint32_t head,uint32_t tail) {
    if(s->generation==UINT64_MAX)return FW_E_OVERFLOW;
    uint64_t generation=s->generation+1;uint8_t b[512]={0};memcpy(b,"NSQ1",4);
    put(b+4,generation,8);put(b+12,s->sectors,4);put(b+16,s->node_id,4);
    put(b+20,head,4);put(b+24,tail,4);put(b+510,fw_sd_crc16(b,510),2);
    fw_status_t st=fw_sd_spi_write(s->sd,(uint32_t)(generation&1),b);
    if(st!=FW_OK){s->io_errors++;s->mounted=0;return st;}
    s->generation=generation;s->head=head;s->tail=tail;return FW_OK;
}
fw_status_t fw_sd_spool_format(fw_sd_spool_t *s,fw_sd_spi_t *sd,uint32_t sectors,uint32_t node) {
    if(!s||!sd||!sd->ready||sectors<4)return FW_E_ARG;
    memset(s,0,sizeof *s);s->sd=sd;s->sectors=sectors;s->node_id=node;
    /* Invalidate both old headers so a previous generation cannot win mount. */
    uint8_t zero[512]={0};fw_status_t st=fw_sd_spi_write(sd,0,zero);
    if(st==FW_OK)st=fw_sd_spi_write(sd,1,zero);
    if(st==FW_OK)st=persist(s,0,0);
    if(st==FW_OK)s->mounted=1;
    return st;
}
fw_status_t fw_sd_spool_mount(fw_sd_spool_t *s,fw_sd_spi_t *sd,uint32_t sectors,uint32_t node) {
    if(!s||!sd||!sd->ready||sectors<4)return FW_E_ARG;
    fw_sd_spool_t best={0};best.sd=sd;best.sectors=sectors;best.node_id=node;
    for(unsigned slot=0;slot<2;slot++) {
        uint8_t b[512];fw_status_t st=fw_sd_spi_read(sd,slot,b);if(st!=FW_OK)return st;
        if(memcmp(b,"NSQ1",4)||get(b+510,2)!=fw_sd_crc16(b,510))continue;
        uint64_t gen=get(b+4,8);uint32_t head=(uint32_t)get(b+20,4),tail=(uint32_t)get(b+24,4);
        if(!gen||(gen&1)!=slot||get(b+12,4)!=sectors||get(b+16,4)!=node||tail<head||tail-head>sectors-2)continue;
        if(!best.mounted||gen>best.generation){best.generation=gen;best.head=head;best.tail=tail;best.mounted=1;}
    }
    if(!best.mounted)return FW_E_INIT;
    *s=best;return FW_OK;
}
fw_status_t fw_sd_spool_append(fw_sd_spool_t *s,uint64_t now,const uint8_t *p,size_t n) {
    if(!s||!s->mounted)return FW_E_INIT;
    if(fw_sd_spool_count(s)==s->sectors-2||s->tail==UINT32_MAX){s->full_errors++;return FW_E_OVERFLOW;}
    fw_status_t st=fw_sd_record_store(s->sd,2+s->tail%(s->sectors-2),s->tail,now,p,n);
    if(st!=FW_OK){s->io_errors++;s->mounted=0;return st;}
    st=persist(s,s->head,s->tail+1);if(st==FW_OK)s->appended++;return st;
}
fw_status_t fw_sd_spool_peek_time(fw_sd_spool_t *s,uint8_t *p,size_t cap,size_t *n,uint64_t *capture_us) {
    if(!capture_us)return FW_E_ARG;
    if(!s||!s->mounted)return FW_E_INIT;
    if(!fw_sd_spool_count(s))return FW_NO_DATA;
    uint32_t sequence;uint64_t time;
    fw_status_t st=fw_sd_record_load(s->sd,2+s->head%(s->sectors-2),&sequence,&time,p,cap,n);
    if(st==FW_OK&&sequence!=s->head)st=FW_E_IO;
    if(st!=FW_OK)s->io_errors++;
    else *capture_us=time;
    return st;
}
fw_status_t fw_sd_spool_retire(fw_sd_spool_t *s) {
    if(!s||!s->mounted)return FW_E_INIT;
    if(!fw_sd_spool_count(s))return FW_NO_DATA;
    fw_status_t st=persist(s,s->head+1,s->tail);if(st==FW_OK)s->retired++;return st;
}

fw_status_t fw_sd_spool_peek(fw_sd_spool_t *s,uint8_t *p,size_t cap,size_t *n) {
    uint64_t time;return fw_sd_spool_peek_time(s,p,cap,n,&time);
}
