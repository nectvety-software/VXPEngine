#include <stdio.h>
#include <stdint.h>
#include "graphics/VxpToneMap2D.h"
static int w5(int c){return (c*255+15)/31;}
static int w6(int c){return (c*255+31)/63;}
int main(void){
    int n,off1=0,maxd=0,worst=0,at=0;
    for(n=0;n<=0xFFFF;++n){
        int r=w5((n>>11)&31),g=w6((n>>5)&63),b=w5(n&31);
        int ref=(2126*r+7152*g+722*b+5000)/10000;
        int got=vxpe_luma709_565((uint16_t)n);
        int d=got-ref; if(d<0)d=-d;
        if(d==1)++off1; if(d>maxd){maxd=d;}
        if(ref>worst){worst=ref;at=n;}
    }
    printf("off_by_one=%d max_delta=%d white_ref=%d at 0x%04X\n",off1,maxd,worst,at);
    return 0;
}
