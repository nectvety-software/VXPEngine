/*
 * Pixel-art contact sheet.
 *
 * The regression tests prove the arithmetic cell by cell. This proves the thing
 * a pixel artist actually judges: whether the technique reads the way the
 * documentation claims when it is simply looked at. Every panel draws with the
 * same calls a game uses - vxpe2d_blit, vxpe_pal_blit, the dithered overlay and
 * gradient, the palette lock, the subpixel walker - and the paired panels put
 * the plain path on the left and the pixel-art path on the right, at the same
 * scale over the same background, so the only difference a reviewer can see is
 * the one under discussion.
 *
 * The invariants are asserted here too, because a sheet nobody checks is a
 * decoration: an ordered dither must invent no colour, a palette lock must land
 * every pixel on the palette, and a re-skin must actually change the picture.
 *
 * Output goes to argv[1] (default pixelart_sheet.ppm) and
 * reports/harness_pixelart_sheet.py converts it to PNG for review.
 */
#include "graphics/VxpRender2D.h"
#include "graphics/VxpPalette2D.h"
#include "graphics/VxpPixelFont.h"
#include "graphics/VxpSubpix2D.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

constexpr int SHEET_W = 640, SHEET_H = 768;
constexpr int PANEL_W = 320, PANEL_H = 240, CAPTION_H = 16;
constexpr int HALF_W = 160;
constexpr int FIG = 24;

/* Palette layout, shared by the index plane and every panel that reads it:
 * 0 is the hole index, 1 is the outline, 2..8 the cloak ramp, 9..14 the flame
 * ramp and 15..20 the stone ramp. The ramps come out of vxpe_pal_ramp, so the
 * sheet shows the hue drift rather than a hand-picked list. */
constexpr uint8_t kHole = 0, kOutline = 1, kCloak0 = 2, kFlame0 = 9, kStone0 = 15;

uint16_t gSheet[SHEET_W * SHEET_H];
uint16_t gScratch[HALF_W * PANEL_H];
uint8_t gIndex[FIG * FIG];
uint16_t gPixels[FIG * FIG];
uint8_t gMask[(FIG * FIG + 7) / 8];
uint16_t gStone[6];
VxpePalette2D gEmber{}, gFrost{}, gPoison{};
VxpeSprite565 gFigure{};
VxpeSpritePal gFigurePal{};
int gFailures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++gFailures;
    }
}

uint16_t rgb(int r, int g, int b) { return vxpe2d_rgb565((uint8_t)r, (uint8_t)g, (uint8_t)b); }

/* --- palettes and the figure --------------------------------------------- */
void build_palettes() {
    VxpeRamp2D cfg;
    vxpe_pal_ramp_default(&cfg);
    uint16_t cloak[7], flame[6];
    vxpe_pal_ramp(cloak, 7, rgb(150, 44, 34), &cfg);
    vxpe_pal_ramp(flame, 6, rgb(255, 196, 64), &cfg);
    /* The stone ramp is drawn with the same preset, so the ground and the figure
     * agree about what a shadow looks like. */
    vxpe_pal_ramp(gStone, 6, rgb(108, 116, 132), &cfg);

    vxpe_pal_reset(&gEmber);
    vxpe_pal_add(&gEmber, rgb(8, 6, 12));            /* 0: hole, never drawn */
    vxpe_pal_add(&gEmber, rgb(24, 12, 20));          /* 1: outline */
    for (int i = 0; i < 7; ++i) vxpe_pal_add(&gEmber, cloak[i]);
    for (int i = 0; i < 6; ++i) vxpe_pal_add(&gEmber, flame[i]);
    for (int i = 0; i < 6; ++i) vxpe_pal_add(&gEmber, gStone[i]);

    /* Re-skins: one index plane, three palettes. A hue rotation of 512 of 1024
     * is half a turn, so the ember cloak comes out cyan without touching a
     * pixel of art. */
    vxpe_pal_reset(&gFrost);
    vxpe_pal_reset(&gPoison);
    for (int i = 0; i < gEmber.count; ++i) {
        vxpe_pal_add(&gFrost, vxpe_pal_shift565(gEmber.color[i], 512, 232, 256));
        vxpe_pal_add(&gPoison, vxpe_pal_shift565(gEmber.color[i], 300, 256, 208));
    }
}

