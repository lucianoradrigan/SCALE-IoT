#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "fleet.h"
#ifdef NEBULA_WITH_TFLM
#include "trained_model.h"
static ml_context_t models[HOST_NODES];
#endif
static uint8_t sd_images[HOST_NODES][128*FW_SD_SECTOR_BYTES];
static fleet_t fleet;
static uint64_t monotonic_us(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))exit(2);return (uint64_t)t.tv_sec*1000000+(uint64_t)t.tv_nsec/1000;}
static int nonblock(int fd){int flags=fcntl(fd,F_GETFL);return flags<0?-1:fcntl(fd,F_SETFL,flags|O_NONBLOCK);}
static void result(fw_bridge_message_t *out,const fw_bridge_message_t *in,fw_status_t st) {
    *out=*in;out->type=FW_BRIDGE_CONFIG_RESULT;out->length=4;
    for(unsigned i=0;i<4;i++)out->payload[i]=(uint8_t)((uint32_t)(int32_t)st>>(8*i));
}
int main(int argc,char **argv) {
    unsigned nodes=4,seconds=10,with_sd=0;
    if(argc>1)nodes=(unsigned)strtoul(argv[1],NULL,10);
    if(argc>2)seconds=(unsigned)strtoul(argv[2],NULL,10);
    if(argc>3)with_sd=(unsigned)strtoul(argv[3],NULL,10);
    if(!nodes||nodes>HOST_NODES||!seconds||seconds>86400||with_sd>1)return 2;
    fleet_init(&fleet,nodes,819);
    for(unsigned i=0;i<nodes;i++) {
        fleet.nodes[i].app.cfg.send_interval_ms=100;
        fleet.nodes[i].app.cfg.policy.telemetry=FW_TELEMETRY_RAW;
    }
#ifdef NEBULA_WITH_TFLM
    for(unsigned i=0;i<nodes;i++) {
        if(ml_context_load(&models[i],nebula_model_data,nebula_model_size,&nebula_model_spec)!=ML_READY)return 3;
        host_node_t *n=&fleet.nodes[i];host_bind(n);fw_config_t cfg=n->app.cfg;
        cfg.infer_with_context=ml_firmware_infer;cfg.infer_context=&models[i];cfg.model_version=1;
        cfg.policy.telemetry=FW_TELEMETRY_BOTH;
        cfg.acc_odr_x10=16000;cfg.fs_hz=1600;
        if(fw_app_init(&n->app,&cfg)!=FW_OK)return 3;
        n->acquisition.period_us=625;fw_acquisition_reset(&n->acquisition,625);
    }
#endif
    if(fleet_enable_network(&fleet,1)!=FW_OK)return 3;
    if(with_sd)for(unsigned i=0;i<nodes;i++) {
        memset(sd_images[i],0xff,sizeof sd_images[i]);
        if(fleet_sd_attach(&fleet,i,sd_images[i],128,0)!=FW_OK||fleet_sd_spool_enable(&fleet,i,1)!=FW_OK)return 3;
    }
    uint64_t start=monotonic_us();uint32_t epoch=(uint32_t)(start^(uint64_t)getpid());if(!epoch)epoch=1;
    if(fleet_gateway_enable(&fleet,epoch)!=FW_OK||nonblock(STDIN_FILENO)||nonblock(STDOUT_FILENO))return 4;
    uint8_t input[4096],output[FW_GATEWAY_FRAME_MAX];size_t inlen=0,outlen=0,outpos=0;
    fw_bridge_message_t replies[4];unsigned reply_head=0,reply_count=0;
    fw_bridge_message_t hello={0};hello.type=FW_BRIDGE_HELLO;hello.epoch=epoch;hello.node=UINT16_MAX;hello.length=2;
    hello.payload[0]=(uint8_t)nodes;hello.payload[1]=(uint8_t)(nodes>>8);
    if(fw_bridge_encode(&hello,output,sizeof output,&outlen)!=FW_OK)return 5;
    uint64_t sent_token=0,sent_at=0,framing_errors=0;unsigned reply_burst=0;
    while(monotonic_us()-start<(uint64_t)seconds*1000000) {
        uint64_t elapsed=monotonic_us()-start;
        uint64_t target=elapsed>fleet.now+10000?fleet.now+10000:elapsed;
        fleet_advance(&fleet,target);
        if(outpos<outlen) {
            ssize_t n=write(STDOUT_FILENO,output+outpos,outlen-outpos);
            if(n>0)outpos+=(size_t)n;
            else if(n<0&&errno!=EAGAIN&&errno!=EINTR)return 6;
        }
        if(outpos==outlen) {
            outlen=outpos=0;fw_bridge_message_t m;int emit=0;
            fw_bridge_message_t uplink;
            int uplink_ready=fw_fleet_gateway_peek(&fleet.gateway,&uplink)==FW_OK&&
                (uplink.token!=sent_token||elapsed-sent_at>=1000000);
            if(reply_count&&(reply_burst<4||!uplink_ready)) {
                m=replies[reply_head];reply_head=(reply_head+1)%4;reply_count--;emit=1;reply_burst++;
            } else if(uplink_ready) {
                m=uplink;emit=1;sent_token=m.token;sent_at=elapsed;reply_burst=0;
            }
            if(emit&&fw_bridge_encode(&m,output,sizeof output,&outlen)!=FW_OK)return 7;
        }
        /* Keep bounded response capacity before accepting more input. */
        if(reply_count<4&&inlen<sizeof input) {
            ssize_t n=read(STDIN_FILENO,input+inlen,sizeof input-inlen);
            if(n>0)inlen+=(size_t)n;
            else if(n==0)break;
            else if(errno!=EAGAIN&&errno!=EINTR)return 8;
        }
        while(inlen>=FW_GATEWAY_HEADER&&reply_count<4) {
            size_t wanted=32+(size_t)input[27]+((size_t)input[24]|(size_t)input[25]<<8)+2;
            if(memcmp(input,"NBG1",4)||wanted>FW_GATEWAY_FRAME_MAX||input[27]>63) {
                memmove(input,input+1,--inlen);framing_errors++;continue;
            }
            if(inlen<wanted)break;
            fw_bridge_message_t m;fw_status_t st=fw_bridge_decode(&m,input,wanted);
            if(st!=FW_OK){memmove(input,input+1,--inlen);framing_errors++;continue;}
            memmove(input,input+wanted,inlen-wanted);inlen-=wanted;
            if(m.type==FW_BRIDGE_PUBACK) {
                if(!m.length&&!m.flags&&!m.channel&&!m.identity[0]&&m.node<fleet.count) {
                    if(fleet.gateway.leased&&m.node==fleet.gateway.leased_node)
                        (void)fleet_gateway_confirm(&fleet,m.epoch,m.token);
                    else fleet.gateway.stale_acks++;
                } else framing_errors++;
            } else if(m.type==FW_BRIDGE_CONFIG) {
                st=fleet_gateway_config(&fleet,&m);
                result(&replies[(reply_head+reply_count)%4],&m,st);reply_count++;
            } else framing_errors++;
        }
        struct pollfd wait={STDIN_FILENO,POLLIN,0};(void)poll(&wait,1,1);
    }
#ifdef NEBULA_WITH_TFLM
    for(unsigned i=0;i<nodes;i++)ml_context_unload(&models[i]);
#endif
    uint64_t sd_retired=0,inferences=0;
    for(unsigned i=0;i<nodes;i++){sd_retired+=fleet.nodes[i].spool.retired;inferences+=fleet.nodes[i].app.inference_count;}
    fprintf(stderr,"{\"nodes\":%u,\"virtual_us\":%llu,\"confirmed_upstream\":%llu,\"framing_errors\":%llu,\"stale_acks\":%llu,\"sd_retired\":%llu,\"inferences\":%llu}\n",nodes,
        (unsigned long long)fleet.now,(unsigned long long)fleet.gateway.confirmed,(unsigned long long)framing_errors,
        (unsigned long long)fleet.gateway.stale_acks,(unsigned long long)sd_retired,(unsigned long long)inferences);
    return 0;
}
