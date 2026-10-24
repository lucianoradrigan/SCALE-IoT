#include <cmath>
#include <cstring>
#include <new>
#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"
#include "tensorflow/lite/schema/schema_generated.h"
#include "ml_backend.h"
namespace {
struct Runtime {
    tflite::MicroMutableOpResolver<5> resolver;
    alignas(tflite::MicroInterpreter) unsigned char interpreter[sizeof(tflite::MicroInterpreter)];
    tflite::MicroInterpreter *engine;
    Runtime():engine(nullptr) {}
};
static_assert(sizeof(Runtime)<=ML_RUNTIME_BYTES,"Increase explicit runtime storage");
uint32_t crc32(const uint8_t *p,size_t n) {
    uint32_t crc=0xffffffffu;
    for(size_t i=0;i<n;i++){crc^=p[i];for(unsigned b=0;b<8;b++)crc=(crc>>1)^(0xedb88320u&(0u-(crc&1)));}
    return ~crc;
}
bool shape(const TfLiteTensor *t,unsigned width) {
    return t&&t->type==kTfLiteFloat32&&t->dims&&t->dims->size==2&&t->dims->data[0]==1&&t->dims->data[1]==static_cast<int>(width);
}
Runtime *runtime(ml_context_t *c){return reinterpret_cast<Runtime *>(c->runtime);}
}
extern "C" void ml_context_unload(ml_context_t *c) {
    if(!c)return;
    if(c->initialized){Runtime *r=runtime(c);if(r->engine)r->engine->~MicroInterpreter();r->~Runtime();}
    c->initialized=0;c->status=ML_NO_MODEL;c->arena_used=0;
}
extern "C" ml_status_t ml_context_load(ml_context_t *c,const void *bytes,size_t n,const ml_model_spec_t *spec) {
    if(!c||!bytes||!spec||n<8||n>ML_MAX_MODEL_BYTES||reinterpret_cast<uintptr_t>(bytes)%16)return ML_E_ARG;
    if(spec->n_features!=FEATURES_COUNT||spec->feature_set_version!=FEATURES_SET_VERSION||spec->n_classes<2||
       spec->n_classes>ML_MAX_CLASSES||spec->window_size!=FEATURES_WINDOW_SIZE||spec->model_bytes!=n||
       spec->output_severity_index>=2||spec->output_fault_index>=2||spec->output_severity_index==spec->output_fault_index||
       !std::isfinite(spec->fs_hz)||spec->fs_hz<=0||!std::isfinite(spec->min_rpm)||!std::isfinite(spec->max_rpm)||
       spec->min_rpm>spec->max_rpm)return ML_E_ARG;
    for(unsigned i=0;i<20;i++)if(!std::isfinite(spec->mean[i])||!std::isfinite(spec->std[i])||spec->std[i]<=0)return ML_E_ARG;
    /* Verify size, integrity and FlatBuffer before any TFLM access. Failed
     * preflight leaves a previously active interpreter intact. */
    const auto *data=static_cast<const uint8_t *>(bytes);
    if(crc32(data,n)!=spec->model_crc32)return ML_E_MODEL;
    flatbuffers::Verifier verifier(data,n);
    if(!tflite::VerifyModelBuffer(verifier))return ML_E_MODEL;
    const tflite::Model *model=tflite::GetModel(data);
    if(model->version()!=TFLITE_SCHEMA_VERSION||!model->subgraphs()||model->subgraphs()->size()!=1)return ML_E_MODEL;
    ml_context_unload(c);c->spec=*spec;c->invocations=0;c->failures=0;
    Runtime *r=new(c->runtime) Runtime();c->initialized=1;
    if(r->resolver.AddFullyConnected()!=kTfLiteOk||r->resolver.AddLogistic()!=kTfLiteOk||r->resolver.AddSoftmax()!=kTfLiteOk||
       r->resolver.AddQuantize()!=kTfLiteOk||r->resolver.AddDequantize()!=kTfLiteOk){ml_context_unload(c);return c->status=ML_E_MODEL;}
    r->engine=new(r->interpreter) tflite::MicroInterpreter(model,r->resolver,c->arena,sizeof c->arena);
    if(r->engine->AllocateTensors()!=kTfLiteOk){ml_context_unload(c);return c->status=ML_E_ARENA;}
    if(r->engine->inputs_size()!=1||r->engine->outputs_size()!=2||!shape(r->engine->input(0),20)||
       !shape(r->engine->output(spec->output_severity_index),1)||!shape(r->engine->output(spec->output_fault_index),spec->n_classes)) {
        ml_context_unload(c);return c->status=ML_E_MODEL;
    }
    c->arena_used=r->engine->arena_used_bytes();return c->status=ML_READY;
}
extern "C" ml_status_t ml_context_invoke(ml_context_t *c,const float *raw,float fs,float rpm) {
    if(!c||!raw)return ML_E_ARG;
    if(!c->initialized||c->status!=ML_READY)return ML_NO_MODEL;
    if(!std::isfinite(fs)||!std::isfinite(rpm)||std::fabs(fs-c->spec.fs_hz)>.01f||rpm<c->spec.min_rpm||rpm>c->spec.max_rpm)return ML_E_INPUT;
    for(unsigned i=0;i<20;i++)if(!std::isfinite(raw[i]))return ML_E_INPUT;
    Runtime *r=runtime(c);float *input=r->engine->input(0)->data.f;
    for(unsigned i=0;i<20;i++){input[i]=(raw[i]-c->spec.mean[i])/c->spec.std[i];if(!std::isfinite(input[i]))return ML_E_INPUT;}
    if(r->engine->Invoke()!=kTfLiteOk){c->failures++;return ML_E_INVOKE;}
    float severity=r->engine->output(c->spec.output_severity_index)->data.f[0];
    const float *p=r->engine->output(c->spec.output_fault_index)->data.f;
    if(!std::isfinite(severity)||severity<0||severity>1){c->failures++;return ML_E_INVOKE;}
    unsigned best=0;float sum=0;
    for(unsigned i=0;i<c->spec.n_classes;i++) {
        if(!std::isfinite(p[i])||p[i]<0||p[i]>1){c->failures++;return ML_E_INVOKE;}
        sum+=p[i];if(p[i]>p[best])best=i;
    }
    if(std::fabs(sum-1.0f)>.02f){c->failures++;return ML_E_INVOKE;}
    std::memcpy(c->last_probabilities,p,c->spec.n_classes*sizeof(float));c->last_severity=severity;c->last_class=static_cast<uint8_t>(best);
    c->invocations++;return ML_READY;
}
extern "C" fw_status_t ml_firmware_infer(void *context,const float *raw,float fs,float rpm,uint8_t *fault,float *severity,float *probabilities,uint32_t *n_classes) {
    if(!fault||!severity||!probabilities||!n_classes)return FW_E_ARG;
    auto *c=static_cast<ml_context_t *>(context);ml_status_t st=ml_context_invoke(c,raw,fs,rpm);
    if(st!=ML_READY)return st==ML_E_INPUT?FW_E_ARG:st==ML_NO_MODEL?FW_E_UNAVAILABLE:FW_E_IO;
    *fault=c->last_class;*severity=c->last_severity;*n_classes=c->spec.n_classes;
    std::memcpy(probabilities,c->last_probabilities,c->spec.n_classes*sizeof(float));return FW_OK;
}