/* A hooded lantern-bearer shaded by distance from its own light source, which
 * is the standard pixel-art move: the ramp index is a lighting value, not a
 * region id. Silhouette pixels take the darkest entry so the shape holds against
 * a bright background. */
void build_figure() {
    for (int y = 0; y < FIG; ++y) {
        for (int x = 0; x < FIG; ++x) {
            int tone = kHole;
            const int dxh = x - 11, dyh = y - 7;
            const int hood_r = dxh * dxh + dyh * dyh * 2;
            const bool head = y >= 2 && y <= 11 && hood_r <= 40;
            const int dxc = x - 11;
            const bool cloak = y >= 10 && y <= 22 &&
                               dxc * dxc <= 30 - (y > 18 ? (y - 18) * 2 : 0);
            const bool arm = y >= 13 && y <= 16 && x >= 15 && x <= 17;
            const bool lantern = (x - 19) * (x - 19) + (y - 15) * (y - 15) <= 5;
            if (head || cloak || arm) {
                const int d2 = (x - 19) * (x - 19) + (y - 15) * (y - 15);
                const int t = d2 < 24 ? 6 : d2 < 60 ? 5 : d2 < 110 ? 4
                            : d2 < 180 ? 3 : d2 < 260 ? 2 : 1;
                tone = kCloak0 + t - 1;
                const bool border = y == 2 || y == 22 ||
                    (head && hood_r > 28) ||
                    (cloak && !head && dxc * dxc > 20);
                if (border) tone = kOutline;
            } else if (lantern) {
                tone = (uint8_t)(kFlame0 + ((x + y) & 1));
            }
            gIndex[y * FIG + x] = (uint8_t)tone;
        }
    }
    /* The 565 twin of the same plane, plus the mask both blitters read. */
    std::memset(gMask, 0, sizeof(gMask));
    for (int i = 0; i < FIG * FIG; ++i) {
        const uint8_t idx = gIndex[i];
        gPixels[i] = gEmber.color[idx];
        if (idx != kHole) gMask[i >> 3] |= (uint8_t)(0x80u >> (i & 7));
    }
    gFigure.pixels = gPixels; gFigure.mask = gMask;
    gFigure.width = FIG; gFigure.height = FIG; gFigure.stride = FIG; gFigure.opaque = 0;
    gFigurePal.index = gIndex; gFigurePal.mask = nullptr;
    gFigurePal.width = FIG; gFigurePal.height = FIG; gFigurePal.stride = FIG;
    gFigurePal.transparent = kHole;
}

/* --- sheet furniture ----------------------------------------------------- */
int panel_x(int col) { return col * PANEL_W; }
int panel_y(int row) { return row * (PANEL_H + CAPTION_H); }

VxpeFontStyle label_style(uint16_t ink) {
    VxpeFontStyle st;
    vxpe_font_style_default(&st);
    st.scale = 1;
    st.color565 = ink;
    st.shadow565 = rgb(10, 8, 16);
    return st;
}

void caption(int col, int row, const char* text) {
    const VxpeFontStyle st = label_style(rgb(232, 226, 206));
    vxpe_font_draw(gSheet, SHEET_W, SHEET_H, panel_x(col) + 4, panel_y(row) + 2, text, &st,
                   VxpeRectI{0, 0, SHEET_W, SHEET_H});
}

void subcaption(int x, int y, const char* text) {
    const VxpeFontStyle st = label_style(rgb(198, 192, 174));
    const VxpeRectI clip{(int16_t)(x - 4), (int16_t)(y - 2),
                        (int16_t)(SHEET_W - x + 8), (int16_t)(SHEET_H - y)};
    vxpe_font_draw(gSheet, SHEET_W, SHEET_H, x, y, text, &st, clip);
}

/* Pixels inside a sheet rectangle that are neither what was already there nor
 * one of the given colours - the "invented a colour" test, run on the image
 * rather than on a synthetic framebuffer. Both buffers are sheet rectangles of
 * the same size, so the geometry cannot disagree with itself. */
int count_invented(const uint16_t* before, int before_stride,
                   int ox, int oy, int w, int h,
                   const VxpePalette2D* allowed) {
    int n = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const uint16_t c = gSheet[(size_t)(oy + y) * SHEET_W + (ox + x)];
            if (c == before[(size_t)y * before_stride + x]) continue;
            bool known = false;
            for (int i = 0; i < allowed->count; ++i)
                if (c == allowed->color[i]) known = true;
            if (!known) ++n;
        }
    }
    return n;
}

