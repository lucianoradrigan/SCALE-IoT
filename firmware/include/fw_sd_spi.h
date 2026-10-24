#ifndef NEBULA_FW_SD_SPI_H
#define NEBULA_FW_SD_SPI_H
#include "fw_hal.h"
#define FW_SD_SECTOR_BYTES 512u
#define FW_SD_INIT_HZ 400000u
#define FW_SD_RUN_HZ 4000000u
#define FW_SD_POLL_BYTES 4096u
/* Full-duplex SPI mode 0, MSB first. selected=1 drives CS low. A board
 * adapter may use an I2C expander rather than a dedicated GPIO for CS. */
typedef struct {
    void *context;
    fw_status_t (*transfer)(void *,const uint8_t *,uint8_t *,size_t);
    fw_status_t (*select)(void *,int selected);
    fw_status_t (*clock)(void *,uint32_t hz);
} fw_spi_bus_t;
typedef struct {
    fw_spi_bus_t bus;
    uint32_t reads,writes,errors;
    uint8_t ready;
} fw_sd_spi_t;
uint8_t fw_sd_crc7(const uint8_t *,size_t);
uint16_t fw_sd_crc16(const uint8_t *,size_t);
fw_status_t fw_sd_spi_init(fw_sd_spi_t *,const fw_spi_bus_t *);
fw_status_t fw_sd_spi_read(fw_sd_spi_t *,uint32_t lba,uint8_t out[FW_SD_SECTOR_BYTES]);
fw_status_t fw_sd_spi_write(fw_sd_spi_t *,uint32_t lba,const uint8_t data[FW_SD_SECTOR_BYTES]);
fw_status_t fw_sd_spi_sync(fw_sd_spi_t *);
#endif
