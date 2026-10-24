#include "ml_backend.h"
/* Compatibility baseline: a manifest and private context are required.
 * The real TensorFlow Lite Micro API is implemented in ml_tflm.cc. */
ml_status_t ml_init(void){return ML_NO_MODEL;}
ml_status_t ml_load(const void *model,size_t len){(void)model;(void)len;return ML_E_ARG;}
ml_status_t ml_invoke(const float *features,float *output){(void)features;(void)output;return ML_NO_MODEL;}
ml_status_t ml_status(void){return ML_NO_MODEL;}
