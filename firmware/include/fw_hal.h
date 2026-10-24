#ifndef FW_HAL_H
#define FW_HAL_H
#include <stddef.h>
#include <stdint.h>
/* Hardware abstraction contract: sync transactions; all functions are blocking
 * but bounded in the MMIO backend. Return errors without touching output. */
typedef enum {
    FW_OK = 0, FW_NO_DATA = 1,
    FW_E_ARG = -1, FW_E_IO = -2, FW_E_TIMEOUT = -3,
    FW_E_ID = -4, FW_E_INIT = -5, FW_E_OVERFLOW = -6,
    FW_E_VERSION = -7, FW_E_UNAVAILABLE = -8
} fw_status_t;
fw_status_t fw_i2c_read(uint8_t addr7, uint8_t reg, uint8_t *dst, size_t len);
fw_status_t fw_i2c_write(uint8_t addr7, uint8_t reg, const uint8_t *src, size_t len);
fw_status_t fw_send_bytes(const uint8_t *data, size_t len);
uint64_t fw_time64_us(void); /* Monotonic virtual microseconds. */
uint32_t fw_time_us(void);   /* 32-bit virtual time with wraparound */
uint32_t fw_cpu_cycles(void);/* free-running hardware counter; wraparound */
#endif
