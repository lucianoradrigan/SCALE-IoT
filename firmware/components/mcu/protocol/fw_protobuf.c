#include <limits.h>
#include <float.h>
#include <math.h>
#include <string.h>
#include "fw_protobuf.h"
#include "fw_proto_fields.h"
_Static_assert(FLT_RADIX==2&&FLT_MANT_DIG==24&&FLT_MAX_EXP==128,"protobuf requires IEEE binary32");
_Static_assert(sizeof(float)==4,"protobuf float requires binary32");
typedef struct { uint8_t bytes[FW_PROTOBUF_MAX];size_t n;int error; } writer_t;
static void byte(writer_t *w,uint8_t v) {
    if(w->n==sizeof w->bytes){w->error=1;return;}
    w->bytes[w->n++]=v;
}
static void varint(writer_t *w,uint64_t v) {
    while(v>=128){byte(w,(uint8_t)(v|128));v>>=7;}byte(w,(uint8_t)v);
}
static void integer(writer_t *w,unsigned field,uint32_t v) {
    if(v){varint(w,(uint64_t)field<<3);varint(w,v);}
}
static void real(writer_t *w,unsigned field,float f) {
    if(f!=0){uint32_t bits;memcpy(&bits,&f,4);varint(w,((uint64_t)field<<3)|5);
        for(unsigned i=0;i<4;i++)byte(w,(uint8_t)(bits>>(8*i)));}
}
int fw_proto_identity_valid(const char *id) {
    if(!id)return 0;
    for(size_t i=0;i<=FW_DEVICE_ID_MAX;i++) {
        unsigned char c=(unsigned char)id[i];
        if(!c)return i!=0;
        if(c<33||c>126||c=='/'||c=='+'||c=='#')return 0;
    }
    return 0;
}
static void identity(writer_t *w,unsigned field,const char *id) {
    size_t n=strlen(id);varint(w,((uint64_t)field<<3)|2);varint(w,n);
    for(size_t i=0;i<n;i++)byte(w,(uint8_t)id[i]);
}
static fw_status_t finish(writer_t *w,uint8_t *out,size_t cap,size_t *len) {
    if(w->error||w->n>cap)return FW_E_OVERFLOW;
    memcpy(out,w->bytes,w->n);*len=w->n;return FW_OK;
}
fw_status_t fw_proto_data2(const char *id,const bmi270_sample_t *s,uint32_t version,
    uint32_t epoch,uint8_t *out,size_t cap,size_t *len) {
    if(!s||!out||!len||!fw_proto_identity_valid(id)||version>INT32_MAX)return FW_E_ARG;
    for(unsigned i=0;i<3;i++)if(!isfinite(s->acc_ms2[i])||!isfinite(s->gyr_rads[i]))return FW_E_ARG;
    writer_t w={0};byte(&w,2); /* Original typed packet prefix, not a CRC envelope. */
    identity(&w,PB_DATA_2_ID_DEVICE,id);
    const unsigned acc[]={PB_DATA_2_ACC_X,PB_DATA_2_ACC_Y,PB_DATA_2_ACC_Z};
    const unsigned gyr[]={PB_DATA_2_GYR_X,PB_DATA_2_GYR_Y,PB_DATA_2_GYR_Z};
    for(unsigned i=0;i<3;i++)real(&w,acc[i],s->acc_ms2[i]);
    for(unsigned i=0;i<3;i++)real(&w,gyr[i],s->gyr_rads[i]);
    /* Absent BMM350 fields remain protobuf zero, as in the original fallback. */
    integer(&w,PB_DATA_2_CONFIG_VERSION_APPLIED,version);integer(&w,PB_DATA_2_TIME_CLIENT,epoch);
    return finish(&w,out,cap,len);
}
static void policy_body(writer_t *w,const fw_mcu_policy_t *p,uint32_t version) {
    integer(w,PB_MCUPOLICY_VERSION,version);
    integer(w,PB_MCUPOLICY_TELEMETRY,(uint32_t)p->telemetry);
    integer(w,PB_MCUPOLICY_OPERATION,(uint32_t)p->operation);
    integer(w,PB_MCUPOLICY_CYCLES_PER_WAKE,p->cycles_per_wake);
    integer(w,PB_MCUPOLICY_SLEEP_TIME_S,p->sleep_time_s);
    integer(w,PB_MCUPOLICY_MAX_AWAKE_MS,p->max_awake_ms);
    integer(w,PB_MCUPOLICY_INFERENCE_EVERY_WINDOWS,p->inference_every_windows);
    integer(w,PB_MCUPOLICY_INFERENCE_INTERVAL_MS,p->inference_interval_ms);
    integer(w,PB_MCUPOLICY_PUBLISH_FEATURES,p->publish_features);
    integer(w,PB_MCUPOLICY_COMMUNICATION,(uint32_t)p->communication);
    integer(w,PB_MCUPOLICY_UPLOAD_INTERVAL_MS,p->upload_interval_ms);
    integer(w,PB_MCUPOLICY_UPLOAD_WINDOW_MS,p->upload_window_ms);
    integer(w,PB_MCUPOLICY_UPLOAD_MAX_RECORDS,p->upload_max_records);
    integer(w,PB_MCUPOLICY_UPLOAD_THRESHOLD_RECORDS,p->upload_threshold_records);
}
static void policy_message(writer_t *w,unsigned field,const fw_mcu_policy_t *p,uint32_t version) {
    writer_t nested={0};policy_body(&nested,p,version);
    if(nested.error){w->error=1;return;}
    varint(w,((uint64_t)field<<3)|2);varint(w,nested.n);
    for(size_t i=0;i<nested.n;i++)byte(w,nested.bytes[i]);
}
fw_status_t fw_proto_config_encode(const fw_proto_config_t *c,uint8_t *out,size_t cap,size_t *len) {
    if(!c||!out||!len||!fw_proto_identity_valid(c->id_device))return FW_E_ARG;
    writer_t w={0};identity(&w,PB_CONFIG_ID_DEVICE,c->id_device);
    integer(&w,PB_CONFIG_CONFIG_VERSION,c->config_version);integer(&w,PB_CONFIG_PROTOCOL_CONF,c->protocol_conf);
    integer(&w,PB_CONFIG_ACC_SAMPLING,c->acc_sampling);integer(&w,PB_CONFIG_GYRO_SENSIBILITY,c->gyro_sensibility);
    integer(&w,PB_CONFIG_SEND_INTERVAL_S,c->send_interval_s);integer(&w,PB_CONFIG_SLEEP_TIME_S,c->sleep_time_s);
    integer(&w,PB_CONFIG_SLEEP_WINDOW_SIZE,c->sleep_window_size);integer(&w,PB_CONFIG_TIME_CLIENT,c->time_client);
    integer(&w,PB_CONFIG_MODEL_VERSION,c->model_version);integer(&w,PB_CONFIG_INFER_SOURCE,c->infer_source);
    if(c->has_policy)policy_message(&w,PB_CONFIG_MCU_POLICY,&c->policy,c->policy_version);
    return finish(&w,out,cap,len);
}
fw_status_t fw_proto_config_ack_policy(const char *id,uint32_t requested,int applied,
    uint32_t epoch,uint32_t model,uint32_t active,const fw_mcu_policy_t *policy,
    uint8_t *out,size_t cap,size_t *len) {
    if(!out||!len||!policy||!fw_proto_identity_valid(id)||requested>INT32_MAX||model>INT32_MAX)return FW_E_ARG;
    writer_t w={0};identity(&w,PB_CONFIGACK_ID_DEVICE,id);
    integer(&w,PB_CONFIGACK_CONFIG_VERSION,requested);integer(&w,PB_CONFIGACK_APPLIED,applied!=0);
    integer(&w,PB_CONFIGACK_TIME_CLIENT,epoch);integer(&w,PB_CONFIGACK_MODEL_VERSION_ACTIVE,model);
    policy_message(&w,PB_CONFIGACK_MCU_POLICY_ACTIVE,policy,policy->communication==FW_COMM_LIVE?1:2);
    integer(&w,PB_CONFIGACK_CONFIG_VERSION_ACTIVE,active);
    integer(&w,PB_CONFIGACK_POLICY_SUPPORTED_VERSION,2);
    return finish(&w,out,cap,len);
}
fw_status_t fw_proto_config_ack_active(const char *id,uint32_t requested,int applied,
    uint32_t epoch,uint32_t active,uint8_t *out,size_t cap,size_t *len) {
    if(!out||!len||!fw_proto_identity_valid(id)||requested>INT32_MAX||active>INT32_MAX)return FW_E_ARG;
    writer_t w={0};identity(&w,PB_CONFIGACK_ID_DEVICE,id);
    integer(&w,PB_CONFIGACK_CONFIG_VERSION,requested);integer(&w,PB_CONFIGACK_APPLIED,applied!=0);
    integer(&w,PB_CONFIGACK_TIME_CLIENT,epoch);integer(&w,PB_CONFIGACK_MODEL_VERSION_ACTIVE,active);
    return finish(&w,out,cap,len);
}
static int read_varint(const uint8_t *b,size_t n,size_t *pos,uint64_t *out) {
    uint64_t v=0;
    for(unsigned i=0;i<10;i++) {
        if(*pos>=n)return 0;
        uint8_t c=b[(*pos)++];if(i==9&&c>1)return 0;
        v|=(uint64_t)(c&127)<<(7*i);
        if(!(c&128)){*out=v;return 1;}
    }
    return 0;
}
static int skip_field(const uint8_t *b,size_t n,size_t *pos,unsigned wire) {
    uint64_t v;
    if(wire==0)return read_varint(b,n,pos,&v);
    if(wire==1||wire==5) {size_t size=wire==1?8:4;if(n-*pos<size)return 0;*pos+=size;return 1;}
    if(wire==2) {if(!read_varint(b,n,pos,&v)||v>n-*pos)return 0;*pos+=(size_t)v;return 1;}
    return 0;
}
static int policy_decode(fw_proto_config_t *c,const uint8_t *b,size_t n) {
    size_t pos=0;
    while(pos<n) {
        uint64_t key,v;if(!read_varint(b,n,&pos,&key)||!(key>>3)||key>>3>0x1fffffff)return 0;
        unsigned field=(unsigned)(key>>3),wire=(unsigned)(key&7);
        if(field>14) {if(!skip_field(b,n,&pos,wire))return 0;continue;}
        if(wire||!read_varint(b,n,&pos,&v)||v>UINT32_MAX)return 0;
        switch(field) {
        case PB_MCUPOLICY_VERSION:c->policy_version=(uint32_t)v;break;
        case PB_MCUPOLICY_TELEMETRY:if(v>FW_TELEMETRY_BOTH)return 0;c->policy.telemetry=(fw_telemetry_t)v;break;
        case PB_MCUPOLICY_OPERATION:if(v>FW_RUN_DUTY_CYCLED)return 0;c->policy.operation=(fw_run_mode_t)v;break;
        case PB_MCUPOLICY_CYCLES_PER_WAKE:c->policy.cycles_per_wake=(uint32_t)v;break;
        case PB_MCUPOLICY_SLEEP_TIME_S:c->policy.sleep_time_s=(uint32_t)v;break;
        case PB_MCUPOLICY_MAX_AWAKE_MS:c->policy.max_awake_ms=(uint32_t)v;break;
        case PB_MCUPOLICY_INFERENCE_EVERY_WINDOWS:c->policy.inference_every_windows=(uint32_t)v;break;
        case PB_MCUPOLICY_INFERENCE_INTERVAL_MS:c->policy.inference_interval_ms=(uint32_t)v;break;
        case PB_MCUPOLICY_PUBLISH_FEATURES:if(v>1)return 0;c->policy.publish_features=(uint8_t)v;break;
        case PB_MCUPOLICY_COMMUNICATION:if(v>FW_COMM_STORE_FORWARD)return 0;c->policy.communication=(fw_comm_mode_t)v;break;
        case PB_MCUPOLICY_UPLOAD_INTERVAL_MS:c->policy.upload_interval_ms=(uint32_t)v;break;
        case PB_MCUPOLICY_UPLOAD_WINDOW_MS:c->policy.upload_window_ms=(uint32_t)v;break;
        case PB_MCUPOLICY_UPLOAD_MAX_RECORDS:c->policy.upload_max_records=(uint32_t)v;break;
        case PB_MCUPOLICY_UPLOAD_THRESHOLD_RECORDS:c->policy.upload_threshold_records=(uint32_t)v;break;
        default:return 0;
        }
    }
    return 1;
}
fw_status_t fw_proto_config_decode(fw_proto_config_t *out,const uint8_t *b,size_t n) {
    if(!out||!b||!n||n>512)return FW_E_ARG;
    fw_proto_config_t c={0};size_t pos=0;
    while(pos<n) {
        uint64_t key,v;if(!read_varint(b,n,&pos,&key)||!(key>>3)||key>>3>0x1fffffff)return FW_E_ARG;
        unsigned field=(unsigned)(key>>3),wire=(unsigned)(key&7);
        uint32_t *target=0;int signed_field=0;
        switch(field) {
        case PB_CONFIG_CONFIG_VERSION:target=&c.config_version;signed_field=1;break;
        case PB_CONFIG_PROTOCOL_CONF:target=&c.protocol_conf;signed_field=1;break;
        case PB_CONFIG_ACC_SAMPLING:target=&c.acc_sampling;signed_field=1;break;
        case PB_CONFIG_GYRO_SENSIBILITY:target=&c.gyro_sensibility;signed_field=1;break;
        case PB_CONFIG_SEND_INTERVAL_S:target=&c.send_interval_s;break;
        case PB_CONFIG_SLEEP_TIME_S:target=&c.sleep_time_s;break;
        case PB_CONFIG_SLEEP_WINDOW_SIZE:target=&c.sleep_window_size;signed_field=1;break;
        case PB_CONFIG_TIME_CLIENT:target=&c.time_client;break;
        case PB_CONFIG_MODEL_VERSION:target=&c.model_version;signed_field=1;break;
        case PB_CONFIG_INFER_SOURCE:target=&c.infer_source;signed_field=1;break;
        default:break;
        }
        if(field==PB_CONFIG_MCU_POLICY) {
            if(c.has_policy||wire!=2||!read_varint(b,n,&pos,&v)||v>n-pos||
               !policy_decode(&c,b+pos,(size_t)v))return FW_E_ARG;
            c.has_policy=1;pos+=(size_t)v;continue;
        }
        if(target) {
            if(wire||!read_varint(b,n,&pos,&v)||v>UINT32_MAX||(signed_field&&v>INT32_MAX))return FW_E_ARG;
            *target=(uint32_t)v;continue;
        }
        if(field==PB_CONFIG_ID_DEVICE) {
            if(wire!=2||!read_varint(b,n,&pos,&v)||!v||v>FW_DEVICE_ID_MAX||v>n-pos)return FW_E_ARG;
            if(memchr(b+pos,0,(size_t)v))return FW_E_ARG;
            memcpy(c.id_device,b+pos,(size_t)v);c.id_device[v]=0;pos+=(size_t)v;continue;
        }
        /* Unknown optional network/environmental fields remain at the bridge. */
        if(wire==0){if(!read_varint(b,n,&pos,&v))return FW_E_ARG;}
        else if(wire==1||wire==5){size_t size=wire==1?8:4;if(n-pos<size)return FW_E_ARG;pos+=size;}
        else if(wire==2){if(!read_varint(b,n,&pos,&v)||v>n-pos)return FW_E_ARG;pos+=(size_t)v;}
        else return FW_E_ARG;
    }
    if(!fw_proto_identity_valid(c.id_device))return FW_E_ARG;
    *out=c;return FW_OK;
}

