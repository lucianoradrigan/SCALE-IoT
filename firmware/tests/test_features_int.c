#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fleet.h"
#include "bmi270_profile.h"
#include "inertial_training_profiles.h"
#include "../components/mcu/dsp/nebulaedge_cos_q31.h"
/* Integer node DSP (features_extract_raw) against the double reference
 * (features_extract_ctx): Q31 table, edge-case signals, every accelerometer
 * range, the API contract, and the committed training set ml/artifacts/dataset.csv
 * regenerated window by window. */
#define N FEATURES_WINDOW_SIZE
static features_context_t ref_ctx;
static features_raw_context_t raw_ctx;
static int16_t raw[N];
static float x[N];
static fleet_t fleet;

static float scale_for(uint16_t range_g) {
    bmi270_dev_t dev;memset(&dev,0,sizeof dev);dev.acc_range_g=range_g;
    return bmi270_min_acc_ms2_per_lsb(&dev);
}
/* Both DSPs on the same counts; returns the worst |ref-int| - (rtol*|ref| + atol). */
static double compare(uint16_t range_g,float rpm,float ref[FEATURES_COUNT],float got[FEATURES_COUNT]) {
    float s=scale_for(range_g);
    for(int i=0;i<N;i++)x[i]=(float)raw[i]*s;
    assert(features_extract_ctx(&ref_ctx,x,N,1600,rpm,ref)==0);
    assert(features_extract_raw(&raw_ctx,raw,N,s,1600,rpm,got)==0);
    double worst=-1;
    for(int i=0;i<FEATURES_COUNT;i++){
        double excess=fabs((double)ref[i]-got[i])-(2e-3*fabs(ref[i])+1e-6);
        if(excess>worst)worst=excess;
    }
    return worst;
}
static uint32_t lcg=12345u;
static int noise(int amplitude){lcg=lcg*1664525u+1013904223u;return (int)(lcg>>16)%(2*amplitude+1)-amplitude;}

static void table(void) {
    for(int i=0;i<FEATURES_COS_Q31_LEN;i++){
        double v=round(cos(2.0*3.14159265358979323846*i/N)*2147483648.0);
        if(v>2147483647.0)v=2147483647.0;
        assert(fabs(v-FEATURES_COS_Q31[i])<=1.0);
    }
    printf("PASS Q31 quarter-wave cosine table matches libm (%d entries, <=1 LSB)\n",FEATURES_COS_Q31_LEN);
}

static void edge_cases(void) {
    const char *name[]={"zeros","dc+100","noise+-1","noise+-3","saturated square","full-scale sine",
                        "offset+tiny noise","single impulse","negative full scale"};
    float ref[FEATURES_COUNT],got[FEATURES_COUNT];
    for(int t=0;t<9;t++){
        for(int i=0;i<N;i++){
            int v=0;
            switch(t){
            case 0:v=0;break;
            case 1:v=100;break;
            case 2:v=noise(1);break;
            case 3:v=noise(3);break;
            case 4:v=(i/37)%2?32767:-32768;break;
            case 5:v=(int)lrint(32767.0*sin(2*3.14159265358979323846*i*30.0/1600));break;
            case 6:v=2000+noise(1);break;
            case 7:v=i==1000?30000:0;break;
            case 8:v=-32768;break;
            }
            raw[i]=(int16_t)v;
        }
        double worst=compare(8,1800,ref,got);
        if(worst>0)printf("FAIL %s worst excess %.3g\n",name[t],worst);
        assert(worst<=0);
    }
    for(int i=0;i<N;i++)raw[i]=0;
    compare(8,1800,ref,got);
    for(int i=0;i<FEATURES_COUNT;i++)assert(got[i]==ref[i]);   /* silence: exact */
    printf("PASS integer DSP edge cases vs double reference: 9 signals incl. silence, DC, +-1 LSB noise, saturation, impulse\n");
}

/* The same physical vibration at 2/4/8/16 g: the sensor model quantizes it at
 * each range, and the integer DSP must agree with the reference at that range
 * and give the same m/s^2 features across ranges (units come from the scale). */
static void ranges(void) {
    const uint16_t range[]={2,4,8,16};
    float f[4][FEATURES_COUNT],ref[FEATURES_COUNT];
    for(int r=0;r<4;r++){
        const bmi270_range_profile_t *p=bmi270_acc_profile(range[r]);assert(p);
        lcg=777u;
        for(int i=0;i<N;i++){
            double t=i/1600.0;
            int32_t ug=(int32_t)lrint(600000*sin(2*3.14159265358979323846*30*t)+
                150000*sin(2*3.14159265358979323846*97*t))+noise(20000);
            raw[i]=bmi270_quantize_micro(ug,p);
        }
        assert(compare(range[r],1800,ref,f[r])<=0);
    }
    for(int r=1;r<4;r++){
        assert(fabsf(f[r][0]-f[0][0])<=5e-3f*f[0][0]);           /* rms, m/s^2 */
        assert(fabsf(f[r][7]-f[0][7])<=1e-2f*f[0][7]);           /* peak to peak, m/s^2 */
        for(int b=8;b<20;b++)assert(fabsf(f[r][b]-f[0][b])<=2e-3f);
    }
    printf("PASS ranges 2/4/8/16 g: integer DSP matches reference at each range; rms %.4f/%.4f/%.4f/%.4f m/s^2\n",
        f[0][0],f[1][0],f[2][0],f[3][0]);
}

