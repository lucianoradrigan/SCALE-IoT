#ifndef NEBULA_FW_SD_SPOOL_H
#define NEBULA_FW_SD_SPOOL_H
#include "fw_sd_record.h"
/* Two alternating CRC metadata sectors, followed by a bounded record ring.
 * Caller supplies an explicitly reserved region; formatting is never implicit. */
typedef struct {
    fw_sd_spi_t *sd;uint32_t sectors,node_id,head,tail;
    uint64_t generation;uint8_t mounted;
    uint32_t appended,retired,full_errors,io_errors;
} fw_sd_spool_t;
fw_status_t fw_sd_spool_format(fw_sd_spool_t *,fw_sd_spi_t *,uint32_t sectors,uint32_t node);
fw_status_t fw_sd_spool_mount(fw_sd_spool_t *,fw_sd_spi_t *,uint32_t sectors,uint32_t node);
uint32_t fw_sd_spool_count(const fw_sd_spool_t *);
fw_status_t fw_sd_spool_append(fw_sd_spool_t *,uint64_t time_us,const uint8_t *,size_t);
fw_status_t fw_sd_spool_peek(fw_sd_spool_t *,uint8_t *,size_t,size_t *);
fw_status_t fw_sd_spool_peek_time(fw_sd_spool_t *,uint8_t *,size_t,size_t *,uint64_t *capture_us);
fw_status_t fw_sd_spool_retire(fw_sd_spool_t *);
#endif
