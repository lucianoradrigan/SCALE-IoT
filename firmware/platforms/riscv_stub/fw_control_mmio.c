#include "fw_control.h"
#include "mmio.h"
fw_status_t fw_control_poll_mmio(fw_control_state_t *state,fw_app_t *app){
    return fw_control_poll_regs(state,app,
        (volatile uint32_t *)(uintptr_t)(FW_MMIO_BASE+CONFIG_MAILBOX));
}
