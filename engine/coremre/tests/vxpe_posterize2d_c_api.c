/*
 * C99 gate for VxpPosterize2D: the photo-to-pixel-art pipeline is public core
 * surface, so every struct field and entry point has to be reachable from
 * plain C - named fields, no C++ defaults - not just from the C++ build.
 */
#include "graphics/VxpPosterize2D.h"

#include <stddef.h>
#include <stdio.h>

static VxpePosterScratch g_scratch;
static VxpePalette2D g_palette;
static VxpePalCache g_cache;

int main(void) {
    static uint16_t fb[64 * 64];
    static uint16_t temp[64 * 64];
    VxpePosterizeOpts opts;
    int x, y, i, ok;

    vxpe_po_opts_default(&opts);
    opts.palette_max = 8;

    /* Tiny scene: blue sky, beige wall, dark ground. */
    for (y = 0; y < 32; ++y)
        for (x = 0; x < 64; ++x) fb[y * 64 + x] = 0x9EC8u;
    for (y = 32; y < 48; ++y)
        for (x = 0; x < 64; ++x) fb[y * 64 + x] = 0xC9A8u;
    for (y = 48; y < 64; ++y)
        for (x = 0; x < 64; ++x) fb[y * 64 + x] = 0x4A40u;

    vxpe_po_frame(fb, temp, 64, 64, &opts, &g_palette, &g_cache);

    ok = g_palette.count > 0 && g_palette.count <= 8;
    for (i = 0; i < 64 * 64 && ok; ++i) {
        int found = 0;
        for (x = 0; x < g_palette.count; ++x) {
            if (g_palette.color[x] == fb[i]) { found = 1; break; }
        }
        if (!found) ok = 0;
    }
    if (!ok) {
        printf("vxpe_posterize2d_c_api: FAILED (palette %d, stray colours)\n",
               g_palette.count);
        return 1;
    }

    /* Individual stages stay callable from C as well. */
    vxpe_po_grade(fb, 64, 64, &opts);
    vxpe_po_smooth(fb, temp, 64, 64, 1, 24);
    (void)vxpe_po_extract_palette(&g_palette, temp, 64, 64, 8, &g_scratch);
    (void)vxpe_po_snap_dither(&g_palette, &g_cache, 0x9EC8u, 3, 5, 160);

    printf("vxpe_posterize2d_c_api: OK (palette %d)\n", g_palette.count);
    return 0;
}
