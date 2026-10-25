#include <cstdio>
static int widen5(int c){return (c*255+15)/31;}
static int widen6(int c){return (c*255+31)/63;}
static int ref_luma(unsigned color){
  int r=widen5((color>>11)&31u), g=widen6((color>>5)&63u), b=widen5(color&31u);
  return (2126*r + 7152*g + 722*b + 5000)/10000;
}
static int port(unsigned color,int bias){
  int r=widen5((color>>11)&31u), g=widen6((color>>5)&63u), b=widen5(color&31u);
  return (55*r + 183*g + 18*b + bias) >> 8;
}
int main(){
  for(int bias=0;bias<=128;bias+=128){
    int worst=0,off=0;
    for(unsigned c=0;c<65536;++c){
      int d=port(c,bias)-ref_luma(c); if(d<0)d=-d;
      if(d>worst)worst=d; off+=d!=0;
    }
    printf("bias %d: off=%d worst=%d\n",bias,off,worst);
  }
  return 0;
}
