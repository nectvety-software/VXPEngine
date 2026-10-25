#include <cstdio>
#include "graphics/VxpToneMap2D.h"
int main(){
  VxpePosterize2D f;
  vxpe_posterize_init(&f,2,256);
  printf("c2 d256 r[1][31]=%d r[0][31]=%d r[1][30]=%d\n", f.r[1][31], f.r[0][31], f.r[1][30]);
  printf("c2 d256 g[1][63]=%d g[0][63]=%d\n", f.g[1][63], f.g[0][63]);
  vxpe_posterize_init(&f,16,256);
  printf("c16 d256 r[1][31]=%d r[0][31]=%d\n", f.r[1][31], f.r[0][31]);
  return 0;
}
