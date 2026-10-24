/* Executable integration reference. Only the platform and upstream adapter
 * should change when connecting the portable components to real hardware. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fleet.h"
#include "trained_model.h"

#define CARD_SECTORS 128u
#define DEMO_EPOCH 1u
static fleet_t fleet;
static ml_context_t models[HOST_NODES];
static uint8_t cards[HOST_NODES][CARD_SECTORS * FW_SD_SECTOR_BYTES];
static uint64_t upstream[HOST_NODES][4];

static int check(fw_status_t status, const char *operation) {
    if (status == FW_OK) return 1;
    fprintf(stderr, "ERROR %s: status=%d\n", operation, (int)status);
    return 0;
}

/* Gateway-side policy example: serialization and routing are real; the MCU
 * applies the received Config and emits its own ConfigAck. */
static int configure_node(unsigned node, const char *mode, unsigned version) {
    fw_proto_config_t config = {0};
    snprintf(config.id_device, sizeof config.id_device, "virtual-%u", node + 1);
    config.config_version = version;
    config.acc_sampling = 1600;
    config.gyro_sensibility = 500;
    config.send_interval_s = 1; /* Publication interval, independent of ODR. */
    config.model_version = 1;
    config.infer_source = 2; /* Resident local model, not gateway inference. */
    config.has_policy = 1;
    config.policy_version = 2;
    config.policy.telemetry = FW_TELEMETRY_RAW;
    if (!strcmp(mode, "inference")) config.policy.telemetry = FW_TELEMETRY_INFERENCE;
    if (!strcmp(mode, "both")) config.policy.telemetry = FW_TELEMETRY_BOTH;
    config.policy.inference_every_windows = 1;
    if (!strcmp(mode, "sleep")) {
        config.policy.operation = FW_RUN_DUTY_CYCLED;
        config.policy.cycles_per_wake = 1;
        config.policy.sleep_time_s = 2;
        config.policy.max_awake_ms = 5000;
    }
    if (!strcmp(mode, "sd")) config.policy.communication = FW_COMM_SD_ONLY;
    if (!strcmp(mode, "store-forward")) {
        config.policy.communication = FW_COMM_STORE_FORWARD;
        config.policy.upload_interval_ms = 2000;
        config.policy.upload_window_ms = 1000;
        config.policy.upload_max_records = 8;
    }
    fw_bridge_message_t command = {0};
    command.type = FW_BRIDGE_CONFIG;
    command.epoch = DEMO_EPOCH;
    command.flags = 1; /* Retained delivery also reaches sleeping nodes. */
    strcpy(command.identity, config.id_device);
    size_t length = 0;
    if (!check(fw_proto_config_encode(&config, command.payload,
               sizeof command.payload, &length), "encode Config")) return 0;
    command.length = (uint16_t)length;
    return check(fleet_gateway_config(&fleet, &command), "route Config");
}

/* Deterministic upstream sink, NOT a real broker. Replace this adapter with
 * transport and call confirm only AFTER its actual upstream PUBACK. */
static int upstream_tick(int acknowledge) {
    fw_bridge_message_t message;
    fw_status_t status = fw_fleet_gateway_peek(&fleet.gateway, &message);
    if (status == FW_NO_DATA) return 1;
    if (!check(status, "peek concentrator")) return 0;
    if (!acknowledge) return 1; /* Keep lease: exercise bounded backpressure. */
    if (message.node >= fleet.count || message.channel > FW_GATEWAY_INFER) return 0;
    upstream[message.node][message.channel]++;
    return check(fleet_gateway_confirm(&fleet, message.epoch, message.token),
                 "confirm simulated upstream receipt");
}

static int initialize(unsigned nodes) {
    for (unsigned i = 0; i < HOST_NODES; i++) ml_context_unload(&models[i]);
    memset(upstream, 0, sizeof upstream);
    fleet_init(&fleet, nodes, 819);
    if (!check(fleet_enable_network(&fleet, 1), "enable virtual QoS1 network")) return 0;
    for (unsigned i = 0; i < nodes; i++) {
        host_node_t *node = &fleet.nodes[i];
        host_bind(node); /* Select this node's sensor, bus and clock HAL. */
        if (ml_context_load(&models[i], nebula_model_data, nebula_model_size,
                            &nebula_model_spec) != ML_READY) return 0;
        node->app.cfg.infer_with_context = ml_firmware_infer;
        node->app.cfg.infer_context = &models[i];
        node->app.cfg.model_version = 1;
        node->app.cfg.stream_samples = 0;
        memset(cards[i], 0xff, sizeof cards[i]);
        /* Explicit formatting of a PRIVATE disposable image. Never use this
         * format flag on an existing card containing data. */
        if (!check(fleet_sd_attach(&fleet, i, cards[i], CARD_SECTORS, 0), "attach SD") ||
            !check(fleet_sd_spool_enable(&fleet, i, 1), "format reserved SD")) return 0;
    }
    return check(fleet_gateway_enable(&fleet, DEMO_EPOCH), "enable concentrator");
}