void copy_rect(uint16_t* dst, int dst_stride, int ox, int oy, int w, int h) {
    for (int y = 0; y < h; ++y)
        std::memcpy(dst + (size_t)y * dst_stride,
                    gSheet + (size_t)(oy + y) * SHEET_W + ox,
                    (size_t)w * sizeof(uint16_t));
}

/* Pixels a step actually moved. "Invented 0 colours" is also what a step that
 * drew nothing at all reports, so every no-invention claim on this sheet is
 * paired with a change count over the same rectangle. An empty clip is exactly
 * the mistake this catches. */
int count_changed(const uint16_t* before, int before_stride,
                  int ox, int oy, int w, int h) {
    int n = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (gSheet[(size_t)(oy + y) * SHEET_W + (ox + x)] !=
                before[(size_t)y * before_stride + x]) ++n;
        }
    }
    return n;
}

int count_off_palette(int ox, int oy, int w, int h, const VxpePalette2D* palette) {
    int n = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const uint16_t c = gSheet[(size_t)(oy + y) * SHEET_W + (ox + x)];
            bool known = false;
            for (int i = 0; i < palette->count; ++i)
                if (c == palette->color[i]) known = true;
            if (!known) ++n;
        }
    }
    return n;
}

/* clip is a rectangle in framebuffer coordinates, because that is what the
 * blitter reads: passing only a size would clip every panel right of x=0. */
void blit_figure565(int ox, int oy, int scale, uint8_t alpha, uint8_t blend, int dither,
                    int clip_x, int clip_y, int clip_w, int clip_h) {
    VxpeBlit565 op{};
    op.dst_x = (int16_t)ox;
    op.dst_y = (int16_t)oy;
    op.dst_w = (uint16_t)(FIG * scale);
    op.dst_h = (uint16_t)(FIG * scale);
    op.tint565 = 0xFFFFu;
    op.alpha = alpha;
    op.blend = blend;
    op.dither = (uint8_t)dither;
    op.clip_x = (int16_t)clip_x;
    op.clip_y = (int16_t)clip_y;
    op.clip_w = (uint16_t)clip_w;
    op.clip_h = (uint16_t)clip_h;
    vxpe2d_blit(gSheet, SHEET_W, SHEET_H, &gFigure, &op);
}

/*
 * The indexed path is 1:1 by design - VxpeBlitPal has no destination size - so a
 * magnified figure on this sheet is painted straight from the index plane at the
 * palette's colours, which is the same lookup the blitter does per pixel. The
 * 1:1 branch below is the real vxpe_pal_blit call, and it is the one the P4
 * comparison uses for the ember skin.
 */
void draw_figure_indexed(const VxpePalette2D* palette, int ox, int oy, int scale) {
    if (scale <= 1) {
        VxpeBlitPal op{};
        op.dst_x = (int16_t)ox;
        op.dst_y = (int16_t)oy;
        op.tint565 = 0xFFFFu;
        op.alpha = 255u;
        op.blend = VXPE_BLEND_COPY;
        vxpe_pal_blit(gSheet, SHEET_W, SHEET_H, &gFigurePal, palette, &op);
        return;
    }
    for (int y = 0; y < FIG; ++y) {
        for (int x = 0; x < FIG; ++x) {
            const uint8_t idx = gIndex[y * FIG + x];
            if (idx == kHole) continue;
            vxpe2d_fill_rect(gSheet, SHEET_W, SHEET_H, ox + x * scale, oy + y * scale,
                             scale, scale, palette->color[idx]);
        }
    }
}

/* Small scene: sky, a lit floor band and the figure standing on it. Used by the
 * fade and lock panels, where the point is what an effect does to real content
 * rather than to a flat wash. */
