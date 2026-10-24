#ifndef INERTIAL_TRAINING_PROFILES_H
#define INERTIAL_TRAINING_PROFILES_H
#include "inertial_regressor.h"
#define INERTIAL_FIXTURE_CLASSES 3u
/* Synthetic fixture labels, not diagnoses of measured bearing faults. */
inertial_config_t inertial_training_config(uint32_t seed,unsigned label,float *severity);
const char *inertial_training_label(unsigned label);
#endif
