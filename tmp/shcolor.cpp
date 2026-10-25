#include <cstdio>
#include "graphics/VxpRender2D.h"
int main(){ printf("rgb565(20,20,20)=0x%04X\n", vxpe2d_rgb565(20,20,20));
  printf("rgb565(20,20,20) widened: %d\n", ((vxpe2d_rgb565(20,20,20)>>11)&31)*255/31);
  printf("0.63*255 = %.2f -> %d\n", 0.63*255.0, (int)(0.63*255.0+0.5));
  return 0; }
