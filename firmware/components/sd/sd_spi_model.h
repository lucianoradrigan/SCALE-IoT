#ifndef NEBULA_SD_SPI_MODEL_H
#define NEBULA_SD_SPI_MODEL_H
#include "fw_sd_spi.h"
/* Small finite test backing image with SDHC block-addressed wire semantics.
 * Not a capacity-compliant SDHC card and not a FAT filesystem. */
typedef struct {
    uint8_t *image;uint32_t sectors,hz,write_lba;
    uint8_t command[6],reply[520],write_data[514];
    unsigned command_fill,reply_pos,reply_len,write_fill,busy_bytes;
    uint8_t selected,powered,present,idle,spi_mode,crc_enabled,app_command;
    uint8_t write_phase,pending_commit,write_protected,stuck_busy,corrupt_read_crc;
    unsigned startup_clocks;
    uint64_t bytes,budget_us,commands[64],reads,writes,aborted_writes,crc_errors;
} sd_spi_model_t;
void sd_spi_model_init(sd_spi_model_t *,uint8_t *image,uint32_t sectors);
void sd_spi_model_power(sd_spi_model_t *,int on);
fw_spi_bus_t sd_spi_model_bus(sd_spi_model_t *);
#endif
