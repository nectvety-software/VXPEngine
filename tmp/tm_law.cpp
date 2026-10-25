/* Law dump: every colors 1..255 at dq8=0 and at the shader maximum 256. */
#include <cstdio>
#include "graphics/VxpToneMap2D.h"

int main() {
    for (int colors = 1; colors <= 255; ++colors) {
        for (int dq8 = 0; dq8 <= 256; dq8 += 256) {
            VxpePosterize2D f;
            vxpe_posterize_init(&f, colors, dq8);
            int rid = 1, gid = 1, ralt = 0, galt = 0;
            uint8_t sr[32] = {0}, sg[64] = {0};
            for (int i = 0; i < 32; ++i) {
                if (f.r[0][i] != i || f.r[1][i] != i) rid = 0;
                if (f.r[0][i] != f.r[1][i]) ++ralt;
                sr[f.r[0][i]] = 1;
                sr[f.r[1][i]] = 1;
            }
            for (int i = 0; i < 64; ++i) {
                if (f.g[0][i] != i || f.g[1][i] != i) gid = 0;
                if (f.g[0][i] != f.g[1][i]) ++galt;
                sg[f.g[0][i]] = 1;
                sg[f.g[1][i]] = 1;
            }
            int nr = 0, ng = 0;
            for (int i = 0; i < 32; ++i) nr += sr[i] != 0;
            for (int i = 0; i < 64; ++i) ng += sg[i] != 0;
            printf("K %d %d %d %d %d %d %d %d\n", colors, dq8, rid, gid, nr, ng,
                   ralt, galt);
        }
    }
    return 0;
}