void draw_scene(int ox, int oy, int w, int h, int dithered_sky) {
    if (dithered_sky)
        vxpe2d_gradient_vertical_dithered(gSheet, SHEET_W, SHEET_H, ox, oy, w, h * 3 / 4,
                                          rgb(18, 26, 62), rgb(96, 168, 190));
    else
        vxpe2d_gradient_vertical(gSheet, SHEET_W, SHEET_H, ox, oy, w, h * 3 / 4,
                                 rgb(18, 26, 62), rgb(96, 168, 190));
    vxpe2d_fill_rect(gSheet, SHEET_W, SHEET_H, ox, oy + h * 3 / 4, w, h / 4, gStone[2]);
    for (int i = 0; i < w; i += 16) {
        vxpe2d_fill_rect(gSheet, SHEET_W, SHEET_H, ox + i, oy + h * 3 / 4, 1, h / 4, gStone[0]);
        vxpe2d_fill_rect(gSheet, SHEET_W, SHEET_H, ox + i, oy + h * 3 / 4 + 8, 16, 1, gStone[1]);
    }
    const int fx = ox + w / 2 - FIG / 2, fy = oy + h * 3 / 4 - FIG;
    copy_rect(gScratch, FIG, fx, fy, FIG, FIG);
    blit_figure565(fx, fy, 1, 255, VXPE_BLEND_COPY, 0, ox, oy, w, h);
    /* A scene whose figure was clipped away by mistake still looks like a scene,
     * so the standing sprite is counted rather than assumed. */
    check(count_changed(gScratch, FIG, fx, fy, FIG, FIG) >= 100,
          "the scene's standing figure actually landed on the sheet");
}

/* --- panels -------------------------------------------------------------- */

void panel_alpha_pair(int row) {
    const int ox = panel_x(0), oy = panel_y(row) + CAPTION_H;
    caption(0, row, "P1 SPRITE AT ALPHA 136: BLEND (left) vs BAYER 4x4 (right)");
    VxpePalette2D sprite_pal = gEmber;
    for (int half = 0; half < 2; ++half) {
        const int hx = ox + half * HALF_W;
        vxpe2d_gradient_vertical(gSheet, SHEET_W, SHEET_H, hx, oy, HALF_W, PANEL_H,
                                 rgb(64, 56, 72), rgb(28, 24, 36));
        copy_rect(gScratch, HALF_W, hx, oy, HALF_W, PANEL_H);
        blit_figure565(hx + (HALF_W - FIG * 4) / 2, oy + (PANEL_H - FIG * 4) / 2, 4,
                       136, VXPE_BLEND_ALPHA, half, hx, oy, HALF_W, PANEL_H);
        const int changed = count_changed(gScratch, HALF_W, hx, oy, HALF_W, PANEL_H);
        const int invented = count_invented(gScratch, HALF_W, hx, oy, HALF_W, PANEL_H,
                                            &sprite_pal);
        std::printf("P1 %s sprite: %d of %d pixels changed, %d of them invented\n",
                    half ? "bayer" : "blend", changed, HALF_W * PANEL_H, invented);
        /* The figure covers ~3.8k pixels magnified and the dithered half keeps
         * just under half of them, so 1000 is below both and far above a clip
         * that let only an edge through. */
        check(changed > 1000, "both halves of the alpha pair have a sprite in them");
        if (half) check(invented == 0, "the bayer blit invents no colour on the sheet");
        else check(invented > 400, "the blended blit really does mix new colours in");
    }
    subcaption(ox + 6, oy + 6, "blend");
    subcaption(ox + HALF_W + 6, oy + 6, "bayer");
}

void panel_fade_pair(int row) {
    const int ox = panel_x(1), oy = panel_y(row) + CAPTION_H;
    caption(1, row, "P2 DUSK FADE OVER A SCENE: BLEND (left) vs BAYER (right)");
    VxpePalette2D dusk;
    const uint16_t dusk565 = rgb(20, 12, 34);
    vxpe_pal_reset(&dusk);
    vxpe_pal_add(&dusk, dusk565);
    for (int half = 0; half < 2; ++half) {
        const int hx = ox + half * HALF_W;
        draw_scene(hx, oy, HALF_W, PANEL_H, 1);
        copy_rect(gScratch, HALF_W, hx, oy, HALF_W, PANEL_H);
        if (half)
            vxpe2d_overlay_rect_dithered(gSheet, SHEET_W, SHEET_H, hx, oy, HALF_W, PANEL_H,
                                         dusk565, 150, VXPE_BLEND_ALPHA);
        else
            vxpe2d_overlay_rect(gSheet, SHEET_W, SHEET_H, hx, oy, HALF_W, PANEL_H,
                                dusk565, 150, VXPE_BLEND_ALPHA);
        const int changed = count_changed(gScratch, HALF_W, hx, oy, HALF_W, PANEL_H);
        const int invented = count_invented(gScratch, HALF_W, hx, oy, HALF_W, PANEL_H, &dusk);
        std::printf("P2 %s fade: %d of %d pixels changed, %d of them invented\n",
                    half ? "bayer" : "blend", changed, HALF_W * PANEL_H, invented);
        check(changed > 4000, "both halves of the fade pair are actually tinted");
        if (half) check(invented == 0, "the bayer fade leaves every pixel in the scene");
        else check(invented > 4000, "the blended fade really does repaint the whole scene");
    }
    subcaption(ox + 6, oy + PANEL_H - 14, "blend");
    subcaption(ox + HALF_W + 6, oy + PANEL_H - 14, "bayer");
}

