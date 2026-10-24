#include <string.h>
#include "esp_cpu.h"
#include "sensor.h"
#include "bmi270_min.h"
#include "fw_packets.h"
#include "virtual_hal.h"
static sensor_t sensor;
static uint64_t virtual_us;
void esp32_virtual_reset(const inertial_config_t *physical) {
    sensor_init(&sensor,physical->seed);(void)sensor_set_regressor(&sensor,physical);virtual_us=0;
}
void esp32_virtual_advance(uint64_t now){sensor_advance(&sensor,now);virtual_us=now;}
uint64_t fw_time64_us(void){return virtual_us;}
uint32_t fw_time_us(void){return (uint32_t)virtual_us;}
uint32_t fw_cpu_cycles(void){return esp_cpu_get_cycle_count();}
fw_status_t fw_i2c_read(uint8_t addr,uint8_t reg,uint8_t *out,size_t len) {
    return addr==BMI270_ADDR?sensor_read(&sensor,reg,out,len):FW_E_IO;
}
fw_status_t fw_i2c_write(uint8_t addr,uint8_t reg,const uint8_t *bytes,size_t len) {
    return addr==BMI270_ADDR?sensor_write(&sensor,reg,bytes,len):FW_E_IO;
}
fw_status_t fw_send_bytes(const uint8_t *bytes,size_t len) {
    /* This target validates on-chip inference, not external radio transport.
     * Main logs actual outputs; network framing is verified by host tests. */
    return bytes&&len&&len<=FW_FRAME_MAX?FW_OK:FW_E_ARG;
}