static int run(const char *mode, unsigned nodes, unsigned seconds, int acknowledge) {
    if (!initialize(nodes)) return 0;
    for (unsigned i = 0; i < nodes; i++) if (!configure_node(i, mode, 1)) return 0;
    printf("\nMODE %s nodes=%u virtual_seconds=%u upstream_ack=%d\n", mode, nodes, seconds, acknowledge);
    /* Virtual time: no wall-clock sleeps. Each step advances the physical
     * regressor, sensor ODR, MCU acquisition/DSP, SPI SD and radio scheduler. */
    uint64_t end = (uint64_t)seconds * 1000000;
    while (fleet.now < end) {
        uint64_t next = fleet.now + 1000;
        fleet_advance(&fleet, next < end ? next : end);
        if (!upstream_tick(acknowledge)) return 0;
    }
    puts("node,cfg,reads,dsp_windows,inferences,sd_written,sd_pending,sd_retired,mcu_sleep_us,bmi_suspend_us,upstream_raw,upstream_infer,upstream_config_ack");
    for (unsigned i = 0; i < nodes; i++) {
        host_node_t *n = &fleet.nodes[i];
        printf("%u,%u,%llu,%u,%u,%u,%u,%u,%llu,%llu,%llu,%llu,%llu\n", i + 1,
            n->app.cfg.config_version, (unsigned long long)n->sensor.reads,
            n->app.emitted_windows, n->app.inference_count, n->spool.appended,
            fw_sd_spool_count(&n->spool), n->spool.retired,
            (unsigned long long)n->services.power.state_us[FW_POWER_SLEEP],
            (unsigned long long)n->sensor.power_state_us[BMI270_SENSOR_SUSPEND],
            (unsigned long long)upstream[i][FW_GATEWAY_DATA],
            (unsigned long long)upstream[i][FW_GATEWAY_INFER],
            (unsigned long long)upstream[i][FW_GATEWAY_ACK]);
        /* Runtime checks remain enabled in Release builds (no assert effects). */
        if (n->app.cfg.config_version != 1 || !n->sensor.reads) return 0;
        if (!acknowledge && n->spool.retired) return 0;
        if (acknowledge && !upstream[i][FW_GATEWAY_ACK]) return 0;
        if (!strcmp(mode, "inference") && upstream[i][FW_GATEWAY_DATA]) return 0;
        if ((!strcmp(mode, "inference") || !strcmp(mode, "both")) &&
            acknowledge && !upstream[i][FW_GATEWAY_INFER]) return 0;
        if ((!strcmp(mode, "raw") || !strcmp(mode, "both")) &&
            acknowledge && !upstream[i][FW_GATEWAY_DATA]) return 0;
        if ((!strcmp(mode, "inference") || !strcmp(mode, "both")) &&
            (!n->app.inference_count || n->app.inference_failures)) return 0;
        if ((!strcmp(mode, "sd") || !strcmp(mode, "store-forward")) && !n->spool.appended) return 0;
        if (!strcmp(mode, "sd") && (n->spool.retired || upstream[i][FW_GATEWAY_DATA])) return 0;
        if (!strcmp(mode, "store-forward") && acknowledge && !n->spool.retired) return 0;
        if (!strcmp(mode, "sleep") && (!n->services.power.state_us[FW_POWER_SLEEP] ||
            !n->sensor.power_state_us[BMI270_SENSOR_SUSPEND])) return 0;
    }
    puts("PASS integration scenario");
    return 1;
}

static int number(const char *text, unsigned min, unsigned max, unsigned *out) {
    char *end; unsigned long value = strtoul(text, &end, 10);
    if (!*text || *end || value < min || value > max) return 0;
    *out = (unsigned)value; return 1;
}
int main(int argc, char **argv) {
    const char *modes[] = {"raw", "inference", "both", "sd", "store-forward", "sleep"};
    const char *mode = argc > 1 ? argv[1] : "all";
    unsigned nodes = 2, seconds = 8;
    int acknowledge = 1;
    if (argc > 5 || (argc > 2 && !number(argv[2], 1, HOST_NODES, &nodes)) ||
        (argc > 3 && !number(argv[3], 8, 3600, &seconds)) ||
        (argc > 4 && strcmp(argv[4], "no-ack"))) goto usage;
    if (argc > 4) acknowledge = 0;
    if (!strcmp(mode, "all")) {
        for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++)
            if (!run(modes[i], nodes, seconds, acknowledge)) return 1;
    } else {
        unsigned i;
        for (i = 0; i < sizeof modes / sizeof modes[0]; i++) if (!strcmp(mode, modes[i])) break;
        if (i == sizeof modes / sizeof modes[0]) goto usage;
        if (!run(mode, nodes, seconds, acknowledge)) return 1;
    }
    for (unsigned i = 0; i < nodes; i++) ml_context_unload(&models[i]);
    return 0;
usage:
    fprintf(stderr, "Usage: %s [all|raw|inference|both|sd|store-forward|sleep] [nodes:1-%u] [virtual_seconds:8-3600] [no-ack]\n", argv[0], HOST_NODES);
    return 2;
}
