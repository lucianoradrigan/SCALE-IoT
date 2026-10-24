#include <stdio.h>
#include <string.h>
#include "fleet.h"
static fleet_t f;
static int put32(FILE *out,uint32_t v){for(unsigned i=0;i<4;i++)if(fputc((int)((v>>(8*i))&255),out)==EOF)return 0;return 1;}
int main(int argc,char **argv) {
    if(argc!=3&&argc!=4)return 2;
    uint8_t bytes[FW_RADIO_MTU+1];FILE *in=fopen(argv[1],"rb");if(!in)return 3;
    size_t n=fread(bytes,1,sizeof bytes,in);fclose(in);
    fleet_init(&f,1,42);
    if(argc==4) {
        f.nodes[0].app.cfg.stream_samples=0;
        if(strcmp(argv[3],"network")||fleet_enable_network(&f,1)!=FW_OK)return 8;
        fleet_advance(&f,50000);
        if(f.nodes[0].mqtt.state!=MQTT_ONLINE)return 9;
        f.nodes[0].app.cfg.stream_samples=1;
    }
    if(gateway_protobuf_config(&f,0,bytes,n,0)!=FW_OK)return 4;
    fleet_advance(&f,f.now+20000);
    host_node_t *node=&f.nodes[0];
    if(!node->last_config_ack.len)return 5;
    FILE *out=fopen(argv[2],"wb");if(!out)return 6;
    if(!put32(out,(uint32_t)node->last_config_ack.len)||!put32(out,(uint32_t)node->last_sample.len)){fclose(out);return 7;}
    fwrite(node->last_config_ack.data,1,node->last_config_ack.len,out);
    fwrite(node->last_sample.data,1,node->last_sample.len,out);
    fwrite(node->published_sensor_bytes,1,12,out);
    for(unsigned i=0;i<3;i++)put32(out,(uint32_t)node->published_physical.acc_ug[i]);
    for(unsigned i=0;i<3;i++)put32(out,(uint32_t)node->published_physical.gyr_udps[i]);
    fclose(out);return 0;
}
