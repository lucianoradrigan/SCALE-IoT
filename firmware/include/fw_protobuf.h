#ifndef FW_PROTOBUF_H
#define FW_PROTOBUF_H
#include "bmi270_min.h"
#include "mcu_policy.h"
#define FW_DEVICE_ID_MAX 63u
#define FW_PROTOBUF_MAX 256u
#define FW_PROTO_FEATURES_MAX 32u /* InferResult.features bound; 20 used by the DSP. */
#define FW_WIRE_PROTOBUF 0u
#define FW_WIRE_LEGACY 1u
typedef struct {
    fw_mcu_policy_t policy;uint32_t policy_version;uint8_t has_policy;
    char id_device[FW_DEVICE_ID_MAX+1];
    uint32_t config_version,protocol_conf,acc_sampling,gyro_sensibility;
    uint32_t send_interval_s,sleep_time_s,sleep_window_size,time_client;
    uint32_t model_version,infer_source;
} fw_proto_config_t;
/* Standalone protobuf encoding, no SDK, heap, transport or Python. */
fw_status_t fw_proto_data2(const char *identity,const bmi270_sample_t *sample,
    uint32_t version,uint32_t epoch_s,uint8_t *out,size_t capacity,size_t *length);
fw_status_t fw_proto_config_ack(const char *identity,uint32_t requested_version,
    int applied,uint32_t epoch_s,uint8_t *out,size_t capacity,size_t *length);
fw_status_t fw_proto_config_ack_active(const char *identity,uint32_t requested_version,
    int applied,uint32_t epoch_s,uint32_t model_version,uint8_t *out,size_t capacity,size_t *length);
fw_status_t fw_proto_config_encode(const fw_proto_config_t *,uint8_t *,size_t,size_t *);
fw_status_t fw_proto_config_ack_policy(const char *,uint32_t,int,uint32_t,uint32_t,
    uint32_t,const fw_mcu_policy_t *,uint8_t *,size_t,size_t *);
fw_status_t fw_proto_config_decode(fw_proto_config_t *config,const uint8_t *bytes,size_t length);
/* InferResult (0x07 + protobuf). features/feature_us/inference_us are fields
 * 12/8/9 of the original schema: features may be NULL when n_features==0;
 * timings are measured device microseconds (0 = not measured, omitted). */
fw_status_t fw_proto_infer_result(const char *identity,uint32_t model_version,uint32_t config_version,
    uint32_t epoch_s,uint8_t fault,float severity,const float *probabilities,uint32_t n_classes,
    const float *features,uint32_t n_features,uint32_t feature_us,uint32_t inference_us,
    uint8_t *out,size_t capacity,size_t *length);
int fw_proto_identity_valid(const char *identity);
#endif
