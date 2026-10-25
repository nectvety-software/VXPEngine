#include "graphics/VxpToneMap2D.h"
#include "graphics/VxpPalette2D.h"
#include "graphics/VxpRender2D.h"
#include <cstdio>
int main(){
    VxpeRamp2D cfg; vxpe_pal_ramp_default(&cfg);
    uint16_t ramp[32];
    int bad8=0,bad16=0,bad32=0, dup8=0,dup16=0,dup32=0;
    int worst8=0,worst32=0;
    for(int b=0;b<65536;b++){
        uint16_t base=(uint16_t)b;
        for(int n=8;n<=32;n+=8){
            vxpe_pal_ramp(ramp,n,base,&cfg);
            int inv=0,dup=0;
            for(int i=1;i<n;i++){
                if(vxpe_luma709_565(ramp[i])<vxpe_luma709_565(ramp[i-1])) inv++;
                if(ramp[i]==ramp[i-1]) dup++;
            }
            if(n==8){bad8+=inv>0;dup8+=dup>0;if(inv>worst8)worst8=inv;}
            else if(n==16){bad16+=inv>0;dup16+=dup>0;}
            else {bad32+=inv>0;dup32+=dup>0;if(inv>worst32)worst32=inv;}
        }
    }
    std::printf("all 65536 bases, default preset\n");
    std::printf("n=8 : bases with >=1 luma inversion=%d (worst %d)  with >=1 equal neighbour=%d\n",bad8,worst8,dup8);
    std::printf("n=16: bases with >=1 luma inversion=%d  with >=1 equal neighbour=%d\n",bad16,dup16);
    std::printf("n=32: bases with >=1 luma inversion=%d (worst %d)  with >=1 equal neighbour=%d\n",bad32,worst32,dup32);
    return 0;
}
