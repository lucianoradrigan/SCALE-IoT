#ifndef NEBULA_MCU_POLICY_H
#define NEBULA_MCU_POLICY_H
#include <stdint.h>
/* Zero preserves the source firmware behavior for existing configurations. */
typedef enum { FW_TELEMETRY_LEGACY, FW_TELEMETRY_RAW,
    FW_TELEMETRY_INFERENCE, FW_TELEMETRY_BOTH } fw_telemetry_t;
typedef enum { FW_RUN_CONTINUOUS, FW_RUN_DUTY_CYCLED } fw_run_mode_t;
typedef enum { FW_COMM_LIVE, FW_COMM_SD_ONLY, FW_COMM_STORE_FORWARD } fw_comm_mode_t;
typedef struct {
    fw_comm_mode_t communication;
    uint32_t upload_interval_ms,upload_window_ms,upload_max_records,upload_threshold_records;
    fw_telemetry_t telemetry;
    fw_run_mode_t operation;
    uint32_t cycles_per_wake, sleep_time_s, max_awake_ms;
    uint32_t inference_every_windows; /* 0 or 1: every complete DSP window. */
    uint32_t inference_interval_ms; /* Minimum time between model invocations. */
    uint8_t publish_features; /* Optional local diagnostic frames. */
} fw_mcu_policy_t;
typedef struct {
    uint64_t awake_since_us, last_inference_us, retry_at_us;
    uint32_t completed_cycles, awake_timeouts, abandoned_results, pending_len;
    uint8_t initialized, inference_started, cycle_raw, cycle_inference;
    uint8_t pending[512]; /* Bounded inference publication; never fabricated. */
} fw_mcu_runtime_t;
#endif
