#include "fw_app.h"
#include "fw_control.h"
#include "fw_hal.h"
/* Requires RV32 BSP, linker/startup, libm, clocked MMIO and virtual BMI270. */
static fw_app_t app; /* not on CPU stack */
static fw_control_state_t control;
int main(void){
    const fw_config_t cfg={.node_id=1,.acc_range_g=8,.gyr_range_dps=500,
        .fs_hz=400.0f,.rpm=1800.0f,.stream_samples=1,.infer=0,
        .config_version=1,.device_id="virtual-1"};
    if(fw_app_init(&app,&cfg)!=FW_OK)for(;;){}
    uint32_t period=fw_app_sample_period_us(&app);
    uint32_t next=fw_time_us()+period;
    uint32_t next_control=fw_time_us();
    for(;;){
        uint32_t now=fw_time_us();
        if((int32_t)(now-next_control)>=0){
            (void)fw_control_poll_mmio(&control,&app);
            next_control=now+1000u; /* poll control mailbox once per 1ms */
            uint32_t new_period=fw_app_sample_period_us(&app);
            if(new_period!=period){period=new_period;next=now+period;}
        }
        if((int32_t)(now-next)>=0){
            /* Reads STATUS and burst data from the virtual sensor over I2C. */
            (void)fw_app_step(&app);
            next+=period;
            if((int32_t)(now-next)>((int32_t)(period*4u)))next=now+period;
        }
    }
}
