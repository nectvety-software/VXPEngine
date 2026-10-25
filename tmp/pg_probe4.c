#include "graphics/VxpPalette2D.h"
#include "graphics/VxpRender2D.h"
#include <stdio.h>
int main(void){
    VxpeRamp2D cfg; uint16_t ramp[32]; int i;
    vxpe_pal_ramp_default(&cfg);
    printf("cfg: h%d %d s%d %d v%d %d\n",cfg.hue_start_q10,cfg.hue_end_q10,cfg.sat_start,cfg.sat_end,cfg.val_start,cfg.val_end);
    printf("base=0x%04X\n",(unsigned)vxpe2d_rgb565(200,120,60));
    vxpe_pal_ramp(ramp,8,0xC6F5,&cfg);
    printf("ramp8:"); for(i=0;i<8;i++) printf(" 0x%04X,",(unsigned)ramp[i]); printf("\n");
    vxpe_pal_ramp(ramp,16,0xC6F5,&cfg);
    printf("ramp16:"); for(i=0;i<16;i++) printf(" 0x%04X,",(unsigned)ramp[i]); printf("\n");
    printf("greys:"); for(i=0;i<32;i++){int v=(i*255+15)/31; printf(" 0x%04X,",(unsigned)vxpe2d_rgb565((unsigned char)v,(unsigned char)v,(unsigned char)v));} printf("\n");
    return 0;
}
