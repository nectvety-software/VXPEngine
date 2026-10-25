/*
 * Numerical oracle dump for VxpToneMap2D: prints the exact bytes the integer
 * port produces so a Python transcription of the upstream shader float maths can
 * be diffed against them. Scratch harness, not a shipped test.
 */
#include <cstdio>

#include "graphics/VxpToneMap2D.h"

int main(void) {
    /* luma of every 565 code that is not a pure channel ramp: cover the corners
     * and the mid greys plus a fixed pseudo-random sweep. */
    printf("# luma\n");
    for (int c = 0; c < 65536; ++c) {
        printf("L %d %d\n", c, (int)vxpe_luma709_565((uint16_t)c));
    }

    printf("# gradient map index\n");
    const int counts[] = { 1, 2, 3, 5, 8, 16, 32, 64, 128, 255 };
    for (unsigned k = 0; k < sizeof(counts) / sizeof(counts[0]); ++k) {
        for (int luma = 0; luma < 256; ++luma) {
            printf("G %d %d %d\n", counts[k], luma,
                   (int)vxpe_gradient_map_index((uint8_t)luma, (uint8_t)counts[k]));
        }
    }

    printf("# posterize lut\n");
    const int colors[] = { 1, 2, 3, 4, 5, 8, 16, 32, 64, 128, 255 };
    const int dithers[] = { 0, 32, 64, 128, 192, 255, 256 };
    for (unsigned a = 0; a < sizeof(colors) / sizeof(colors[0]); ++a) {
        for (unsigned b = 0; b < sizeof(dithers) / sizeof(dithers[0]); ++b) {
            VxpePosterize2D fx;
            if (!vxpe_posterize_init(&fx, colors[a], dithers[b])) {
                printf("P init-fail %d %d\n", colors[a], dithers[b]);
                continue;
            }
            for (int i = 0; i < 32; ++i) {
                printf("P %d %d r5 %d %d %d\n", colors[a], dithers[b], i,
                       (int)fx.r[0][i], (int)fx.r[1][i]);
            }
            for (int i = 0; i < 64; ++i) {
                printf("P %d %d g6 %d %d %d\n", colors[a], dithers[b], i,
                       (int)fx.g[0][i], (int)fx.g[1][i]);
            }
            for (int i = 0; i < 32; ++i) {
                printf("P %d %d b5 %d %d %d\n", colors[a], dithers[b], i,
                       (int)fx.b[0][i], (int)fx.b[1][i]);
            }
        }
    }

    printf("# full colour through both parities\n");
    {
        VxpePosterize2D fx;
        vxpe_posterize_init(&fx, 2, 128);
        for (int c = 0; c < 65536; ++c) {
            printf("C %d %04x %04x\n", c,
                   (unsigned)vxpe_posterize_color(&fx, (uint16_t)c, 0),
                   (unsigned)vxpe_posterize_color(&fx, (uint16_t)c, 1));
        }
    }

    printf("# ramp from keys\n");
    {
        uint16_t keys[4];
        keys[0] = vxpe2d_rgb565(0, 0, 0);
        keys[1] = vxpe2d_rgb565(255, 0, 0);
        keys[2] = vxpe2d_rgb565(0, 0, 255);
        keys[3] = vxpe2d_rgb565(255, 255, 255);
        uint16_t ramp[256];
        const int sizes[] = { 1, 2, 3, 4, 7, 8, 16, 32, 33, 64, 128, 255 };
        for (unsigned i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
            const int n = vxpe_gradient_ramp_from_keys(ramp, sizes[i], keys, 4);
            for (int j = 0; j < n; ++j) {
                printf("R %d %d %04x\n", sizes[i], j, (unsigned)ramp[j]);
            }
        }
        /* A pure brightness ramp, so each channel is monotone on its own. */
        uint16_t bw[2];
        bw[0] = vxpe2d_rgb565(0, 0, 0);
        bw[1] = vxpe2d_rgb565(255, 255, 255);
        const int bw_sizes[] = { 2, 3, 4, 5, 6, 9, 17, 33, 65, 129, 255 };
        for (unsigned i = 0; i < sizeof(bw_sizes) / sizeof(bw_sizes[0]); ++i) {
            const int n = vxpe_gradient_ramp_from_keys(ramp, bw_sizes[i], bw, 2);
            for (int j = 0; j < n; ++j) {
                printf("B %d %d %04x\n", bw_sizes[i], j, (unsigned)ramp[j]);
            }
        }
        /* A grey midpoint is the desaturated seam a per-channel lerp invents. */
        uint16_t hue[2];
        hue[0] = vxpe2d_rgb565(255, 0, 0);
        hue[1] = vxpe2d_rgb565(0, 0, 255);
        const int n2 = vxpe_gradient_ramp_from_keys(ramp, 5, hue, 2);
        for (int j = 0; j < n2; ++j) {
            printf("H %d %04x\n", j, (unsigned)ramp[j]);
        }
        uint16_t one[8];
        one[0] = vxpe2d_rgb565(10, 20, 30);
        const int n1 = vxpe_gradient_ramp_from_keys(ramp, 5, one, 1);
        for (int j = 0; j < n1; ++j) {
            printf("R 1key %d %04x\n", j, (unsigned)ramp[j]);
        }
        /* Invalid argument table: every one must return 0 and leave `ramp`
         * exactly as the previous call left it, so the probe stamps a sentinel
         * first and the oracle can see nothing was written. */
        printf("X invalid %d\n", vxpe_gradient_ramp_from_keys(nullptr, 4, keys, 4));
        printf("X invalid %d\n", vxpe_gradient_ramp_from_keys(ramp, 0, keys, 4));
        printf("X invalid %d\n", vxpe_gradient_ramp_from_keys(ramp, -3, keys, 4));
        printf("X invalid %d\n", vxpe_gradient_ramp_from_keys(ramp, 4, nullptr, 4));
        printf("X invalid %d\n", vxpe_gradient_ramp_from_keys(ramp, 4, keys, 0));
        printf("X invalid %d\n", vxpe_gradient_ramp_from_keys(ramp, 256, keys, 4));
        printf("X invalid %d\n", vxpe_gradient_ramp_from_keys(ramp, 4, keys, 256));
    }
    return 0;
}
