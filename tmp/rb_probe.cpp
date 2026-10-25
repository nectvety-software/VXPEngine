#include <cstdio>
#include <cstring>
#include "graphics/VxpToneMap2D.h"

int main() {
    long cmp = 0, differing = 0, rg_differ = 0;
    int first_rb = -1, first_rg = -1;
    for (int colors = 1; colors <= 255; ++colors) {
        for (int d = 0; d <= 256; ++d) {
            VxpePosterize2D fx;
            if (!vxpe_posterize_init(&fx, colors, d)) continue;
            ++cmp;
            if (memcmp(fx.r, fx.b, sizeof(fx.r)) != 0) {
                ++differing;
                if (first_rb < 0) first_rb = colors * 512 + d;
            }
            /* red and green have different field widths, so they must differ. */
            bool any = false;
            for (int i = 0; i < 32; ++i)
                for (int p = 0; p < 2; ++p)
                    if (fx.r[p][i] != (uint8_t)(fx.g[p][i] >> 1)) any = true;
            if (any && first_rg < 0) first_rg = colors * 512 + d;
            for (int i = 0; i < 32; ++i) {
                rg_differ += (fx.r[0][i] != fx.b[0][i]);
            }
        }
    }
    std::printf("LUTs compared      %ld\n", cmp);
    std::printf("r != b anywhere    %ld\n", differing);
    std::printf("first r!=b key     %d\n", first_rb);
    std::printf("summed r[0] vs b[0] cell diffs %ld\n", rg_differ);
    return 0;
}