void panel_gradient_pair(int row) {
    const int ox = panel_x(0), oy = panel_y(row) + CAPTION_H;
    caption(0, row, "P3 SKY BAND 320x90: PLAIN (top) vs BAYER DITHERED (bottom)");
    vxpe2d_gradient_vertical(gSheet, SHEET_W, SHEET_H, ox, oy, PANEL_W, 90,
                             rgb(16, 28, 64), rgb(72, 168, 192));
    vxpe2d_gradient_vertical_dithered(gSheet, SHEET_W, SHEET_H, ox, oy + 110, PANEL_W, 90,
                                      rgb(16, 28, 64), rgb(72, 168, 192));
    /* A band this shallow spans few 565 levels, so the plain version is the one
     * with visible stripes. Counting the level changes down one column turns
     * that into a number instead of an opinion. */
    int steps_plain = 0, steps_dither = 0;
    for (int y = 1; y < 90; ++y) {
        if (gSheet[(size_t)(oy + y) * SHEET_W + ox + 8] !=
            gSheet[(size_t)(oy + y - 1) * SHEET_W + ox + 8]) ++steps_plain;
        if (gSheet[(size_t)(oy + 110 + y) * SHEET_W + ox + 8] !=
            gSheet[(size_t)(oy + 110 + y - 1) * SHEET_W + ox + 8]) ++steps_dither;
    }
    std::printf("P3 colour changes down one column: plain %d | dithered %d\n",
                steps_plain, steps_dither);
    check(steps_dither > steps_plain,
          "the dithered band breaks its stripes into more levels than the plain one");
    subcaption(ox + 4, oy + 2, "plain");
    subcaption(ox + 4, oy + 112, "bayer");
}

void panel_reskin(int row) {
    const int ox = panel_x(1), oy = panel_y(row) + CAPTION_H;
    caption(1, row, "P4 ONE INDEX PLANE, THREE PALETTES: EMBER / FROST / POISON");
    int visible = 0;
    for (int i = 0; i < FIG * FIG; ++i) visible += (gIndex[i] != kHole);
    draw_figure_indexed(&gEmber, ox + 12, oy + 34, 4);
    draw_figure_indexed(&gFrost, ox + 122, oy + 34, 4);
    draw_figure_indexed(&gPoison, ox + 232, oy + 34, 3);
    /* The real 1:1 indexed blitter, directly under the ember swatch it shares a
     * plane with, so the sheet shows the device-scale output next to the ×4
     * magnification rather than stranded in a corner. */
    const int ux = ox + 12, uy = oy + 34 + FIG * 4 + 26;
    copy_rect(gScratch, FIG, ux, uy, FIG, FIG);
    draw_figure_indexed(&gEmber, ux, uy, 1);
    const int landed = count_changed(gScratch, FIG, ux, uy, FIG, FIG);
    std::printf("P4 1:1 vxpe_pal_blit landed %d pixels of %d drawn cells\n", landed, visible);
    check(landed == visible, "the 1:1 indexed blit covers exactly the non-hole cells");

    /* Two numbers, both about the claim being made. A hue rotation has to repaint
     * the drawn cells rather than a corner of them, and a re-skin that leaves a
     * palette entry alone is a re-skin that cannot change that part of the art. */
    int frost_repainted = 0;
    for (int y = 0; y < FIG * 4; ++y) {
        for (int x = 0; x < FIG * 4; ++x) {
            const uint16_t a = gSheet[(size_t)(oy + 34 + y) * SHEET_W + (ox + 12 + x)];
            const uint16_t b = gSheet[(size_t)(oy + 34 + y) * SHEET_W + (ox + 122 + x)];
            if (a != b) ++frost_repainted;
        }
    }
    int frost_entries = 0, poison_entries = 0;
    for (int i = 0; i < gEmber.count; ++i) {
        frost_entries += (gFrost.color[i] != gEmber.color[i]);
        poison_entries += (gPoison.color[i] != gEmber.color[i]);
    }
    std::printf("P4 %d drawn cells x 16 = %d: frost repainted %d | palette entries changed:"
                " frost %d of %d, poison %d of %d\n",
                visible, visible * 16, frost_repainted, frost_entries, gEmber.count,
                poison_entries, gEmber.count);
    check(frost_repainted > visible * 16 * 3 / 4,
          "a hue rotation repaints most of the sprite, not a corner of it");
    check(poison_entries > gEmber.count / 2, "the poison skin is a real palette, not one entry");
    subcaption(ox + 12, oy + 20, "ember");
    subcaption(ox + 122, oy + 20, "frost");
    subcaption(ox + 232, oy + 20, "poison");
    subcaption(ux + FIG + 6, uy + 6, "1:1 vxpe_pal_blit");
}

