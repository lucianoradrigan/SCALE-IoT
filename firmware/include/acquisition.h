#ifndef NEBULA_ACQUISITION_H
#define NEBULA_ACQUISITION_H
#include "fw_app.h"
/* sample_id and commit_us are captured sensor-monitor metadata, not invented
 * sensor registers. A target must implement this monitor before using fw_tick. */
typedef struct {
    uint64_t next_us,period_us,previous_id,previous_commit_us;
    uint64_t invalid_windows,overruns;
} fw_acquisition_t;
fw_status_t fw_tick(fw_app_t *app,fw_acquisition_t *state,uint64_t now_us,
                    uint64_t sample_id,uint64_t commit_us);
void fw_acquisition_reset(fw_acquisition_t *state,uint64_t next_us);
#endif
