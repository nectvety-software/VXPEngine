#include <cstdio>
#include "graphics/VxpToneMap2D.h"
static const uint16_t kRamp4[4]={0x0000,0xF800,0x07E0,0xFFFF};
static const uint16_t kRamp2[2]={0x0000,0xFFFF};
int main(){
  uint16_t cs[]={0x8410,0x7BEF,0x1234,0xF800,0x07E0,0x001F,0xFFFF,0x0000,0xBDF7,0x8C51,0x2124,0xFFFF};
  for(unsigned i=0;i<sizeof(cs)/sizeof(*cs);++i){
    printf("luma %04x = %d ; idx4=%d idx2=%d\n",cs[i],vxpe_luma709_565(cs[i]),
      vxpe_gradient_map_index(vxpe_luma709_565(cs[i]),4),
      vxpe_gradient_map_index(vxpe_luma709_565(cs[i]),2));
  }
  VxpePosterize2D f; vxpe_posterize_init(&f,4,128);
  printf("poster(4,128) 0x1234 p0=%04x p1=%04x\n",vxpe_posterize_color(&f,0x1234,0),vxpe_posterize_color(&f,0x1234,1));
  printf("poster(4,128) 0x7BEF p0=%04x p1=%04x\n",vxpe_posterize_color(&f,0x7BEF,0),vxpe_posterize_color(&f,0x7BEF,1));
  vxpe_posterize_init(&f,2,256);
  printf("poster(2,256) 0x7BEF p0=%04x p1=%04x ; 0x0000 p0=%04x p1=%04x ; 0xFFFF p0=%04x p1=%04x\n",
    vxpe_posterize_color(&f,0x7BEF,0),vxpe_posterize_color(&f,0x7BEF,1),
    vxpe_posterize_color(&f,0x0000,0),vxpe_posterize_color(&f,0x0000,1),
    vxpe_posterize_color(&f,0xFFFF,0),vxpe_posterize_color(&f,0xFFFF,1));
  vxpe_posterize_init(&f,1,0);
  printf("colors=1: 0x7BEF=%04x 0x8410=%04x 0xF800=%04x 0x07E0=%04x 0x001F=%04x\n",
   vxpe_posterize_color(&f,0x7BEF,0),vxpe_posterize_color(&f,0x8410,0),
   vxpe_posterize_color(&f,0xF800,0),vxpe_posterize_color(&f,0x07E0,0),vxpe_posterize_color(&f,0x001F,0));
  /* palette entry 0x8C51 through the 4-ramp */
  printf("idx of 0x8C51 with ramp4 -> %04x\n", kRamp4[vxpe_gradient_map_index(vxpe_luma709_565(0x8C51),4)]);
  /* 0x1234 changed under colors=4,dq8=128 on both parities? */
  printf("0x1234 changed p0=%d p1=%d\n", vxpe_posterize_color(&f,0x1234,0)!=0x1234, vxpe_posterize_color(&f,0x1234,1)!=0x1234);
  /* lattice: uniform 0x7BEF, colors=2 dq8=256 -> parity classes */
  {
    VxpePosterize2D g; vxpe_posterize_init(&g,2,256);
    printf("uniform 0x7BEF: p0=%04x p1=%04x differ=%d\n",
      vxpe_posterize_color(&g,0x7BEF,0),vxpe_posterize_color(&g,0x7BEF,1),
      vxpe_posterize_color(&g,0x7BEF,0)!=vxpe_posterize_color(&g,0x7BEF,1));
  }
  return 0;
}
