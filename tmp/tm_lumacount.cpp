#include <cstdio>
#include "graphics/VxpToneMap2D.h"
static int widen5(int c){return (c*255+15)/31;}
static int widen6(int c){return (c*255+31)/63;}
static int ref_luma(unsigned color){
  int r=widen5((color>>11)&31u), g=widen6((color>>5)&63u), b=widen5(color&31u);
  return (2126*r + 7152*g + 722*b + 5000)/10000;
}
int main(){
  int worst=0,off1=0,exact=0;
  for(unsigned c=0;c<65536;++c){
    int got=vxpe_luma709_565((uint16_t)c), ref=ref_luma(c);
    int d=got>ref?got-ref:ref-got;
    if(d>worst) worst=d;
    off1+=d==1; exact+=d==0;
  }
  printf("tenths-milli ref: exact=%d off1=%d worst=%d\n",exact,off1,worst);
  return 0;
}
