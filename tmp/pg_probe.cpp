#include "graphics/VxpToneMap2D.h"
#include "graphics/VxpPalette2D.h"
#include "graphics/VxpRender2D.h"
#include <cstdio>
#include <cstring>

static int widen5(int c){return (c*255+15)/31;}
static int widen6(int c){return (c*255+31)/63;}
static long metric(uint16_t a, uint16_t b){
    int ar=widen5((a>>11)&31u),ag=widen6((a>>5)&63u),ab=widen5(a&31u);
    int br=widen5((b>>11)&31u),bg=widen6((b>>5)&63u),bb=widen5(b&31u);
    long dr=ar-br,dg=ag-bg,db=ab-bb;
    return 2*dr*dr+4*dg*dg+db*db;
}
static int ref_snap(const VxpePalette2D* p, uint16_t c){
    int best=0; long bd=-1;
    for(int i=0;i<(int)p->count;i++){ long d=metric(p->color[i],c); if(bd<0||d<bd){bd=d;best=i;} }
    return best;
}
/* band i covers [i/count,(i+1)/count): largest i with 255*i <= luma*count */
static int ref_index(int luma,int count){
    int best=0;
    for(int i=1;i<count;i++) if(255*i<=luma*count) best=i;
    return best;
}
int main(){
    VxpeRamp2D cfg; vxpe_pal_ramp_default(&cfg);
    static uint16_t ramp[32];
    int dup8=0,dup16=0,dup32=0,inv8=0,inv32=0,nbase=0;
    for(int b=0;b<65536;b+=97){
        uint16_t base=(uint16_t)b; nbase++;
        for(int n=8;n<=32;n+=8){
            vxpe_pal_ramp(ramp,n,base,&cfg);
            int dup=0,inv=0;
            for(int i=1;i<n;i++){ if(ramp[i]==ramp[i-1]) dup++;
                if(vxpe_luma709_565(ramp[i])<vxpe_luma709_565(ramp[i-1])) inv++; }
            if(n==8){dup8+=dup;inv8+=inv;} else if(n==16) dup16+=dup; else {dup32+=dup;inv32+=inv;}
        }
    }
    std::printf("bases=%d equal-neighbour: n8=%d n16=%d n32=%d ; luma inversions n8=%d n32=%d\n",
                nbase,dup8,dup16,dup32,inv8,inv32);

    uint16_t BASE=vxpe2d_rgb565(200,120,60);
    vxpe_pal_ramp(ramp,8,BASE,&cfg);
    std::printf("n=8 base lumas:");
    for(int i=0;i<8;i++) std::printf(" %d",vxpe_luma709_565(ramp[i]));
    std::printf("\n");
    vxpe_pal_ramp(ramp,32,BASE,&cfg);
    static bool mark[65536]; std::memset(mark,0,sizeof(mark));
    int distinct=0;
    for(int i=0;i<32;i++) if(!mark[ramp[i]]){mark[ramp[i]]=true;distinct++;}
    std::printf("32-step ramp distinct=%d\n",distinct);

    /* 32 grey source colours -> 32-step ramp destination */
    VxpePalette2D src,dst; vxpe_pal_reset(&src); vxpe_pal_reset(&dst);
    for(int i=0;i<32;i++){ int v=widen5(i); vxpe_pal_add(&src,vxpe2d_rgb565((uint8_t)v,(uint8_t)v,(uint8_t)v)); }
    for(int i=0;i<32;i++) vxpe_pal_add(&dst,ramp[i]);
    VxpePalGradientMap fx;
    int ok=vxpe_pal_gradient_map_init(&fx,&src,&dst,BASE,&cfg,32,VXPE_PAL_GRADIENT_NO_TRANSPARENT);
    static bool used[256]; std::memset(used,0,sizeof(used));
    int nused=0,bad=0;
    for(int i=0;i<32;i++){
        if(!used[fx.index_of[i]]){used[fx.index_of[i]]=true;nused++;}
        int expect=ref_snap(&dst,fx.ramp[ref_index(vxpe_luma709_565(src.color[i]),32)]);
        if(expect!=(int)fx.index_of[i]) bad++;
    }
    std::printf("greys->ramp32: ok=%d used=%d lut-mismatch=%d identity-tail=%d\n",
        ok,nused,bad,fx.index_of[32]==32 && fx.index_of[255]==255);

    /* same, but destination = the 8-step ramp: how many of 32 greys collapse */
    vxpe_pal_ramp(ramp,8,BASE,&cfg);
    vxpe_pal_reset(&dst); for(int i=0;i<8;i++) vxpe_pal_add(&dst,ramp[i]);
    ok=vxpe_pal_gradient_map_init(&fx,&src,&dst,BASE,&cfg,8,VXPE_PAL_GRADIENT_NO_TRANSPARENT);
    std::memset(used,0,sizeof(used)); nused=0; bad=0;
    for(int i=0;i<32;i++){
        if(!used[fx.index_of[i]]){used[fx.index_of[i]]=true;nused++;}
        int expect=ref_snap(&dst,fx.ramp[ref_index(vxpe_luma709_565(src.color[i]),8)]);
        if(expect!=(int)fx.index_of[i]) bad++;
    }
    std::printf("greys->ramp8: ok=%d distinct-dst=%d lut-mismatch=%d\n",ok,nused,bad);
    std::printf("lut:");
    for(int i=0;i<32;i++) std::printf(" %d",fx.index_of[i]);
    std::printf("\nsizeof(VxpePalGradientMap)=%d\n",(int)sizeof(VxpePalGradientMap));
    return 0;
}
