#include "mcu_controller.h"
fw_status_t fw_mcu_policy_validate(const fw_config_t *c) {
    const fw_mcu_policy_t *p=&c->policy;
    if(p->telemetry<FW_TELEMETRY_LEGACY||p->telemetry>FW_TELEMETRY_BOTH||
       p->operation<FW_RUN_CONTINUOUS||p->operation>FW_RUN_DUTY_CYCLED||
       p->publish_features>1||p->inference_interval_ms>3600000u||
       p->inference_every_windows>1000000u)return FW_E_ARG;
    if(p->communication<FW_COMM_LIVE||p->communication>FW_COMM_STORE_FORWARD)return FW_E_ARG;
    if(p->communication!=FW_COMM_LIVE) {
        if(!c->storage_ready)return FW_E_UNAVAILABLE;
        if(p->telemetry==FW_TELEMETRY_LEGACY||p->operation!=FW_RUN_CONTINUOUS)return FW_E_ARG;
        if(p->communication==FW_COMM_STORE_FORWARD&&(!p->upload_interval_ms||p->upload_interval_ms>86400000u||
           !p->upload_window_ms||p->upload_window_ms>3600000u))return FW_E_ARG;
    }
    if(p->telemetry==FW_TELEMETRY_LEGACY)return FW_OK;
    if(p->telemetry!=FW_TELEMETRY_RAW &&
       ((!c->infer&&!c->infer_with_context)||c->features_mode==2))return FW_E_UNAVAILABLE;
    if(p->operation==FW_RUN_DUTY_CYCLED &&
       (!p->cycles_per_wake||p->cycles_per_wake>1000000u||
        !p->sleep_time_s||p->sleep_time_s>86400u||
        !p->max_awake_ms||p->max_awake_ms>86400000u))return FW_E_ARG;
    return FW_OK;
}
void fw_mcu_controller_poll(fw_app_t *app,fw_power_t *power,uint64_t now) {
    if(!app||!power||app->cfg.policy.telemetry==FW_TELEMETRY_LEGACY)return;
    fw_mcu_runtime_t *s=&app->controller;
    const fw_mcu_policy_t *p=&app->cfg.policy;
    if(power->state!=FW_POWER_ACTIVE)return;
    if(!s->initialized) {
        (void)fw_power_configure(power,p->operation==FW_RUN_DUTY_CYCLED?p->sleep_time_s:0,
                                 p->cycles_per_wake,now);
        s->initialized=1;s->awake_since_us=now;
    }
    if(p->operation==FW_RUN_CONTINUOUS)return;
    int timeout=now-s->awake_since_us>=(uint64_t)p->max_awake_ms*1000u;
    if(!timeout && s->completed_cycles<p->cycles_per_wake)return;
    if(timeout)s->awake_timeouts++;
    /* Stop producers before the existing transport drain and sleep lifecycle. */
    if(s->pending_len)s->abandoned_results++;
    s->pending_len=0;
    fw_power_transition(power,FW_POWER_DRAIN,now);
    power->deadline_us=now+power->timing.drain_timeout_us;
    power->notice_sent=0;power->notice_copies=0;power->notice_due_us=now;
}

void fw_mcu_publication(fw_app_t *app,int raw) {
    fw_mcu_runtime_t *s=&app->controller;
    fw_telemetry_t mode=app->cfg.policy.telemetry;
    if(raw)s->cycle_raw=1;else s->cycle_inference=1;
    if((mode==FW_TELEMETRY_RAW&&s->cycle_raw)||
       (mode==FW_TELEMETRY_INFERENCE&&s->cycle_inference)||
       (mode==FW_TELEMETRY_BOTH&&s->cycle_raw&&s->cycle_inference)) {
        s->completed_cycles++;s->cycle_raw=0;s->cycle_inference=0;
    }
}

fw_status_t fw_mcu_configure(fw_app_t *app,fw_services_t *services,fw_acquisition_t *acq,
    const fw_node_command_t *command,const fw_mcu_policy_t *policy,uint64_t now) {
    if(!app||!services||!acq||!command||!policy)return FW_E_ARG;
    if(command->sensor.version<app->cfg.config_version)return FW_E_VERSION;
    fw_config_t prospective=app->cfg;prospective.policy=*policy;
    prospective.features_mode=command->sensor.features_mode;
    fw_status_t st=fw_mcu_policy_validate(&prospective);if(st!=FW_OK)return st;
    fw_node_command_t normalized=*command;
    if(policy->telemetry!=FW_TELEMETRY_LEGACY) {
        normalized.sleep_time_s=policy->operation==FW_RUN_DUTY_CYCLED?policy->sleep_time_s:0;
        normalized.sleep_window_size=policy->cycles_per_wake;
    }
    if(command->sensor.version==app->cfg.config_version) {
        const fw_mcu_policy_t *old=&app->cfg.policy;
        int equal=old->communication==policy->communication&&old->upload_interval_ms==policy->upload_interval_ms&&
            old->upload_window_ms==policy->upload_window_ms&&old->upload_max_records==policy->upload_max_records&&
            old->upload_threshold_records==policy->upload_threshold_records&&old->telemetry==policy->telemetry&&old->operation==policy->operation&&
            old->cycles_per_wake==policy->cycles_per_wake&&old->sleep_time_s==policy->sleep_time_s&&
            old->max_awake_ms==policy->max_awake_ms&&old->inference_every_windows==policy->inference_every_windows&&
            old->inference_interval_ms==policy->inference_interval_ms&&old->publish_features==policy->publish_features;
        uint8_t expected[FW_NODE_COMMAND_SIZE],requested[FW_NODE_COMMAND_SIZE];
        fw_node_command_t compare=normalized;compare.time_client=0;compare.retained=1;
        if(!equal||!services->saved_valid||fw_node_command_encode(&compare,requested)!=FW_OK||
           fw_node_command_encode(&services->saved,expected)!=FW_OK)return FW_E_VERSION;
        for(unsigned i=0;i<FW_NODE_COMMAND_SIZE;i++)if(expected[i]!=requested[i])return FW_E_VERSION;
        return fw_config_service_apply(services,app,acq,&normalized,now);
    }
    fw_mcu_policy_t previous=app->cfg.policy;app->cfg.policy=*policy;
    st=fw_config_service_apply(services,app,acq,&normalized,now);
    if(st!=FW_OK)app->cfg.policy=previous;
    return st;
}

fw_status_t fw_mcu_step(fw_app_t *app,fw_power_t *power,uint64_t now) {
    if(!app||!power)return FW_E_ARG;
    fw_mcu_controller_poll(app,power,now);
    if(power->state!=FW_POWER_ACTIVE)return FW_NO_DATA;
    fw_status_t st=fw_app_step(app);
    fw_mcu_controller_poll(app,power,now);return st;
}
fw_status_t fw_mcu_tick(fw_app_t *app,fw_power_t *power,fw_acquisition_t *acq,
    uint64_t now,uint64_t id,uint64_t commit) {
    if(!app||!power||!acq)return FW_E_ARG;
    fw_mcu_controller_poll(app,power,now);
    if(power->state!=FW_POWER_ACTIVE)return FW_NO_DATA;
    fw_status_t st=fw_tick(app,acq,now,id,commit);
    fw_mcu_controller_poll(app,power,now);return st;
}
