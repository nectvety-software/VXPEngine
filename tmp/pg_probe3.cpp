#include "graphics/VxpToneMap2D.h"
#include "graphics/VxpPalette2D.h"
#include "graphics/VxpRender2D.h"
#include <cstdio>
#include <cstring>
static int widen5(int c){return (c*255+15)/31;}
int main(){
    VxpeRamp2D cfg; vxpe_pal_ramp_default(&cfg);
    uint16_t ramp[32];
    const uint16_t BASE=0xC6F5u;
    for(int n=16;n<=16;n++){
        vxpe_pal_ramp(ramp,n,BASE,&cfg);
        VxpePalette2D greys,dst; std::memset(&greys,0,sizeof(greys)); std::memset(&dst,0,sizeof(dst));
        for(int i=0;i<32;i++){int v=widen5(i);greys.color[i]=vxpe2d_rgb565((uint8_t)v,(uint8_t)v,(uint8_t)v);}
        greys.count=32;
        for(int i=0;i<n;i++) dst.color[i]=ramp[i]; dst.count=(uint8_t)n;
        VxpePalGradientMap fx;
        vxpe_pal_gradient_map_init(&fx,&greys,&dst,BASE,&cfg,n,VXPE_PAL_GRADIENT_NO_TRANSPARENT);
        int used[32]={0};
        for(int i=0;i<32;i++) used[fx.index_of[i]]++;
        std::printf("n=%d hist:",n); for(int k=0;k<n;k++) std::printf(" %d",used[k]); std::printf("\n");
        int nused=0; for(int k=0;k<n;k++) if(used[k]) nused++;
        std::printf("entries used=%d\n",nused);
        std::printf("lut:"); for(int i=0;i<32;i++) std::printf(" %d",fx.index_of[i]); std::printf("\n");
        std::printf("ramp lumas:"); for(int i=0;i<n;i++) std::printf(" %d",vxpe_luma709_565(ramp[i])); std::printf("\n");
    }
    return 0;
}
