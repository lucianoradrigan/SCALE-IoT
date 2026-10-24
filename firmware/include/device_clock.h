#ifndef FW_DEVICE_CLOCK_H
#define FW_DEVICE_CLOCK_H
#include <stdint.h>
typedef struct { uint64_t anchor_us; uint32_t epoch_s; uint8_t synchronized; } fw_clock_t;
void fw_clock_sync(fw_clock_t *clock,uint32_t epoch_s,uint64_t now_us,int retained);
uint32_t fw_clock_epoch(const fw_clock_t *clock,uint64_t now_us);
#endif
