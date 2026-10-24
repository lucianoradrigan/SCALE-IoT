#include "fleet.h"
fw_status_t fleet_sd_attach(fleet_t *f,unsigned index,uint8_t *image,uint32_t sectors,int cut) {
    if(!f||index>=f->count||!image||!sectors||(cut!=0&&cut!=1))return FW_E_ARG;
    host_node_t *n=&f->nodes[index];
    if(n->sd_enabled||n->services.power.state!=FW_POWER_ACTIVE)return FW_E_UNAVAILABLE;
    sd_spi_model_init(&n->sd_card,image,sectors);fw_spi_bus_t bus=sd_spi_model_bus(&n->sd_card);
    n->sd_enabled=1;n->sd_power_cut_on_sleep=(uint8_t)cut;
    fw_status_t st=fw_sd_spi_init(&n->sd,&bus);if(st!=FW_OK)n->sd_init_errors++;
    return st;
}
fw_status_t host_sd_prepare_sleep(host_node_t *n) {
    if(!n->sd_enabled)return FW_OK;
    if(n->sd.ready) {
        fw_status_t st=fw_sd_spi_sync(&n->sd);if(st!=FW_OK)return st;
        n->sd.ready=0;
    }
    if(n->sd_power_cut_on_sleep)sd_spi_model_power(&n->sd_card,0);
    return FW_OK;
}
fw_status_t host_sd_wake(host_node_t *n) {
    if(!n->sd_enabled)return FW_OK;
    if(n->sd_power_cut_on_sleep)sd_spi_model_power(&n->sd_card,1);
    fw_status_t st=fw_sd_spi_init(&n->sd,&n->sd.bus);
    if(st!=FW_OK)n->sd_init_errors++;
    return st;
}
