#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "fw_app.h"
#include "fw_packets.h"
#include "mock_hal.h"
static fw_app_t app; /* avoid deep stack on embedded-like build */
static const fw_config_t cfg={.wire_format=FW_WIRE_LEGACY,.node_id=27,.acc_range_g=8,.gyr_range_dps=500,
                               .fs_hz=400.0f,.rpm=1800.0f,.stream_samples=1,.infer=0};
static int closef(float a,float b,float eps){return fabsf(a-b)<eps;}
int main(void){
    mock_reset();
    assert(fw_crc16((const uint8_t*)"123456789",9)==0x29B1u);
    bmi270_dev_t dev={0};bmi270_sample_t x,y;
    mock_chip_id=0x00;
    assert(bmi270_min_init(&dev,8,500)==FW_E_ID);
    mock_chip_id=0x24;
    mock_initialization_success=0;
    assert(bmi270_min_init(&dev,8,500)==FW_E_INIT);
    mock_initialization_success=1;
    assert(bmi270_min_init(&dev,3,500)==FW_E_ARG);
    assert(bmi270_min_init(&dev,8,500)==FW_OK);
    memset(&x,0xA5,sizeof(x));y=x;
    mock_no_data_once=1;
    assert(bmi270_min_read(&dev,&x)==FW_NO_DATA);
    assert(memcmp(&x,&y,sizeof(x))==0);
    mock_next_sample(-16384,8192,0,16384,0,-8192);
    mock_fail_data_on_read=1;
    assert(bmi270_min_read(&dev,&x)==FW_E_IO);
    assert(memcmp(&x,&y,sizeof(x))==0);
    assert(bmi270_min_read(&dev,&x)==FW_OK);
    assert(closef(x.acc_ms2[0],-4*9.80665f,0.001f));
    assert(closef(x.gyr_rads[0],250.0f*0.0174532925f,0.001f));
    mock_reset();assert(fw_app_init(&app,&cfg)==FW_OK);
    /* An absent sample must NOT advance the window or send a packet. */
    mock_no_data_once=1;
    assert(fw_app_step(&app)==FW_NO_DATA);
    assert(app.window_fill==0 && mock_packet_count==0);
    for(int i=0;i<2048;i++){
        /* Deterministic sine signal, 8 g configured, int16 conversions. */
        float v=0.18f*sinf((float)i*2.0f*3.141592653589793f*16.0f/2048.0f);
        mock_next_sample((int16_t)lrintf(v*32768.0f),0,0,0,0,0);
        assert(fw_app_step(&app)==FW_OK);
    }
    assert(app.window_fill==0 && app.emitted_windows==1);
    assert(mock_sample_packets==2048 && mock_features_packets==1 && mock_infer_packets==0);
    assert(mock_last_packet[2]==FW_TYPE_FEATURES && mock_last_packet_len==98);
    assert(mock_last_packet[4]==27 && mock_last_packet[5]==0);
    assert(closef(app.features[0],0.18f*8.0f*9.80665f/sqrtf(2.0f),0.01f));
    assert(app.i2c_failures==0 && app.no_data==1);
    float out[FEATURES_COUNT]={0};
    assert(features_extract_raw(&app.dsp,app.window,2047,bmi270_min_acc_ms2_per_lsb(&app.imu),400.0f,1800.0f,out)==-1);
    printf("PASS: CRC, chip ID, init, DRDY, I2C fault, conversion, 2048-window DSP, sample and feature frames\n");
    printf("samples=%u features=%u features_RMS=%.5f m/s2\n",
        mock_sample_packets,mock_features_packets,app.features[0]);
    return 0;
}
