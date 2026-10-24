#include <string.h>
#include "sd_spi_model.h"
static void reply(sd_spi_model_t *s,uint8_t r) {s->reply_pos=0;s->reply_len=1;s->reply[0]=r;}
static void execute(sd_spi_model_t *s) {
    unsigned cmd=s->command[0]&63;s->commands[cmd]++;
    uint32_t arg=(uint32_t)s->command[1]<<24|(uint32_t)s->command[2]<<16|(uint32_t)s->command[3]<<8|s->command[4];
    uint8_t idle=s->idle?1:0;
    if((s->crc_enabled||cmd==0||cmd==8)&&fw_sd_crc7(s->command,5)!=s->command[5]) {
        s->crc_errors++;reply(s,(uint8_t)(idle|8));return;
    }
    if(cmd==0) {
        if(s->startup_clocks<74||s->hz>FW_SD_INIT_HZ)return;
        s->spi_mode=1;s->idle=1;s->crc_enabled=0;s->app_command=0;reply(s,1);return;
    }
    if(!s->spi_mode)return;
    uint8_t app=s->app_command;s->app_command=0;
    if(s->idle&&s->hz>FW_SD_INIT_HZ){reply(s,5);return;}
    switch(cmd) {
    case 8:
        reply(s,idle);s->reply[1]=0;s->reply[2]=0;s->reply[3]=1;s->reply[4]=0xaa;s->reply_len=5;break;
    case 55:s->app_command=1;reply(s,idle);break;
    case 41:
        if(!app||!(arg&0x40000000)){reply(s,(uint8_t)(idle|4));break;}
        s->idle=0;reply(s,0);break;
    case 58:
        reply(s,idle);s->reply[1]=s->idle?0:0xc0;s->reply[2]=0xff;s->reply[3]=0x80;s->reply[4]=0;s->reply_len=5;break;
    case 59:s->crc_enabled=(uint8_t)(arg&1);reply(s,idle);break;
    case 13:reply(s,idle);s->reply[1]=0;s->reply_len=2;break;
    case 17: {
        if(s->idle){reply(s,1);break;}
        if(arg>=s->sectors){reply(s,0x20);break;}
        reply(s,0);s->reply[1]=0xff;s->reply[2]=0xfe;
        memcpy(s->reply+3,s->image+(size_t)arg*FW_SD_SECTOR_BYTES,FW_SD_SECTOR_BYTES);
        uint16_t crc=fw_sd_crc16(s->reply+3,FW_SD_SECTOR_BYTES);
        if(s->corrupt_read_crc){crc^=1;s->corrupt_read_crc=0;}
        s->reply[515]=(uint8_t)(crc>>8);s->reply[516]=(uint8_t)crc;s->reply_len=517;s->reads++;break;
    }
    case 24:
        if(s->idle){reply(s,1);break;}
        if(arg>=s->sectors){reply(s,0x20);break;}
        reply(s,0);s->write_lba=arg;s->write_phase=1;s->write_fill=0;break;
    default:reply(s,(uint8_t)(idle|4));break;
    }
}
static uint8_t exchange(sd_spi_model_t *s,uint8_t tx) {
    if(!s->powered||!s->present)return 0xff;
    if(!s->selected){s->startup_clocks+=8;return 0xff;}
    if(s->reply_pos<s->reply_len)return s->reply[s->reply_pos++];
    if(s->busy_bytes) {
        if(!s->stuck_busy&&!--s->busy_bytes&&s->pending_commit) {
            memcpy(s->image+(size_t)s->write_lba*FW_SD_SECTOR_BYTES,s->write_data,FW_SD_SECTOR_BYTES);
            s->pending_commit=0;s->writes++;
        }
        return 0;
    }
    if(s->write_phase==1){if(tx==0xfe)s->write_phase=2;return 0xff;}
    if(s->write_phase==2) {
        s->write_data[s->write_fill++]=tx;
        if(s->write_fill==sizeof s->write_data) {
            s->write_phase=0;
            uint16_t crc=(uint16_t)((uint16_t)s->write_data[512]<<8|s->write_data[513]);
            if(s->crc_enabled&&crc!=fw_sd_crc16(s->write_data,512)){reply(s,0x0b);s->crc_errors++;}
            else if(s->write_protected)reply(s,0x0d);
            else {reply(s,5);s->busy_bytes=64;s->pending_commit=1;}
        }
        return 0xff;
    }
    if(s->command_fill||((tx&0xc0)==0x40)) {
        s->command[s->command_fill++]=tx;
        if(s->command_fill==6){s->command_fill=0;execute(s);}
    }
    return 0xff;
}
static fw_status_t transfer(void *ctx,const uint8_t *tx,uint8_t *rx,size_t n) {
    sd_spi_model_t *s=ctx;
    if(!s||!tx||!rx||!n||n>FW_SD_SECTOR_BYTES||!s->hz)return FW_E_ARG;
    s->bytes+=n;s->budget_us+=((uint64_t)n*8000000u+s->hz-1)/s->hz;
    for(size_t i=0;i<n;i++)rx[i]=exchange(s,tx[i]);
    return FW_OK;
}
static fw_status_t select_card(void *ctx,int selected) {
    sd_spi_model_t *s=ctx;if(!s||(selected!=0&&selected!=1))return FW_E_ARG;
    s->selected=(uint8_t)selected;
    if(!selected){s->command_fill=0;s->reply_pos=s->reply_len=0;s->write_phase=0;s->write_fill=0;}
    return FW_OK;
}
static fw_status_t clock_bus(void *ctx,uint32_t hz) {
    sd_spi_model_t *s=ctx;if(!s||!hz||hz>FW_SD_RUN_HZ)return FW_E_ARG;
    s->hz=hz;return FW_OK;
}
void sd_spi_model_init(sd_spi_model_t *s,uint8_t *image,uint32_t sectors) {
    memset(s,0,sizeof *s);s->image=image;s->sectors=sectors;s->powered=1;s->present=image&&sectors;
    s->idle=1;s->hz=FW_SD_INIT_HZ;
}
void sd_spi_model_power(sd_spi_model_t *s,int on) {
    if(!on&&s->pending_commit)s->aborted_writes++;
    s->powered=(uint8_t)(on!=0);s->selected=0;s->idle=1;s->spi_mode=0;s->crc_enabled=0;
    s->busy_bytes=s->reply_pos=s->reply_len=s->command_fill=s->startup_clocks=0;
    s->write_phase=s->pending_commit=0;
}
fw_spi_bus_t sd_spi_model_bus(sd_spi_model_t *s) {
    fw_spi_bus_t bus={s,transfer,select_card,clock_bus};return bus;
}
