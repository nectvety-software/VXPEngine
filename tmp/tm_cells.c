#include <stdio.h>
#include "graphics/VxpToneMap2D.h"
int main(void){
    VxpePosterize2D fx;
    int cases[4][2]={{2,256},{3,0},{4,128},{16,256}};
    int k;
    for(k=0;k<4;++k){
        if(!vxpe_posterize_init(&fx,cases[k][0],cases[k][1])){printf("init fail %d\n",k);return 1;}
        printf("(%d,%d) r: %d %d %d | %d %d %d %d\n",cases[k][0],cases[k][1],
            fx.r[0][0],fx.r[0][16],fx.r[0][31],fx.r[1][0],fx.r[1][16],fx.r[1][30],fx.r[1][31]);
        printf("        g: %d %d %d | %d %d %d\n",
            fx.g[0][0],fx.g[0][31],fx.g[0][63],fx.g[1][0],fx.g[1][32],fx.g[1][63]);
    }
    return 0;
}