void panel_lock(int row) {
    const int ox = panel_x(0), oy = panel_y(row) + CAPTION_H;
    caption(0, row, "P5 LAMP ADD LIGHT THEN PALETTE LOCK: OFF / PLAIN / BAYER");
    const int w = 104;
    for (int i = 0; i < 3; ++i) {
        const int hx = ox + i * (w + 4);
        draw_scene(hx, oy, w, PANEL_H, i > 0);
        /* An additive lamp glow on all three, so the only variable between the
         * columns is what happens to the colours the light invented. */
        vxpe2d_overlay_rect(gSheet, SHEET_W, SHEET_H, hx + 16, oy + 24, w - 32, PANEL_H - 48,
                            rgb(255, 220, 150), 96, VXPE_BLEND_ADD);
    }
    const int hx1 = ox + w + 4, hx2 = ox + 2 * (w + 4);
    vxpe_pal_lock_rect(&gEmber, nullptr, gSheet, SHEET_W, SHEET_H, hx1, oy, w, PANEL_H);
    vxpe_pal_lock_rect_dither(&gEmber, nullptr, gSheet, SHEET_W, SHEET_H, hx2, oy, w, PANEL_H);
    const int off_plain = count_off_palette(hx1, oy, w, PANEL_H, &gEmber);
    const int off_dither = count_off_palette(hx2, oy, w, PANEL_H, &gEmber);
    const int off_unlocked = count_off_palette(ox, oy, w, PANEL_H, &gEmber);
    std::printf("P5 pixels off the %d-entry palette: unlocked %d | plain lock %d | bayer lock %d\n",
                gEmber.count, off_unlocked, off_plain, off_dither);
    check(off_plain == 0 && off_dither == 0,
          "both lock paths land every pixel on the palette");
    check(off_unlocked > 0, "the unlocked column really is off-palette, so the lock bites");
    subcaption(ox + 4, oy + 2, "unlocked");
    subcaption(hx1 + 4, oy + 2, "plain");
    subcaption(hx2 + 4, oy + 2, "bayer");
}

