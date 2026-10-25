#include "graphics/VxpPalette2D.h"

#include <assert.h>
#include <stddef.h>

/* C99 compile + behaviour gate: the header must be usable from the default C
 * game template, and the indexed path must keep the framebuffer on-palette. */
int main(void) {
    uint16_t fb[24 * 24];
    int i;
    for (i = 0; i < 24 * 24; ++i) fb[i] = 0x1234u;

    VxpePalette2D palette;
    vxpe_pal_reset(&palette);
    assert(palette.count == 0);
    assert(vxpe_pal_add(&palette, 0x0000u) == 0);
    assert(vxpe_pal_add(&palette, 0xF800u) == 1);
    assert(vxpe_pal_add(&palette, 0x07E0u) == 2);
    assert(vxpe_pal_add(&palette, 0xFFFFu) == 3);
    assert(palette.count == 4);

    /* 0xE000 is a dim red; the luma-weighted metric must prefer the red entry
     * over black even though black is numerically closer in the raw 565 word. */
    assert(vxpe_pal_index(&palette, 0xE000u) == 1u);
    assert(vxpe_pal_index(&palette, 0x0000u) == 0u);
    /* Magenta: a plain RGB distance would answer white, the luma-weighted
     * metric the editor quantizes with answers red. */
    assert(vxpe_pal_index(&palette, 0xF9FFu) == 1u);

    VxpePalCache cache;
    vxpe_pal_cache_reset(&cache);
    assert(vxpe_pal_index_cached(&palette, &cache, 0xE000u) ==
           vxpe_pal_index(&palette, 0xE000u));

    /* Cached lookup has to be a pure function of the palette. */
    for (i = 0; i < 2048; ++i) {
        uint16_t probe = (uint16_t)(i * 131);
        assert(vxpe_pal_index_cached(&palette, &cache, probe) ==
               vxpe_pal_index(&palette, probe));
    }

    const uint16_t raw[VXPE_PALETTE_MAX + 4] = {
        0x0000u, 0xF800u, 0x07E0u, 0xFFFFu, 0x0000u, 0xF800u, 0x07E0u, 0xFFFFu,
        0x0000u, 0xF800u, 0x07E0u, 0xFFFFu, 0x0000u, 0xF800u, 0x07E0u, 0xFFFFu,
        0x0000u, 0xF800u, 0x07E0u, 0xFFFFu, 0x0000u, 0xF800u, 0x07E0u, 0xFFFFu,
        0x0000u, 0xF800u, 0x07E0u, 0xFFFFu, 0x0000u, 0xF800u, 0x07E0u, 0xFFFFu,
        0x1234u, 0x4321u, 0x5678u, 0x8765u
    };
    VxpePalette2D built;
    assert(vxpe_pal_from565(&built, raw, 4) == 4);
    assert(vxpe_pal_from565(&built, raw, -1) == 0);
    /* The 5-bit index plane caps the palette; the extra entries are dropped. */
    assert(vxpe_pal_from565(&built, raw, 40) == VXPE_PALETTE_MAX);
    assert(built.count == VXPE_PALETTE_MAX);

    /* 8x8 indexed sprite: index 0 is the transparent hole. */
    static const uint8_t idx[64] = {
        1, 1, 1, 1, 1, 1, 1, 1,
        1, 2, 2, 2, 2, 2, 2, 1,
        1, 2, 3, 3, 3, 3, 2, 1,
        1, 2, 3, 0, 0, 3, 2, 1,
        1, 2, 3, 0, 0, 3, 2, 1,
        1, 2, 3, 3, 3, 3, 2, 1,
        1, 2, 2, 2, 2, 2, 2, 1,
        1, 1, 1, 1, 1, 1, 1, 1
    };
    /* Rows 0..6 fully visible; row 7 keeps columns 0..4 only. */
    static const uint8_t mask[8] = {
        0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xF8u
    };
    VxpeSpritePal sprite;
    sprite.index = idx;
    sprite.mask = mask;
    sprite.width = 8;
    sprite.height = 8;
    sprite.stride = 0;
    sprite.transparent = 0;

    VxpeBlitPal op;
    op.src.x = 0; op.src.y = 0; op.src.w = 0; op.src.h = 0;
    op.dst_x = 4; op.dst_y = 4;
    op.tint565 = 0xFFFFu;
    op.alpha = 255;
    op.blend = VXPE_BLEND_COPY;
    op.flip_x = 0; op.flip_y = 0; op.dither = 0;
    op.clip_x = 0; op.clip_y = 0; op.clip_w = 0; op.clip_h = 0;
    vxpe_pal_blit(fb, 24, 24, &sprite, &palette, &op);
    assert(fb[4 * 24 + 4] == 0xF800u);    /* sprite (row 0, col 0) -> index 1 */
    assert(fb[6 * 24 + 6] == 0xFFFFu);    /* sprite (row 2, col 2) -> index 3 */
    assert(fb[7 * 24 + 7] == 0x1234u);    /* index 0 hole */
    assert(fb[11 * 24 + 9] == 0x1234u);   /* masked off by the 1-bit plane */
    assert(fb[3 * 24 + 3] == 0x1234u);    /* outside the sprite */

    /* Dithered alpha: coverage is hard pixels, so every write is a palette entry. */
    for (i = 0; i < 24 * 24; ++i) fb[i] = 0x0000u;
    op.dither = 1;
    op.alpha = 128;
    vxpe_pal_blit(fb, 24, 24, &sprite, &palette, &op);
    {
        int painted = 0;
        for (i = 0; i < 24 * 24; ++i) {
            uint16_t c = fb[i];
            assert(c == 0x0000u || c == 0xF800u || c == 0x07E0u || c == 0xFFFFu);
            if (c != 0x0000u) ++painted;
        }
        assert(painted > 0 && painted < 60);
    }

    /* Palette lock over mid grey (123,125,123): off a black/white ramp. */
    for (i = 0; i < 24 * 24; ++i) fb[i] = 0x7BE0u;
    vxpe_pal_lock_rect(&palette, &cache, fb, 24, 24, 2, 2, 20, 20);
    for (i = 0; i < 24; ++i) {
        int j;
        for (j = 0; j < 24; ++j) {
            uint16_t c = fb[i * 24 + j];
            int outside = (i < 2 || i >= 22 || j < 2 || j >= 22);
            int on_palette = c == 0x0000u || c == 0xF800u ||
                             c == 0x07E0u || c == 0xFFFFu;
            assert(outside || on_palette);
            if (outside) assert(c == 0x7BE0u);
        }
    }

    /* A dim red is bracketed by black (nearest) and red, so the dithered lock
     * alternates those two rather than flattening to black. */
    for (i = 0; i < 24 * 24; ++i) fb[i] = 0x7800u;
    vxpe_pal_lock_rect_dither(&palette, &cache, fb, 24, 24, 2, 2, 20, 20);
    {
        int black = 0;
        for (i = 2; i < 22; ++i) {
            int j;
            for (j = 2; j < 22; ++j) {
                uint16_t c = fb[i * 24 + j];
                assert(c == 0x0000u || c == 0xF800u ||
                       c == 0x07E0u || c == 0xFFFFu);
                if (c == 0x0000u) ++black;
            }
        }
        assert(black > 40 && black < 400);
    }

    /* Re-skin: the index plane is untouched, only the palette moves. */
    VxpePalette2D skinned;
    static const uint8_t swap[4] = {0, 3, 2, 1};
    vxpe_pal_remap(&skinned, &palette, swap, 0);
    assert(skinned.count == 4);
    assert(skinned.color[1] == 0xFFFFu);
    assert(skinned.color[3] == 0xF800u);
    static const uint8_t clamped[5] = {0, 99, 1, 2, 3};
    vxpe_pal_remap(&skinned, &palette, clamped, 5);
    assert(skinned.count == 5);
    assert(skinned.color[1] == 0x0000u);

    assert(vxpe_pal_shift565(0xF800u, 0, 256, 256) == 0xF800u);

    VxpeRamp2D ramp;
    vxpe_pal_ramp_default(&ramp);
    uint16_t steps[VXPE_PALETTE_MAX];
    int n = vxpe_pal_ramp(steps, 12, 0x07E0u, &ramp);
    assert(n == 12);
    assert(vxpe_pal_ramp(steps, 0, 0x07E0u, &ramp) == 0);
    assert(vxpe_pal_ramp(steps, 64, 0x07E0u, &ramp) == VXPE_PALETTE_MAX);

    assert(vxpe_bayer4[0] == 0u && vxpe_bayer4[15] == 5u);
    assert(vxpe_bayer8[0] == 0u && vxpe_bayer8[63] == 21u);

    /* Invalid arguments must be no-ops, never faults. */
    vxpe_pal_blit(fb, 24, 24, &sprite, &palette, &op);
    vxpe_pal_blit(fb, 24, 24, NULL, &palette, &op);
    vxpe_pal_blit(fb, 24, 24, &sprite, NULL, &op);
    vxpe_pal_blit(NULL, 24, 24, &sprite, &palette, &op);
    vxpe_pal_lock_rect(&palette, &cache, NULL, 24, 24, 0, 0, 8, 8);
    vxpe_pal_lock_rect(NULL, &cache, fb, 24, 24, 0, 0, 8, 8);
    vxpe_pal_lock_rect_dither(&palette, &cache, fb, 0, 24, 0, 0, 8, 8);
    vxpe_pal_remap(NULL, &palette, swap, 0);
    vxpe_pal_remap(&skinned, NULL, swap, 0);
    return 0;
}
