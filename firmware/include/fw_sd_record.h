#ifndef NEBULA_FW_SD_RECORD_H
#define NEBULA_FW_SD_RECORD_H
#include "fw_sd_spi.h"
#define FW_SD_RECORD_MAX 490u
/* One caller-selected sector per record, never automatic wrap or formatting.
 * Payload is the MCU's final typed protobuf bytes, not rebuilt by the card. */
fw_status_t fw_sd_record_store(fw_sd_spi_t *,uint32_t lba,uint32_t sequence,
    uint64_t time_us,const uint8_t *payload,size_t length);
fw_status_t fw_sd_record_load(fw_sd_spi_t *,uint32_t lba,uint32_t *sequence,
    uint64_t *time_us,uint8_t *payload,size_t capacity,size_t *length);
#endif
