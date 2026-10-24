#ifndef ESP32_VIRTUAL_HAL_H
#define ESP32_VIRTUAL_HAL_H
#include "inertial_training_profiles.h"
void esp32_virtual_reset(const inertial_config_t *);
void esp32_virtual_advance(uint64_t);
#endif
