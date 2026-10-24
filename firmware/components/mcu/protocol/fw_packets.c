#include "fw_packets.h"
static void le16(uint8_t *p, uint16_t x){p[0]=(uint8_t)x;p[1]=(uint8_t)(x>>8);}
static void le32(uint8_t *p,uint32_t x){le16(p,(uint16_t)x);le16(p+2,(uint16_t)(x>>16));}
uint16_t fw_crc16(const uint8_t *data,size_t len) {
    uint16_t crc = 0xffffu;
    for(size_t i=0;i<len;i++) {
        crc ^= (uint16_t)data[i]<<8;
        for(unsigned j=0;j<8;j++)crc=(uint16_t)((crc & 0x8000u)?((uint32_t)crc<<1)^0x1021u:((uint32_t)crc<<1));
    }
    return crc;
}
fw_status_t fw_packet_encode(uint8_t type,uint16_t node_id,uint32_t seq,
                            uint32_t time_us,const uint8_t *payload,uint16_t payload_len,
                            uint8_t *b,size_t capacity,size_t *length) {
    if (payload_len>FW_FRAME_MAX-18u || (payload_len>0 && !payload)) return FW_E_ARG;
    if(!b||!length||capacity<(size_t)payload_len+18u)return FW_E_ARG;
    b[0]=0xA5u;b[1]=FW_PACKET_V1;b[2]=type;b[3]=0;
    le16(b+4,node_id);le32(b+6,seq);le32(b+10,time_us);le16(b+14,payload_len);
    for(size_t i=0;i<payload_len;i++) b[16+i]=payload[i];
    uint16_t crc=fw_crc16(b,(size_t)16+payload_len);
    le16(b+16+payload_len,crc);
    *length=(size_t)18+payload_len;return FW_OK;
}

fw_status_t fw_packet_emit(uint8_t type,uint16_t node_id,uint32_t seq,
    uint32_t time_us,const uint8_t *payload,uint16_t payload_len) {
    uint8_t bytes[FW_FRAME_MAX];size_t len=0;
    fw_status_t st=fw_packet_encode(type,node_id,seq,time_us,payload,payload_len,bytes,sizeof bytes,&len);
    return st==FW_OK?fw_send_bytes(bytes,len):st;
}
