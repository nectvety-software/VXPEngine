#include <cstdio>
#include "graphics/VxpToneMap2D.h"
int main(){
  printf("sizeof VxpePosterize2D=%zu VxpeGradientMap2D=%zu\n", sizeof(VxpePosterize2D), sizeof(VxpeGradientMap2D));
  VxpePosterize2D f; vxpe_posterize_init(&f,2,256);
  printf("colors=2 dq8=256 r[1][0]=%d r[0][0]=%d r[1][31]=%d r[0][31]=%d r[1][16]=%d r[0][16]=%d\n",
    f.r[1][0],f.r[0][0],f.r[1][31],f.r[0][31],f.r[1][16],f.r[0][16]);
  printf("g[1][0]=%d g[0][0]=%d g[1][63]=%d g[0][63]=%d\n", f.g[1][0],f.g[0][0],f.g[1][63],f.g[0][63]);
  VxpePosterize2D z; vxpe_posterize_init(&z,3,0);
  printf("colors=3 dq8=0 r=[");
  for(int i=0;i<32;i++) printf("%d,", z.r[0][i]); printf("]\n");
  VxpePosterize2D q; vxpe_posterize_init(&q,4,128);
  printf("colors=4 dq8=128 r_lo=[");
  for(int i=0;i<32;i++) printf("%d,", q.r[0][i]); printf("] r_hi=[");
  for(int i=0;i<32;i++) printf("%d,", q.r[1][i]); printf("]\n");
  printf("posterize_color(0x7BEF parity0/1)=%04x %04x\n", vxpe_posterize_color(&q,0x7BEF,0), vxpe_posterize_color(&q,0x7BEF,1));
  return 0;
}