void panel_subpixel(int row) {
    const int ox = panel_x(1), oy = panel_y(row) + CAPTION_H;
    caption(1, row, "P6 SPRITE AT 0.33 PX/TICK: FLOOR (left) vs Q8 ROUND (right)");
    /* Time runs down, position runs across, magnified 3x so a one-pixel step is
     * a three-pixel bar. Floored presentation sits about half a pixel behind the
     * physics and then hops; rounding the difference keeps the cadence even. */
    const int ticks = 96, mag = 3;
    for (int half = 0; half < 2; ++half) {
        const int hx = ox + half * (HALF_W / 2) + 10;
        for (int p = 0; p <= 40; p += 8)
            vxpe2d_fill_rect(gSheet, SHEET_W, SHEET_H, hx + p * mag, oy + 14, 1, ticks * 2,
                             rgb(52, 48, 70));
    }
    VxpeSpxWalker w;
    vxpe_spx_walk_init(&w, 0, 85);
    int moved_round = 0, moved_floor = 0, prev_floor = 0, prev_round = 0, differ = 0;
    /* Error is measured against the exact Q8 position, so it needs no divide: the
     * floor presentation can only ever lag, up to 255/256 of a pixel, while the
     * rounded one is at most 128/256 wrong and splits between ahead and behind.
     * That half-pixel is the whole argument, and the lag is what makes a slow
     * walk burst. */
    int worst_floor = 0, worst_round = 0, floor_ahead = 0, round_ahead = 0, round_behind = 0;
    for (int t = 0; t < ticks; ++t) {
        const int rd = vxpe_spx_walk_tick(&w);
        /* Both readings come off the same physics position, so the comparison is
         * about presentation and not about an off-by-one in the harness. */
        const int pos_q8 = w.pos_q8;
        const int fl = (int)(pos_q8 >> 8);
        moved_floor += (fl != prev_floor);
        moved_round += (rd != prev_round);
        differ += (fl != rd);
        prev_floor = fl; prev_round = rd;
        const int ef = pos_q8 - fl * 256;
        const int er = rd * 256 - pos_q8;
        if (ef > worst_floor) worst_floor = ef;
        if ((er < 0 ? -er : er) > worst_round) worst_round = er < 0 ? -er : er;
        floor_ahead += (ef < 0);
        round_ahead += (er > 0);
        round_behind += (er < 0);
        const int ly = oy + 16 + t * 2;
        vxpe2d_fill_rect(gSheet, SHEET_W, SHEET_H, ox + 10 + fl * mag, ly, mag, 2,
                         rgb(244, 108, 72));
        vxpe2d_fill_rect(gSheet, SHEET_W, SHEET_H, ox + HALF_W / 2 + 10 + rd * mag, ly, mag, 2,
                         rgb(104, 208, 244));
    }
    std::printf("P6 over %d ticks at 85/256 px: floor moved %d times, worst lag %d/256 px,"
                " ahead on %d ticks | round moved %d, worst error %d/256 px,"
                " ahead on %d and behind on %d\n",
                ticks, moved_floor, worst_floor, floor_ahead, moved_round, worst_round,
                round_ahead, round_behind);
    check(worst_floor > 128, "floored presentation really does lag by more than half a pixel");
    check(worst_round <= 128, "the rounded mapping stays within half a pixel of the physics");
    check(floor_ahead == 0, "flooring is one-sided: it can only ever lag");
    check(round_ahead > 0 && round_behind > 0, "rounding splits its error around the truth");
    check(differ > 0, "the two mappings are different pictures");
    subcaption(ox + 10, oy + 2, "floor");
    subcaption(ox + HALF_W / 2 + 10, oy + 2, "round");
}

void write_ppm(const char* path) {
    FILE* f = std::fopen(path, "wb");
    if (f == nullptr) {
        std::printf("FAIL: cannot write %s\n", path);
        ++gFailures;
        return;
    }
    std::fprintf(f, "P6\n%d %d\n255\n", SHEET_W, SHEET_H);
    for (int i = 0; i < SHEET_W * SHEET_H; ++i) {
        const uint16_t c = gSheet[i];
        const unsigned char p[3] = {
            (unsigned char)(((c >> 11) & 31) * 255 / 31),
            (unsigned char)(((c >> 5) & 63) * 255 / 63),
            (unsigned char)((c & 31) * 255 / 31)};
        std::fwrite(p, 1, 3, f);
    }
    std::fclose(f);
}

}  // namespace

int main(int argc, char** argv) {
    build_palettes();
    build_figure();
    vxpe2d_fill_rect(gSheet, SHEET_W, SHEET_H, 0, 0, SHEET_W, SHEET_H, rgb(16, 14, 22));

    panel_alpha_pair(0);
    panel_fade_pair(0);
    panel_gradient_pair(1);
    panel_reskin(1);
    panel_lock(2);
    panel_subpixel(2);

    const char* path = argc > 1 ? argv[1] : "pixelart_sheet.ppm";
    write_ppm(path);
    std::printf("pixelart_sheet: wrote %s (%dx%d)\n", path, SHEET_W, SHEET_H);
    if (gFailures) {
        std::printf("pixelart_sheet: %d FAILURES\n", gFailures);
        return 1;
    }
    std::printf("pixelart_sheet: OK\n");
    return 0;
}