static void packed_floats(writer_t *w,unsigned field,const float *v,uint32_t n) {
    varint(w,((uint64_t)field<<3)|2);varint(w,(uint64_t)n*4);
    for(uint32_t i=0;i<n;i++){uint32_t bits;memcpy(&bits,&v[i],4);for(unsigned k=0;k<4;k++)byte(w,(uint8_t)(bits>>(8*k)));}
}
fw_status_t fw_proto_infer_result(const char *id,uint32_t model,uint32_t config,uint32_t epoch,
    uint8_t fault,float severity,const float *probs,uint32_t classes,
    const float *features,uint32_t n_features,uint32_t feature_us,uint32_t inference_us,
    uint8_t *out,size_t cap,size_t *len) {
    if(!out||!len||!probs||!fw_proto_identity_valid(id)||model>INT32_MAX||config>INT32_MAX||
       classes<2||classes>4||fault>=classes||!isfinite(severity)||severity<0||severity>1||
       (n_features&&!features)||n_features>FW_PROTO_FEATURES_MAX)return FW_E_ARG;
    for(unsigned i=0;i<classes;i++)if(!isfinite(probs[i])||probs[i]<0||probs[i]>1)return FW_E_ARG;
    for(unsigned i=0;i<n_features;i++)if(!isfinite(features[i]))return FW_E_ARG;
    writer_t w={0};byte(&w,7);identity(&w,PB_INFERRESULT_ID_DEVICE,id);
    integer(&w,PB_INFERRESULT_MODEL_VERSION,model);real(&w,PB_INFERRESULT_SEVERITY,severity);
    /* Packed repeated float, including exact zeros, preserves class order. */
    packed_floats(&w,PB_INFERRESULT_PROBS,probs,classes);
    integer(&w,PB_INFERRESULT_PRED_FAULT,fault);
    integer(&w,PB_INFERRESULT_FEATURE_US,feature_us);integer(&w,PB_INFERRESULT_INFERENCE_US,inference_us);
    integer(&w,PB_INFERRESULT_CONFIG_VERSION_APPLIED,config);
    integer(&w,PB_INFERRESULT_TIME_CLIENT,epoch);
    /* Device-computed DSP features in extraction order, for comparison with Python. */
    if(n_features)packed_floats(&w,PB_INFERRESULT_FEATURES,features,n_features);
    integer(&w,PB_INFERRESULT_INPUT_KIND,2);
    return finish(&w,out,cap,len);
}

fw_status_t fw_proto_config_ack(const char *id,uint32_t requested,int applied,
    uint32_t epoch,uint8_t *out,size_t cap,size_t *len) {
    return fw_proto_config_ack_active(id,requested,applied,epoch,0,out,cap,len);
}
