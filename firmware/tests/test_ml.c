#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fleet.h"
#include "mcu_controller.h"
#include "trained_model.h"
#include "inertial_training_profiles.h"
static ml_context_t contexts[3];
static fleet_t fleet;
static _Alignas(16) uint8_t corrupt[1000000];
static void holdout(void) {
    ml_context_t *c=&contexts[0];
    assert(nebula_model_size<ML_MAX_MODEL_BYTES);
    ml_status_t st=ml_context_load(c,nebula_model_data,nebula_model_size,&nebula_model_spec);
    if(st!=ML_READY)fprintf(stderr,"load failed: %d\n",st);
    assert(st==ML_READY);
    assert(c->arena_used>0&&c->arena_used<=ML_ARENA_BYTES);
    FILE *in=fopen("ml/artifacts/holdout.csv","r");assert(in);char line[4096];assert(fgets(line,sizeof line,in));
    unsigned total=0,correct=0;float max_prob_error=0,max_severity_error=0;double mae=0;
    while(fgets(line,sizeof line,in)) {
        float v[27];unsigned k=0;char *s=strtok(line,",");
        while(s&&k<27){char *end;v[k++]=strtof(s,&end);assert(end!=s);s=strtok(NULL,",");}
        assert(k==27&&!s);assert(ml_context_invoke(c,v+3,1600,v[2])==ML_READY);
        correct+=c->last_class==(unsigned)v[0];total++;
        float error=fabsf(c->last_severity-v[23]);if(error>max_severity_error)max_severity_error=error;
        mae+=fabsf(c->last_severity-v[1]);
        for(unsigned i=0;i<3;i++){error=fabsf(c->last_probabilities[i]-v[24+i]);if(error>max_prob_error)max_prob_error=error;}
    }
    assert(!ferror(in)&&!fclose(in));assert(total==120&&correct==total);
    /* One quantization output step is allowed across runtime versions. */
    assert(max_prob_error<=1.0f/256+1e-6f&&max_severity_error<=1.0f/256+1e-6f);
    printf("PASS actual TensorFlow Lite Micro: %u/%u holdout; probability max_abs=%.9g severity max_abs=%.9g MAE=%.9g; model=%zu B arena_used=%zu B context=%zu B\n",
        correct,total,max_prob_error,max_severity_error,mae/total,nebula_model_size,c->arena_used,sizeof(*c));
    memcpy(corrupt,nebula_model_data,nebula_model_size);corrupt[nebula_model_size/2]^=1;
    assert(ml_context_load(c,corrupt,nebula_model_size,&nebula_model_spec)==ML_E_MODEL&&c->status==ML_READY);
    assert(ml_context_load(c,nebula_model_data,ML_MAX_MODEL_BYTES+1,&nebula_model_spec)==ML_E_ARG);
    float input[20]={0};input[0]=NAN;
    assert(ml_context_invoke(c,input,1600,1800)==ML_E_INPUT);input[0]=0;
    assert(ml_context_invoke(c,input,400,1800)==ML_E_INPUT);
    assert(ml_context_invoke(c,input,1600,3000)==ML_E_INPUT);
    ml_model_spec_t wrong=nebula_model_spec;wrong.feature_set_version++;
    assert(ml_context_load(c,nebula_model_data,nebula_model_size,&wrong)==ML_E_ARG);
    puts("PASS model size/integrity, finite input and sampling/feature contract rejection; failed preflight preserves active model");
}
static void live_nodes(void) {
    fleet_init(&fleet,3,42);assert(fleet_enable_network(&fleet,1)==FW_OK);
    float truth[3];
    for(unsigned i=0;i<3;i++) {
        ml_context_unload(&contexts[i]);
        assert(ml_context_load(&contexts[i],nebula_model_data,nebula_model_size,&nebula_model_spec)==ML_READY);
        host_node_t *n=&fleet.nodes[i];host_bind(n);
        inertial_config_t physical=inertial_training_config(1009+7919*(70+i),i,&truth[i]);
        assert(sensor_set_regressor(&n->sensor,&physical)==FW_OK);
        n->app.cfg.infer_with_context=ml_firmware_infer;n->app.cfg.infer_context=&contexts[i];n->app.cfg.model_version=1;
        fw_node_command_t command={0};
        command.sensor=(fw_control_cmd_t){1,16000,4000,8,500,4,0,1,(uint32_t)(physical.rotor_hz*60000),10};
        assert(fw_config_service_apply(&n->services,&n->app,&n->acquisition,&command,0)==FW_OK);
    }
    fleet_advance(&fleet,2700000);
    FILE *out=fopen("results/ml_live_features.csv","w");assert(out);
    fprintf(out,"node,label,severity,rpm");for(unsigned j=0;j<20;j++)fprintf(out,",f%u",j);fprintf(out,",p0,p1,p2\n");
    for(unsigned i=0;i<3;i++) {
        host_node_t *n=&fleet.nodes[i];ml_context_t *c=&contexts[i];
        if(n->app.inference_count<2||n->app.last_fault_class!=i)fprintf(stderr,"node=%u count=%u failures=%u class=%u target=%u\n",i,n->app.inference_count,n->app.inference_failures,n->app.last_fault_class,i);
        assert(n->app.inference_count==2&&!n->app.inference_failures&&c->invocations==2);
        assert(n->app.last_fault_class==i&&n->app.last_n_classes==3&&fabsf(n->app.last_severity-truth[i])<.25f);
        assert(n->last_inference.kind==FW_PAYLOAD_INFER_PROTOBUF&&n->last_inference.data[0]==7);
        assert(n->mqtt.pubacks>=2&&n->sensor.reads>=4096&&n->diagnostic_frames==2);
        char path[128];snprintf(path,sizeof path,"results/ml_node_%u_infer.pb",i+1);
        FILE *pb=fopen(path,"wb");assert(pb&&fwrite(n->last_inference.data,1,n->last_inference.len,pb)==n->last_inference.len&&!fclose(pb));
        fprintf(out,"%u,%u,%.9g,%.9g",i+1,i,c->last_severity,n->app.cfg.rpm);
        for(unsigned j=0;j<20;j++)fprintf(out,",%.9g",n->app.features[j]);
        for(unsigned j=0;j<3;j++)fprintf(out,",%.9g",c->last_probabilities[j]);
        fprintf(out,"\n");
        printf("PASS live node %u: physical C regressor -> signed binary BMI270/I2C -> actual DSP -> TFLM class=%u severity=%.6f -> MCU InferResult protobuf -> MQTT PUBACK; invokes=%llu\n",i+1,c->last_class,c->last_severity,(unsigned long long)c->invocations);
    }
    assert(!fclose(out));
    float preserved=contexts[0].last_severity;host_bind(&fleet.nodes[1]);
    assert(ml_context_invoke(&contexts[1],fleet.nodes[1].app.features,1600,fleet.nodes[1].app.cfg.rpm)==ML_READY);
    assert(contexts[0].last_severity==preserved&&contexts[0].invocations==2);
    puts("PASS shared immutable model with independent node interpreters/arenas and unchanged peer results");
    uint8_t config[]={0x0a,9,'v','i','r','t','u','a','l','-','1',0x10,2,0x18,4,0x20,0xc0,0x0c,0x28,0xf4,3,0x90,1,1,0x98,1,2};
    assert(gateway_protobuf_config(&fleet,0,config,sizeof config,0)==FW_OK);fleet_advance(&fleet,2720000);
    assert(fleet.nodes[0].app.cfg.config_version==2&&fleet.nodes[0].services.accepted==2);
    FILE *ack=fopen("results/ml_config_ack.pb","wb");frame_t *frame=&fleet.nodes[0].last_config_ack;
    assert(ack&&fwrite(frame->data,1,frame->len,ack)==frame->len&&!fclose(ack));
    config[12]=3;config[23]=2;
    assert(gateway_protobuf_config(&fleet,0,config,sizeof config,0)==FW_OK);fleet_advance(&fleet,2740000);
    assert(fleet.nodes[0].app.cfg.config_version==2&&fleet.nodes[0].app.cfg.model_version==1);
    ack=fopen("results/ml_config_reject.pb","wb");frame=&fleet.nodes[0].last_config_ack;
    assert(ack&&fwrite(frame->data,1,frame->len,ack)==frame->len&&!fclose(ack));
    puts("PASS local sensor-source INFER Config accepts resident model version and rejects unavailable version without replacing it");

}
static void coordinated_nodes(void) {
    for(unsigned duty=0;duty<2;duty++) {
        fleet_init(&fleet,3,789);assert(fleet_enable_network(&fleet,1)==FW_OK);
        for(unsigned i=0;i<3;i++) {
            host_node_t *n=&fleet.nodes[i];host_bind(n);float truth;
            inertial_config_t physical=inertial_training_config(1009+7919*(80+i),i,&truth);
            assert(sensor_set_regressor(&n->sensor,&physical)==FW_OK);
            n->app.cfg.infer_with_context=ml_firmware_infer;n->app.cfg.infer_context=&contexts[i];n->app.cfg.model_version=1;
            n->app.cfg.stream_samples=0;n->app.cfg.rpm=(float)(physical.rotor_hz*60);
            fw_proto_config_t command={0};
            (void)snprintf(command.id_device,sizeof command.id_device,"virtual-%u",i+1);
            command.config_version=1;command.acc_sampling=1600;command.gyro_sensibility=500;
            command.model_version=1;command.infer_source=2;command.has_policy=1;command.policy_version=1;command.send_interval_s=1;
            fw_mcu_policy_t policy={0};policy.telemetry=(fw_telemetry_t)(i+1);
            policy.operation=duty?FW_RUN_DUTY_CYCLED:FW_RUN_CONTINUOUS;
            policy.cycles_per_wake=1;policy.sleep_time_s=10;policy.max_awake_ms=5000;
            command.policy=policy;
            uint8_t wire[FW_PROTOBUF_MAX];size_t length=0;
            assert(fw_proto_config_encode(&command,wire,sizeof wire,&length)==FW_OK);
            assert(gateway_protobuf_config(&fleet,i,wire,length,1)==FW_OK);
        }
        fleet_advance(&fleet,duty?1600000:2800000);
        for(unsigned i=0;i<3;i++) {
            host_node_t *n=&fleet.nodes[i];
            assert(n->app.inference_count==(i==0?0u:duty?1u:2u));
            assert(n->app.has_sent_sample==(i!=1));
            assert(!n->app.inference_failures&&n->app.cfg.config_version==1&&n->last_config_ack.len);
            assert(n->services.power.state==(duty?FW_POWER_SLEEP:FW_POWER_ACTIVE));
            if(i)assert(n->mqtt.pubacks>0);
            if(duty)assert(n->app.controller.completed_cycles==1&&n->checkpoint_valid);
        }
    }
    puts("PASS retained protobuf policy -> MCU controller RAW/INFERENCE/BOTH with actual TFLM, QoS1 MQTT, continuous and duty-cycled sleep");
}
static void buffered_inference(void) {
    static uint8_t images[3][64*FW_SD_SECTOR_BYTES];
    fleet_init(&fleet,3,329);assert(fleet_enable_network(&fleet,1)==FW_OK);
    for(unsigned i=0;i<3;i++) {
        host_node_t *n=&fleet.nodes[i];host_bind(n);float truth;
        inertial_config_t physical=inertial_training_config(1009+7919*(90+i),i,&truth);
        assert(sensor_set_regressor(&n->sensor,&physical)==FW_OK);
        n->app.cfg.stream_samples=0;n->app.cfg.rpm=(float)(physical.rotor_hz*60);
        n->app.cfg.infer_with_context=ml_firmware_infer;n->app.cfg.infer_context=&contexts[i];n->app.cfg.model_version=1;
        memset(images[i],0xff,sizeof images[i]);
        assert(fleet_sd_attach(&fleet,i,images[i],64,0)==FW_OK);
        assert(fleet_sd_spool_enable(&fleet,i,1)==FW_OK);
        fw_proto_config_t c={0};snprintf(c.id_device,sizeof c.id_device,"virtual-%u",i+1);
        c.config_version=1;c.acc_sampling=1600;c.gyro_sensibility=500;c.send_interval_s=1;
        c.model_version=1;c.infer_source=2;c.has_policy=1;c.policy_version=2;
        c.policy.telemetry=(fw_telemetry_t)(i+1);c.policy.communication=FW_COMM_STORE_FORWARD;
        c.policy.upload_interval_ms=1500;c.policy.upload_window_ms=400;c.policy.upload_max_records=4;
        uint8_t wire[FW_PROTOBUF_MAX];size_t len=0;
        assert(fw_proto_config_encode(&c,wire,sizeof wire,&len)==FW_OK);
        assert(gateway_protobuf_config(&fleet,i,wire,len,1)==FW_OK);
    }
    fleet_advance(&fleet,6000000);
    for(unsigned i=0;i<3;i++) {
        host_node_t *n=&fleet.nodes[i];assert(n->app.cfg.config_version==1);
        assert(n->communication.delivered>0&&n->sd_card.writes>0&&n->link.state_us[FW_RADIO_SLEEP]>0);
        assert(n->app.inference_count==(i?4u:0u)&&!n->app.inference_failures&&!n->spool_errors);
        if(i)assert(n->last_inference.kind==FW_PAYLOAD_INFER_PROTOBUF);
    }
    puts("PASS actual TFLM RAW/INFERENCE/BOTH -> durable SD -> scheduled radio wake -> original protobuf MQTT/PUBACK with independent nodes");
}
static void concentrated_inference(void) {
    fleet_init(&fleet,3,752);assert(fleet_enable_network(&fleet,1)==FW_OK);
    assert(fleet_gateway_enable(&fleet,99)==FW_OK);
    for(unsigned i=0;i<3;i++) {
        host_node_t *n=&fleet.nodes[i];host_bind(n);float truth;
        inertial_config_t physical=inertial_training_config(1009+7919*(95+i),i,&truth);
        assert(sensor_set_regressor(&n->sensor,&physical)==FW_OK);
        n->app.cfg.infer_with_context=ml_firmware_infer;n->app.cfg.infer_context=&contexts[i];n->app.cfg.model_version=1;
        fw_node_command_t command={0};
        command.sensor=(fw_control_cmd_t){1,16000,4000,8,500,4,0,1,(uint32_t)(physical.rotor_hz*60000),1000};
        assert(fw_config_service_apply(&n->services,&n->app,&n->acquisition,&command,0)==FW_OK);
    }
    unsigned results=0;
    while(fleet.now<2700000) {
        fleet_advance(&fleet,fleet.now+1000);
        fw_bridge_message_t m;
        while(fw_fleet_gateway_peek(&fleet.gateway,&m)==FW_OK) {
            if(m.channel==FW_GATEWAY_INFER){assert(m.payload[0]==7);results++;}
            assert(fleet_gateway_confirm(&fleet,m.epoch,m.token)==FW_OK);
        }
    }
    assert(results==6);
    for(unsigned i=0;i<3;i++)assert(fleet.nodes[i].app.inference_count==2&&fleet.nodes[i].mqtt.pubacks>=2);
    puts("PASS actual three-node TFLM -> unchanged InferResult -> fair concentrator -> explicit upstream confirmation -> virtual PUBACK");
}
int main(void){setbuf(stdout,NULL);holdout();live_nodes();coordinated_nodes();buffered_inference();concentrated_inference();for(unsigned i=0;i<3;i++)ml_context_unload(&contexts[i]);return 0;}
