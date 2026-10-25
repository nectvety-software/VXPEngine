#include <stdio.h>
int main(void) {
    unsigned c = 0xC6F5u;
    int r5 = (int)((c >> 11) & 31u), g6 = (int)((c >> 5) & 63u), b5 = (int)(c & 31u);
    printf("0x%04X codes r=%d g=%d b=%d\n", c, r5, g6, b5);
    printf("  widened r=%d g=%d b=%d\n", (r5*255+15)/31, (g6*255+31)/63, (b5*255+15)/31);
    /* what vxpe2d_rgb565(200,120,60) would be, nearest-rounding */
    int r = (200*31+127)/255, g = (120*63+127)/255, b = (60*31+127)/255;
    printf("rgb565(200,120,60) = 0x%04X (codes %d %d %d)\n", (r<<11)|(g<<5)|b, r, g, b);
    return 0;
}
