#include "graphics/VxpOutline2D.h"
#include <stdio.h>
#include <stddef.h>
int main(void){
  printf("kernel %zu half %zu op %zu shadow %zu\n",
    sizeof(VxpeOutlineKernel), sizeof(((VxpeOutlineKernel*)0)->half),
    sizeof(VxpeOutlineOp), sizeof(VxpeShadowOp));
  printf("op offsets: dst_x %zu dst_y %zu color %zu w %zu b %zu in %zu bo %zu a %zu fx %zu fy %zu cx %zu cy %zu cw %zu ch %zu\n",
    offsetof(VxpeOutlineOp,dst_x),offsetof(VxpeOutlineOp,dst_y),offsetof(VxpeOutlineOp,color565),
    offsetof(VxpeOutlineOp,width),offsetof(VxpeOutlineOp,brush),offsetof(VxpeOutlineOp,inside),
    offsetof(VxpeOutlineOp,border_only),offsetof(VxpeOutlineOp,alpha),offsetof(VxpeOutlineOp,flip_x),
    offsetof(VxpeOutlineOp,flip_y),offsetof(VxpeOutlineOp,clip_x),offsetof(VxpeOutlineOp,clip_y),
    offsetof(VxpeOutlineOp,clip_w),offsetof(VxpeOutlineOp,clip_h));
  printf("sh offsets: %zu %zu %zu %zu %zu %zu %zu %zu %zu %zu %zu %zu\n",
    offsetof(VxpeShadowOp,dst_x),offsetof(VxpeShadowOp,dst_y),offsetof(VxpeShadowOp,dx),
    offsetof(VxpeShadowOp,dy),offsetof(VxpeShadowOp,color565),offsetof(VxpeShadowOp,alpha),
    offsetof(VxpeShadowOp,flip_x),offsetof(VxpeShadowOp,flip_y),offsetof(VxpeShadowOp,clip_x),
    offsetof(VxpeShadowOp,clip_y),offsetof(VxpeShadowOp,clip_w),offsetof(VxpeShadowOp,clip_h));
  printf("kern offsets: half %zu radius %zu width %zu brush %zu rows %zu\n",
    offsetof(VxpeOutlineKernel,half),offsetof(VxpeOutlineKernel,radius),
    offsetof(VxpeOutlineKernel,width),offsetof(VxpeOutlineKernel,brush),
    offsetof(VxpeOutlineKernel,rows));
  return 0;
}
