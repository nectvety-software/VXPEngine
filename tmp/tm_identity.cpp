#include <cstdio>
#include "graphics/VxpToneMap2D.h"

static void identity(int colors, int dq8) {
    VxpePosterize2D f;
    vxpe_posterize_init(&f, colors, dq8);
    int r_id = 1, g_id = 1, p_same = 1;
    int r_distinct = 0, g_distinct = 0;
    for (int i = 0; i < 32; ++i) {
        if (f.r[0][i] != i || f.r[1][i] != i) r_id = 0;
        if (f.r[0][i] != f.r[1][i]) p_same = 0;
    }
    for (int i = 0; i < 64; ++i) {
        if (f.g[0][i] != i || f.g[1][i] != i) g_id = 0;
    }
    uint8_t seenr[32] = {0}, seeng[64] = {0};
    for (int i = 0; i < 32; ++i) { seenr[f.r[0][i]] = 1; seenr[f.r[1][i]] = 1; }
    for (int i = 0; i < 64; ++i) { seeng[f.g[0][i]] = 1; seeng[f.g[1][i]] = 1; }
    for (int i = 0; i < 32; ++i) r_distinct += seenr[i] != 0;
    for (int i = 0; i < 64; ++i) g_distinct += seeng[i] != 0;
    printf("colors=%3d dq8=%3d red_identity=%d green_identity=%d halves_agree=%d "
           "red_levels=%d green_levels=%d\n",
           colors, dq8, r_id, g_id, p_same, r_distinct, g_distinct);
}

int main() {
    printf("sizeof VxpePosterize2D=%zu VxpeGradientMap2D=%zu\n",
           sizeof(VxpePosterize2D), sizeof(VxpeGradientMap2D));
    const int cs[] = {1, 2, 4, 8, 16, 31, 32, 33, 63, 64, 65, 128, 254, 255};
    for (unsigned i = 0; i < sizeof(cs) / sizeof(cs[0]); ++i) {
        identity(cs[i], 0);
        identity(cs[i], 256);
    }
    return 0;
}
