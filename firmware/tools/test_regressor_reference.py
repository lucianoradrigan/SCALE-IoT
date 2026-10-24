"""Independent six-axis AR integer oracle; harmonic/trace models have C tests."""
from pathlib import Path
import ctypes
import subprocess
import tempfile
root=Path(__file__).resolve().parents[1]
wrapper=r"""
#include "inertial_regressor.h"
int run(uint32_t seed,int32_t *out,unsigned count) {
    inertial_config_t config=inertial_default_config(seed);
    config.profile=INERTIAL_AR1;
    for(unsigned i=0;i<6;i++){config.bias[i]=0;config.innovation[i]=200;}
    inertial_regressor_t s;if(inertial_regressor_init(&s,&config))return -1;
    for(unsigned t=0;t<count;t++) {
        if(inertial_regressor_step(&s))return -1;
        for(unsigned i=0;i<3;i++){out[t*6+i]=s.output.acc_ug[i];out[t*6+3+i]=s.output.gyr_udps[i];}
    }
    return 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    source=Path(tmp)/'wrapper.c';source.write_text(wrapper);binary=Path(tmp)/'model.so'
    subprocess.run(['cc','-std=c11','-shared','-fPIC','-I'+str(root/'components/signal_source'),
                    str(root/'components/signal_source/inertial_regressor.c'),str(source),'-o',str(binary),'-lm'],check=True)
    lib=ctypes.CDLL(str(binary));lib.run.argtypes=[ctypes.c_uint32,ctypes.POINTER(ctypes.c_int32),ctypes.c_uint]
    count=10000;output=(ctypes.c_int32*(count*6))()
    for seed in [1,42,0xffffffff]:
        assert lib.run(seed,output,count)==0
        rng=seed;previous=[0]*6
        for tick in range(count):
            for axis in range(6):
                rng=(1664525*rng+1013904223)&0xffffffff
                scaled=abs(7*previous[axis])//8
                value=(scaled if previous[axis]>=0 else -scaled)+((rng>>8)%401)-200
                assert output[tick*6+axis]==value
                previous[axis]=value
    print('PASS six-axis AR C/Python exact parity: 3 seeds x 10000 physical ticks x 6 channels')
