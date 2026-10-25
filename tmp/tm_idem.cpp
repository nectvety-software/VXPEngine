#include <cstdio>
#include "graphics/VxpToneMap2D.h"

int main() {
    /* idempotence of the second pass, per setting: count colours whose posterised
     * result changes when posterised again on the same parity. */
    const int cs[] = {2, 3, 4, 8, 16};
    const int ds[] = {0, 64, 256};
    for (unsigned a = 0; a < 5; ++a) {
        for (unsigned b = 0; b < 3; ++b) {
            VxpePosterize2D f;
            vxpe_posterize_init(&f, cs[a], ds[b]);
            for (int p = 0; p < 2; ++p) {
                int n1 = 0, n2 = 0;
                for (int c = 0; c < 65536; ++c) {
                    uint16_t o = vxpe_posterize_color(&f, (uint16_t)c, p);
                    uint16_t o2 = vxpe_posterize_color(&f, o, p);
                    n1 += (o != c);
                    n2 += (o2 != o);
                }
                printf("colors=%d dq8=%d parity=%d changed=%d unstable=%d\n",
                       cs[a], ds[b], p, n1, n2);
            }
        }
    }
    VxpePosterize2D f;
    vxpe_posterize_init(&f, 2, 256);
    printf("chain black p1=%04x ; then p1=%04x ; then p1=%04x\n",
           vxpe_posterize_color(&f, 0x0000, 1),
           vxpe_posterize_color(&f, vxpe_posterize_color(&f, 0x0000, 1), 1),
           vxpe_posterize_color(&f, 0xF800, 1));
    printf("black p0=%04x white p0=%04x white p1=%04x 0x07E0 p0=%04x p1=%04x\n",
           vxpe_posterize_color(&f, 0x0000, 0), vxpe_posterize_color(&f, 0xFFFF, 0),
           vxpe_posterize_color(&f, 0xFFFF, 1), vxpe_posterize_color(&f, 0x07E0, 0),
           vxpe_posterize_color(&f, 0x07E0, 1));
    VxpePosterize2D g;
    vxpe_posterize_init(&g, 3, 0);
    printf("colors=3 d0: 0x07E0=%04x 0x8410=%04x 0xFFFF=%04x 0x001F=%04x 0xF800=%04x\n",
           vxpe_posterize_color(&g, 0x07E0, 0), vxpe_posterize_color(&g, 0x8410, 0),
           vxpe_posterize_color(&g, 0xFFFF, 0), vxpe_posterize_color(&g, 0x001F, 0),
           vxpe_posterize_color(&g, 0xF800, 0));
    printf("half0 vs half1 identical at dq8=0 colors=16: ");
    VxpePosterize2D h;
    vxpe_posterize_init(&h, 16, 0);
    int same = 1;
    for (int i = 0; i < 32; ++i) same &= h.r[0][i] == h.r[1][i];
    for (int i = 0; i < 64; ++i) same &= h.g[0][i] == h.g[1][i];
    printf("%d\n", same);
    return 0;
}
