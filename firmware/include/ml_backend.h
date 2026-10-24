#ifndef ML_BACKEND_H
#define ML_BACKEND_H
#include <stddef.h>
#include <stdint.h>
#include "fw_app.h"
#ifdef __cplusplus
extern "C" {
#define ML_ALIGNAS(n) alignas(n)
#else
#define ML_ALIGNAS(n) _Alignas(n)
#endif
#define ML_MAX_MODEL_BYTES 1000000u
#define ML_ARENA_BYTES 16384u
#define ML_RUNTIME_BYTES 4096u
#define ML_MAX_CLASSES 4u
typedef enum {
    ML_READY=0,ML_NO_MODEL=-1,ML_NOT_IMPLEMENTED=ML_NO_MODEL,
    ML_E_ARG=-2,ML_E_MODEL=-3,ML_E_ARENA=-4,ML_E_INPUT=-5,ML_E_INVOKE=-6
} ml_status_t;
typedef struct {
    uint32_t version,feature_set_version,n_features,n_classes,window_size;
    uint32_t output_severity_index,output_fault_index,model_crc32;
    size_t model_bytes;
    float fs_hz,min_rpm,max_rpm;
    float mean[FEATURES_COUNT],std[FEATURES_COUNT];
} ml_model_spec_t;
typedef struct {
    ML_ALIGNAS(16) uint8_t runtime[ML_RUNTIME_BYTES];
    ML_ALIGNAS(16) uint8_t arena[ML_ARENA_BYTES];
    ml_model_spec_t spec;ml_status_t status;
    size_t arena_used;uint64_t invocations,failures;
    float last_probabilities[ML_MAX_CLASSES],last_severity;
    uint8_t last_class,initialized;
} ml_context_t;
/* Zero-initialize each context before its first load. Model bytes remain in immutable aligned flash/storage for the context's
 * lifetime. One context/arena per node; no global interpreter or heap. */
ml_status_t ml_context_load(ml_context_t *,const void *,size_t,const ml_model_spec_t *);
void ml_context_unload(ml_context_t *);
ml_status_t ml_context_invoke(ml_context_t *,const float raw[FEATURES_COUNT],float fs_hz,float rpm);
fw_status_t ml_firmware_infer(void *,const float raw[FEATURES_COUNT],float fs_hz,float rpm,uint8_t *,float *,float probabilities[4],uint32_t *n_classes);
/* Deprecated baseline API has no manifest/context and cannot activate a model. */
ml_status_t ml_init(void);
ml_status_t ml_load(const void *,size_t);
ml_status_t ml_invoke(const float *,float *);
ml_status_t ml_status(void);
#ifdef __cplusplus
}
#endif
#undef ML_ALIGNAS
#endif
