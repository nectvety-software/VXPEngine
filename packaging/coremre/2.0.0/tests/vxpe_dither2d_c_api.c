/*
 * C99 gate for the Bayer dither API: the dither flag rides at the end of
 * VxpeBlit565 and the overlay entry point is new, so both have to be reachable
 * from plain C - every field named, no C++ defaults - not just from the C++
 * regression build.
 */
#include "graphics/VxpRender2D.h"

#include <stddef.h>

static VxpeSprite565 g_sprite;
static VxpeBlit565 g_op;

static void fill(uint16_t* p, int n, uint16_t v) {
    int i;
    for (i = 0; i < n; ++i) p[i] = v;
}

int main(void) {
    static uint16_t fb[64 * 64];
    static uint16_t px[16 * 16];
    int i, x, y;

    for (i = 0; i < 16 * 16; ++i) px[i] = 0xF800u;

    g_sprite.pixels = px;
    g_sprite.mask = NULL;
    g_sprite.width = 16;
    g_sprite.height = 16;
    g_sprite.stride = 16;
    g_sprite.opaque = 1;

    g_op.src.x = 0;
    g_op.src.y = 0;
    g_op.src.w = 0;
    g_op.src.h = 0;
    g_op.dst_x = 0;
    g_op.dst_y = 0;
    g_op.dst_w = 0;
    g_op.dst_h = 0;
    g_op.tint565 = 0xFFFFu;
    g_op.alpha = 136;
    g_op.blend = VXPE_BLEND_COPY;
    g_op.flip_x = 0;
    g_op.flip_y = 0;
    g_op.flip_d = 0;
    g_op.clip_x = 0;
    g_op.clip_y = 0;
    g_op.clip_w = 0;
    g_op.clip_h = 0;
    g_op.dither = 1;

    /* Identity path. Matrix row 0 is {0,8,2,10}, so at alpha 136 the even
     * columns of that row are owned and the odd ones are skipped. */
    fill(fb, 64 * 64, 0x0000u);
    vxpe2d_blit(fb, 64, 64, &g_sprite, &g_op);
    for (x = 0; x < 16; ++x) {
        const uint16_t want = ((x & 1) == 0) ? 0xF800u : 0x0000u;
        if (fb[x] != want) return 1;
    }
    for (i = 0; i < 16 * 16; ++i) if (fb[i] != 0x0000u && fb[i] != 0xF800u) return 2;

    /* Row 1 of the matrix is {12,4,14,6}: the ownership flips to the odd
     * columns, which is what makes the pattern a lattice rather than stripes. */
    for (x = 0; x < 16; ++x) {
        const uint16_t want = ((x & 1) == 1) ? 0xF800u : 0x0000u;
        if (fb[64 + x] != want) return 3;
    }

    /* Resampled path: the lattice stays in screen space at a destination
     * offset, so a scaled sprite does not drift against the overlay. */
    fill(fb, 64 * 64, 0x0000u);
    g_op.dst_x = 6;
    g_op.dst_y = 6;
    g_op.dst_w = 32;
    g_op.dst_h = 32;
    vxpe2d_blit(fb, 64, 64, &g_sprite, &g_op);
    for (x = 0; x < 32; ++x) {
        const uint16_t want = (((6 + x) & 1) == 0) ? 0xF800u : 0x0000u;
        if (fb[6 * 64 + (6 + x)] != want) return 4;
    }

    /* Overlay entry point. */
    fill(fb, 64 * 64, 0x0000u);
    vxpe2d_overlay_rect_dithered(fb, 64, 64, 0, 0, 8, 8, 0xFFFFu, 136, VXPE_BLEND_ALPHA);
    for (y = 0; y < 8; ++y) {
        for (x = 0; x < 8; ++x) {
            const uint16_t c = fb[y * 64 + x];
            if (c != 0x0000u && c != 0xFFFFu) return 5;
        }
    }
    vxpe2d_overlay_rect_dithered(fb, 64, 64, 0, 0, 8, 8, 0xFFFFu, 0, VXPE_BLEND_ALPHA);
    vxpe2d_overlay_rect_dithered(fb, 64, 64, 0, 0, 0, 0, 0xFFFFu, 136, VXPE_BLEND_ALPHA);
    vxpe2d_overlay_rect_dithered(NULL, 64, 64, 0, 0, 8, 8, 0xFFFFu, 136, VXPE_BLEND_ALPHA);
    for (y = 0; y < 8; ++y)
        for (x = 0; x < 8; ++x)
            if (fb[y * 64 + x] != 0x0000u && fb[y * 64 + x] != 0xFFFFu) return 6;

    /* The shared matrices are visible to C too, and one matrix is the whole
     * reason the fade, the blit and the gradient agree on a screen phase. */
    if (vxpe_bayer4[0] != 0 || vxpe_bayer4[1] != 8 || vxpe_bayer4[15] != 5) return 7;
    if (vxpe_bayer8[0] != 0 || vxpe_bayer8[63] != 21) return 8;

    return 0;
}
