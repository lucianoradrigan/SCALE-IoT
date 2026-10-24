#include <stdio.h>
#include "fw_app.h"
int main(void){printf("fw_app_t = %zu bytes; features_window = %d samples x 4 bytes; feature buffer=%d bytes\n",sizeof(fw_app_t),FEATURES_WINDOW_SIZE,FEATURES_COUNT*4);return 0;}