static void contract(void) {
    float ref[FEATURES_COUNT],got[FEATURES_COUNT];
    assert(features_extract_raw(&raw_ctx,raw,N-1,scale_for(8),1600,1800,got)==-1);
    for(int i=0;i<N;i++)raw[i]=(int16_t)(500*sin(i*0.3)+noise(50));
    assert(compare(8,0,ref,got)<=0);                       /* rpm 0: band features zeroed */
    for(int b=8;b<20;b++)assert(got[b]==0.0f&&ref[b]==0.0f);
    assert(compare(8,1e-3f,ref,got)<=0);                   /* band edges beyond the spectrum */
    assert(compare(8,60000,ref,got)<=0);                   /* all bands squeezed into few bins */
    printf("PASS contract: window length, rpm=0, extreme rpm band edges\n");
}

/* Regenerate the committed training windows exactly as ml/generate_dataset.c
 * does (48 recordings x 3 labels x 4 windows) and check that the reference DSP
 * still reproduces dataset.csv bit for bit and the integer DSP is within
 * 1e-3 of each feature's dataset std (the model's int8 input step is ~0.04 std). */
static void dataset(void) {
    FILE *in=fopen("ml/artifacts/dataset.csv","r");assert(in);
    static char line[4096];assert(fgets(line,sizeof line,in));
    static float rows[576][FEATURES_COUNT];static float meta[576][4];
    unsigned n=0;
    while(fgets(line,sizeof line,in)){
        assert(n<576);char *p=line;
        for(int k=0;k<26;k++){
            float v=strtof(p,&p);if(*p==',')p++;
            if(k==0)meta[n][0]=v; else if(k==2)meta[n][1]=v; else if(k==4)meta[n][2]=v;
            else if(k==5)meta[n][3]=v; else if(k>=6)rows[n][k-6]=v;
        }
        n++;
    }
    fclose(in);assert(n==576);
    double mean[FEATURES_COUNT]={0},sd[FEATURES_COUNT]={0};
    for(unsigned r=0;r<n;r++)for(int i=0;i<FEATURES_COUNT;i++)mean[i]+=rows[r][i]/n;
    for(unsigned r=0;r<n;r++)for(int i=0;i<FEATURES_COUNT;i++)sd[i]+=pow(rows[r][i]-mean[i],2)/n;
    for(int i=0;i<FEATURES_COUNT;i++)sd[i]=sqrt(sd[i]);

    unsigned row=0,ref_exact=0;double worst=0;int worst_f=0;
    float s=scale_for(8);
    for(unsigned rec=0;rec<48;rec++)for(unsigned label=0;label<3;label++){
        uint32_t seed=1009u+7919u*rec;float severity;
        inertial_config_t physical=inertial_training_config(seed,label,&severity);
        fleet_init(&fleet,1,seed);host_node_t *node=&fleet.nodes[0];host_bind(node);
        assert(sensor_set_regressor(&node->sensor,&physical)==FW_OK);
        bmi270_settings_t settings={16000,4000,8,500,4};
        assert(bmi270_min_reconfigure(&node->app.imu,&settings)==FW_OK);
        node->now=50000;sensor_advance(&node->sensor,node->now);
        float rpm=(float)(physical.rotor_hz*60);
        for(unsigned w=0;w<4;w++,row++){
            for(unsigned k=0;k<N;k++){
                node->now+=625;sensor_advance(&node->sensor,node->now);bmi270_sample_t sample;
                assert(bmi270_min_read(&node->app.imu,&sample)==FW_OK);
                x[k]=sample.acc_ms2[0];raw[k]=sample.acc_raw[0];
                assert(x[k]==(float)raw[k]*s);
            }
            assert(meta[row][0]==rec&&meta[row][1]==label&&meta[row][2]==w&&meta[row][3]==rpm);
            float ref[FEATURES_COUNT],got[FEATURES_COUNT];
            assert(features_extract_ctx(&ref_ctx,x,N,1600,rpm,ref)==0);
            assert(features_extract_raw(&raw_ctx,raw,N,s,1600,rpm,got)==0);
            ref_exact+=!memcmp(ref,rows[row],sizeof ref);
            for(int i=0;i<FEATURES_COUNT;i++){
                double e=fabs((double)got[i]-rows[row][i])/sd[i];
                if(e>worst){worst=e;worst_f=i;}
            }
        }
    }
    assert(row==576&&ref_exact==576);
    assert(worst<1e-3);
    printf("PASS dataset.csv regression: 576 windows regenerated; reference bit-exact 576/576; "
           "integer max error %.2e std (f%d)\n",worst,worst_f);
}

int main(void) {
    setbuf(stdout,NULL);
    table();edge_cases();ranges();contract();dataset();
    return 0;
}
