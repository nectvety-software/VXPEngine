/*
 * C99 gate for VxpBlend2D.
 *
 * The extended mode ids live in VxpRender2D.h and the operation struct in
 * VxpBlend2D.h, both of which a game written against the default C template
 * includes directly. This file is compiled as C99, not C++: it names every field
 * of VxpeBlendOp and VxpeBlit565 by hand, so a struct that only works because of
 * a C++ default member initialiser, or a header that stops parsing as C, fails
 * here instead of in someone's release build.
 *
 * The values are the ones the C++ regression derives from the shader, repeated
 * independently: a mode that is only ever checked against itself would pass with
 * the formula transcribed wrong.
 */
#include "graphics/VxpBlend2D.h"
#include "graphics/VxpPalette2D.h"
#include "graphics/VxpRender2D.h"

#include <stddef.h>

#define PW 24
#define PH 24
#define GUARD 512

static uint16_t mk(int r, int g, int b) {
    return (uint16_t)(((r & 31) << 11) | ((g & 63) << 5) | (b & 31));
}

static int r5(uint16_t c) { return (c >> 11) & 31; }
static int g6(uint16_t c) { return (c >> 5) & 63; }
static int b5(uint16_t c) { return c & 31; }

static void fill16(uint16_t* p, int n, uint16_t v) {
    int i;
    for (i = 0; i < n; ++i) p[i] = v;
}

/* Every field named, in declaration order. A missing one is a compile error,
 * which is the point: the struct is part of the public C surface. */
static VxpeBlendOp make_op(uint8_t mode, uint8_t coverage, uint8_t dither,
                           uint8_t opaque, const uint8_t* mask) {
    VxpeBlendOp op;
    op.mode = mode;
    op.coverage = coverage;
    op.dither = dither;
    op.opaque = opaque;
    op.mask = mask;
    return op;
}

static uint16_t fb[PH * PW];
static uint16_t layer[40 * 40];
static uint8_t index_plane[8 * 8];
static uint8_t vis_mask[8];

int main(void) {
    VxpePalette2D pal;
    VxpeBlendOp op;
    int i, x, dirty, painted;

    /* --- the mode ids are visible to C and kept their ABI ------------------- */
    if (VXPE_BLEND_COPY != 0 || VXPE_BLEND_ALPHA != 1) return 1;
    if (VXPE_BLEND_ADD != 2 || VXPE_BLEND_MULTIPLY != 3) return 2;
    if (VXPE_BLEND_DARKEN != 4 || VXPE_BLEND_LUMINOSITY != 20) return 3;
    if (VXPE_BLEND_OVERLAY != 10 || VXPE_BLEND_SOFT_LIGHT != 11) return 4;

    /* --- scalar blends, at the values the shader's formulas give ------------ */
    if (vxpe_blend565(mk(21, 42, 21), mk(10, 0, 0), VXPE_BLEND_DARKEN) != mk(10, 0, 0)) return 5;
    if (vxpe_blend565(mk(21, 42, 21), mk(10, 0, 0), VXPE_BLEND_LIGHTEN) != mk(21, 42, 21)) return 6;
    if (vxpe_blend565(mk(31, 63, 31), mk(10, 20, 10), VXPE_BLEND_MULTIPLY) != mk(10, 20, 10)) return 7;
    if (vxpe_blend565(mk(20, 40, 20), mk(20, 40, 20), VXPE_BLEND_ADD) != mk(31, 63, 31)) return 8;
    if (vxpe_blend565(mk(12, 24, 12), mk(20, 40, 20), VXPE_BLEND_SCREEN) != mk(24, 49, 24)) return 9;
    /* Overlay's two doubled branches, either side of the half-lit base. */
    if (vxpe_blend565(mk(15, 30, 15), mk(20, 40, 20), VXPE_BLEND_OVERLAY) != mk(19, 38, 19)) return 10;
    if (vxpe_blend565(mk(16, 32, 16), mk(20, 40, 20), VXPE_BLEND_OVERLAY) != mk(20, 40, 20)) return 11;
    /* Hard light picks its branch from the blend, so the same pair differs. */
    if (vxpe_blend565(mk(15, 30, 15), mk(20, 40, 20), VXPE_BLEND_HARD_LIGHT) != mk(20, 39, 20)) return 12;
    if (vxpe_blend565(mk(8, 16, 8), mk(0, 0, 0), VXPE_BLEND_SOFT_LIGHT) != mk(2, 4, 2)) return 13;
    if (vxpe_blend565(mk(8, 16, 8), mk(31, 63, 31), VXPE_BLEND_SOFT_LIGHT) != mk(14, 28, 14)) return 14;
    if (vxpe_blend565(mk(8, 16, 8), mk(0, 0, 0), VXPE_BLEND_COLOR_BURN) != mk(0, 0, 0)) return 15;
    if (vxpe_blend565(mk(8, 16, 8), mk(31, 63, 31), VXPE_BLEND_COLOR_DODGE) != mk(31, 63, 31)) return 16;
    if (vxpe_blend565(mk(8, 16, 8), mk(0, 0, 0), VXPE_BLEND_DIVIDE) != mk(31, 63, 31)) return 17;
    if (vxpe_blend565(mk(4, 8, 4), mk(20, 40, 20), VXPE_BLEND_SUBTRACT) != mk(0, 0, 0)) return 18;
    if (vxpe_blend565(mk(20, 40, 20), mk(4, 8, 4), VXPE_BLEND_DIFFERENCE) != mk(16, 32, 16)) return 19;
    /* An id past the table is the editor's switch default: NORMAL. */
    if (vxpe_blend565(mk(1, 2, 1), mk(24, 48, 24), 200) != mk(24, 48, 24)) return 20;

    /* --- coverage: the weights must not be interchangeable ------------------ */
    if (vxpe_blend_cover565(mk(10, 20, 10), mk(30, 60, 30), VXPE_BLEND_COPY, 0)
            != mk(10, 20, 10)) return 21;
    if (vxpe_blend_cover565(mk(10, 20, 10), mk(30, 60, 30), VXPE_BLEND_COPY, 255)
            != mk(30, 60, 30)) return 22;
    if (r5(vxpe_blend_cover565(mk(10, 20, 10), mk(30, 60, 30), VXPE_BLEND_COPY, 64)) != 15) return 23;
    if (g6(vxpe_blend_cover565(mk(10, 20, 10), mk(30, 60, 30), VXPE_BLEND_COPY, 64)) != 30) return 24;

    /* --- the HLS modes are the core's one model, reachable from C ----------- */
    if (vxpe_blend565(mk(0, 0, 0), mk(31, 0, 0), VXPE_BLEND_HUE) != mk(0, 0, 0)) return 25;
    if (vxpe_blend565(mk(31, 0, 0), mk(0, 0, 0), VXPE_BLEND_LUMINOSITY) != mk(0, 0, 0)) return 26;

    /* --- a layer rectangle, clipped ---------------------------------------- */
    for (i = 0; i < 40 * 40; ++i) layer[i] = mk(31, 63, 31);
    op = make_op(VXPE_BLEND_COPY, 255, 0, 0, NULL);
    fill16(fb, PW * PH, mk(0, 0, 0));
    vxpe2d_blend_rect(fb, PW, PH, layer, 40, 40, 40, 10, 10, &op);
    painted = 0;
    for (i = 0; i < PW * PH; ++i) if (fb[i] == mk(31, 63, 31)) ++painted;
    if (painted != 14 * 14) return 27;
    if (fb[(10 + 13) * PW + 10 + 13] != mk(31, 63, 31)) return 28;
    if (fb[9 * PW + 9] != mk(0, 0, 0)) return 29;

    /* A mode id that the blitter only learned through the shared dispatcher,
     * from C, through vxpe2d_blit rather than the layer entry point. */
    {
        static uint16_t atlas[16 * 16];
        VxpeSprite565 sprite;
        VxpeBlit565 blit;
        for (i = 0; i < 16 * 16; ++i) atlas[i] = mk(20, 40, 20);
        sprite.pixels = atlas;
        sprite.mask = NULL;
        sprite.width = 16;
        sprite.height = 16;
        sprite.stride = 16;
        sprite.opaque = 1;
        blit.src.x = 0; blit.src.y = 0; blit.src.w = 0; blit.src.h = 0;
        blit.dst_x = 2; blit.dst_y = 3; blit.dst_w = 0; blit.dst_h = 0;
        blit.tint565 = 0xFFFFu;
        blit.alpha = 255;
        blit.blend = VXPE_BLEND_SCREEN;
        blit.flip_x = 0; blit.flip_y = 0; blit.flip_d = 0;
        blit.clip_x = 0; blit.clip_y = 0; blit.clip_w = 0; blit.clip_h = 0;
        blit.dither = 0;
        fill16(fb, PW * PH, mk(12, 24, 12));
        vxpe2d_blit(fb, PW, PH, &sprite, &blit);
        if (fb[3 * PW + 2] != vxpe_blend565(mk(12, 24, 12), mk(20, 40, 20), VXPE_BLEND_SCREEN)) return 30;
        if (fb[18 * PW + 17] != vxpe_blend565(mk(12, 24, 12), mk(20, 40, 20), VXPE_BLEND_SCREEN)) return 31;
        if (fb[2 * PW + 1] != mk(12, 24, 12)) return 32;
    }

    /* --- the dither phase is screen anchored, in the same matrix ------------ */
    fill16(fb, PW * PH, mk(0, 0, 0));
    op = make_op(VXPE_BLEND_COPY, 128, 1, 0, NULL);
    vxpe2d_blend_rect(fb, PW, PH, layer, 40, 40, 40, 0, 0, &op);
    for (x = 0; x < 4; ++x) {
        /* Matrix row 0 is {0,8,2,10}: coverage 128 owns columns 0 and 2. */
        if ((fb[x] == mk(31, 63, 31)) != ((x & 1) == 0)) return 33;
        /* Row 1 is {12,4,14,6}: the lattice flips to columns 1 and 3. */
        if ((fb[PW + x] == mk(31, 63, 31)) != ((x & 1) == 1)) return 34;
    }
    /* Coverage 255 must own every cell, dither or no dither. */
    fill16(fb, PW * PH, mk(0, 0, 0));
    op = make_op(VXPE_BLEND_COPY, 255, 1, 0, NULL);
    vxpe2d_blend_rect(fb, PW, PH, layer, 40, 40, 40, 0, 0, &op);
    if (fb[0] != mk(31, 63, 31) || fb[PW + 1] != mk(31, 63, 31)) return 35;

    /* --- the visibility mask, MSB first, with the opaque override ----------- */
    for (i = 0; i < 8 * 8; ++i) index_plane[i] = 1;
    for (i = 0; i < 8; ++i) vis_mask[i] = 0;
    vis_mask[0] = 0x80u;   /* (0, 0) */
    vis_mask[7] = 0x01u;   /* (7, 7), bit 63 */
    vxpe_pal_reset(&pal);
    vxpe_pal_add(&pal, mk(0, 0, 0));
    vxpe_pal_add(&pal, mk(31, 63, 31));
    vxpe_pal_add(&pal, mk(0, 0, 31));
    fill16(fb, PW * PH, mk(0, 0, 31));
    op = make_op(VXPE_BLEND_COPY, 255, 0, 0, vis_mask);
    vxpe2d_blend_rect_pal(fb, PW, PH, index_plane, 8, 8, 0, &pal, 0, 4, 5, &op);
    painted = 0;
    for (i = 0; i < PW * PH; ++i) if (fb[i] == mk(31, 63, 31)) ++painted;
    if (painted != 2) return 36;
    if (fb[5 * PW + 4] != mk(31, 63, 31)) return 37;
    if (fb[12 * PW + 11] != mk(31, 63, 31)) return 38;
    op = make_op(VXPE_BLEND_COPY, 255, 0, 1, vis_mask);
    fill16(fb, PW * PH, mk(0, 0, 31));
    vxpe2d_blend_rect_pal(fb, PW, PH, index_plane, 8, 8, 0, &pal, 0, 4, 5, &op);
    painted = 0;
    for (i = 0; i < PW * PH; ++i) if (fb[i] == mk(31, 63, 31)) ++painted;
    if (painted != 64) return 39;

    /* An out-of-range index and the transparent index both leave the target. */
    index_plane[0] = 200;
    index_plane[1] = 0;
    op = make_op(VXPE_BLEND_COPY, 255, 0, 1, NULL);
    fill16(fb, PW * PH, mk(0, 0, 31));
    vxpe2d_blend_rect_pal(fb, PW, PH, index_plane, 8, 8, 0, &pal, 0, 0, 0, &op);
    if (fb[0] != mk(0, 0, 31)) return 40;
    if (fb[1] != mk(0, 0, 31)) return 41;
    if (fb[2 * PW + 2] != mk(31, 63, 31)) return 42;
    index_plane[0] = 1;
    index_plane[1] = 1;

    /* --- guard band: the clamps are the difference between a clipped draw and
     * a write past the end of the framebuffer. */
    {
        static uint16_t guarded[GUARD + PW * PH + GUARD];
        uint16_t* win = guarded + GUARD;
        for (i = 0; i < GUARD + PW * PH + GUARD; ++i) guarded[i] = 0xA5A5u;
        op = make_op(VXPE_BLEND_COPY, 255, 0, 0, NULL);
        vxpe2d_blend_rect(win, PW, PH, layer, 40, 40, 40, 10, 10, &op);
        vxpe2d_blend_rect_pal(win, PW, PH, index_plane, 8, 8, 8, &pal, 0, PW + 3, PH + 5, &op);
        vxpe2d_blend_rect(win, PW, PH, layer, 40, 40, 40, -40, -40, &op);
        dirty = 0;
        for (i = 0; i < GUARD; ++i) {
            if (guarded[i] != 0xA5A5u) ++dirty;
            if (guarded[GUARD + PW * PH + i] != 0xA5A5u) ++dirty;
        }
        if (dirty != 0) return 43;
        painted = 0;
        for (i = 0; i < PW * PH; ++i) if (win[i] == 0xA5A5u) ++painted;
        if (painted != PW * PH - 14 * 14) return 44;
    }

    /* Degenerate arguments must be survived rather than dereferenced. */
    op = make_op(VXPE_BLEND_COPY, 255, 0, 0, NULL);
    vxpe2d_blend_rect(NULL, PW, PH, layer, 4, 4, 4, 0, 0, &op);
    vxpe2d_blend_rect(fb, PW, PH, NULL, 4, 4, 4, 0, 0, &op);
    vxpe2d_blend_rect(fb, PW, PH, layer, 0, 4, 4, 0, 0, &op);
    vxpe2d_blend_rect(fb, PW, PH, layer, 4, 4, 4, 0, 0, NULL);
    vxpe2d_blend_rect_pal(fb, PW, PH, NULL, 4, 4, 4, &pal, 0, 0, 0, &op);
    vxpe2d_blend_rect_pal(fb, PW, PH, index_plane, 4, 4, 4, NULL, 0, 0, 0, &op);
    op = make_op(VXPE_BLEND_SCREEN, 0, 0, 0, NULL);
    fill16(fb, PW * PH, mk(3, 3, 3));
    vxpe2d_blend_rect(fb, PW, PH, layer, 8, 8, 8, 0, 0, &op);
    for (i = 0; i < PW * PH; ++i) if (fb[i] != mk(3, 3, 3)) return 45;

    /* The palette-side HLS helpers the four HSL modes are built on. The round
     * trip is integer, so it is graded with a tolerance rather than equality. */
    {
        static const uint16_t probes[4] = {0xF800u, 0x07E0u, 0x739Eu, 0x52F8u};
        VxpeHls h;
        for (i = 0; i < 4; ++i) {
            uint16_t back;
            int d;
            vxpe_pal_hls(probes[i], &h);
            back = vxpe_pal_from_hls(&h);
            d = r5(back) - r5(probes[i]); if (d < 0) d = -d;
            if (d > 2) return 46;
            d = g6(back) - g6(probes[i]); if (d < 0) d = -d;
            if (d > 2) return 47;
            d = b5(back) - b5(probes[i]); if (d < 0) d = -d;
            if (d > 2) return 48;
        }
    }
    return 0;
}
