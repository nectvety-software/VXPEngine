/*
 * Pixelorama-core contact sheet: the six layer and timeline modules, drawn with
 * the calls a game makes and numbered in the same breath.
 *
 * The regression tests prove each module against Pixelorama's own shader law.
 * This proves the two things a per-cell test cannot: that the picture reads the
 * way the documentation says it does when someone looks at it, and that the
 * modules still agree once they are composited onto one framebuffer - a blend
 * layer over a dithered fill, an outline around a recoloured sprite, the onion
 * ghosts of a tagged clip over a posterised background. Every panel puts the
 * plain pass next to the effect pass over identical pixels, so the only
 * difference on screen is the one under discussion.
 *
 * The invariants are asserted here too, because a sheet nobody checks is a
 * decoration. They are deliberately *relational* rather than re-derivations of
 * the core's arithmetic: a multiply can never come out above the darker of its
 * two inputs, an ordered dither leaves every pixel either the backdrop or the
 * source, a border-only outline must not move one body pixel, a diamond ring is
 * smaller than the circle that contains it, a palette remap repaints the sprite
 * without touching a byte of its plane. Restating the core's inner loop would
 * only prove the core agrees with itself.
 *
 * Output goes to argv[1] (default pixelorama_sheet.ppm) and
 * reports/harness_pixelorama_sheet.py converts it to PNG for review and records
 * the panel census beside it. The probe exits 1 when any check below fails, so a
 * red panel can never end up as a decoration in the documentation.
 */
#include "graphics/VxpRender2D.h"
#include "graphics/VxpPalette2D.h"
#include "graphics/VxpPixelFont.h"

#include "graphics/VxpAnim2D.h"
#include "graphics/VxpBlend2D.h"
#include "graphics/VxpDitherPattern.h"
#include "graphics/VxpOutline2D.h"
#include "graphics/VxpReplace2D.h"
#include "graphics/VxpToneMap2D.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

constexpr int SHEET_W = 640, SHEET_H = 1024;
constexpr int PANEL_W = 320, PANEL_H = 240, CAPTION_H = 16;
constexpr int HALF_W = 160;

/* Panels 1 and 2 share one blend layer: panel 1 reads a 74-wide window per mode
 * cell, panel 2 the full 150. Stride is LW, which also exercises the
 * stride-differs-from-width form of the rectangle API. */
constexpr int LW = 150, LH = 26;
constexpr int MODE_W = 74, MODE_H = 26;
/* The outline and shadow figure, and its 2x twin: a 4 px ring at 1:1 is what a
 * reviewer cannot judge on a 640 px sheet, so the shape is magnified before the
 * effect reads it. */
constexpr int FIG = 24, FMAG = 2, FBIG = FIG * FMAG;
constexpr int PHOTO_W = 74, PHOTO_H = 44;
constexpr int PL_W = 64, PL_H = 48;              /* tolerance plane: 8x6 swatches */
constexpr int ANIM_N = 6, ANIM_FW = 24, ANIM_FH = 24, ANIM_SCALE = 2;

int gFailures = 0;

uint16_t gSheet[SHEET_W * SHEET_H];
uint16_t gBefore[PANEL_W * PANEL_H];
uint16_t gLayer[LW * LH];
uint8_t gLayerIdx[LW * LH];
uint8_t gFigPlane[FIG * FIG];
uint16_t gBigPx[FBIG * FBIG];
uint8_t gBigIdx[FBIG * FBIG];
uint8_t gBigMask[(FBIG * FBIG + 7) / 8];
uint8_t gBigCover[FBIG * FBIG];
uint16_t gPhoto[PHOTO_W * PHOTO_H];
uint16_t gPlane[PL_W * PL_H];
uint16_t gAtlas[ANIM_N * ANIM_FW * ANIM_FH];
uint8_t gAtlasMask[(ANIM_N * ANIM_FW * ANIM_FH + 7) / 8];
VxpePalette2D gLayerPal{}, gFigPal{};
VxpeRectI gFrames[ANIM_N];
uint16_t gRecolourTarget = 0, gRecolourWith = 0;

VxpeSprite565 gFigureBig{}, gAtlasSprite{};
VxpeSpritePal gFigurePalBig{}, gFigurePalSmall{};

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++gFailures;
    }
}

uint16_t rgb(int r, int g, int b) { return vxpe2d_rgb565((uint8_t)r, (uint8_t)g, (uint8_t)b); }

/* The core's own channel widening (VxpColorGrade, reused by VxpToneMap2D), so a
 * harness law and the core compare the same 8-bit values instead of two
 * quantisations of them. */
constexpr int widen5(int code) { return (code * 255 + 15) / 31; }
constexpr int widen6(int code) { return (code * 255 + 31) / 63; }
int chan_r(uint16_t c) { return widen5((c >> 11) & 31); }
int chan_g(uint16_t c) { return widen6((c >> 5) & 63); }
int chan_b(uint16_t c) { return widen5(c & 31); }

/* Rec.709 luma restated from the module header's weights on widened channels:
 * 55+183+18 = 256, so the shift is exact and white is 255 rather than 254. The
 * +128 is the rounding term VxpToneMap2D documents - truncating lands mid-tones
 * a code low, and a systematically dark luma shifts every gradient-map bin. */
int harness_luma709(uint16_t c) {
    return (55 * chan_r(c) + 183 * chan_g(c) + 18 * chan_b(c) + 128) >> 8;
}

/* The same luma without the rounding, used only to name how many pixels sit
 * inside one luma code of a bin edge. The upstream shader samples a float luma,
 * so those pixels are the whole slack this sheet can claim against it. */
int harness_luma709_truncated(uint16_t c) {
    return (55 * chan_r(c) + 183 * chan_g(c) + 18 * chan_b(c)) >> 8;
}

int abs_int(int v) { return v < 0 ? -v : v; }

uint16_t lerp565(uint16_t a, uint16_t b, int t) {
    const int inv = 255 - t;
    return rgb((chan_r(a) * inv + chan_r(b) * t + 127) / 255,
               (chan_g(a) * inv + chan_g(b) * t + 127) / 255,
               (chan_b(a) * inv + chan_b(b) * t + 127) / 255);
}

/* --- fixture ------------------------------------------------------------- */

/* A warm chroma ramp, dark at the bottom and bright at the top. Panel 1's
 * backdrop runs left-to-right instead, so each mode cell is a two-dimensional
 * response chart rather than one row of numbers. */
void build_layer() {
    for (int y = 0; y < LH; ++y) {
        const int t = (LH - 1 - y) * 255 / (LH - 1);
        const uint16_t c = lerp565(rgb(30, 18, 34), rgb(232, 150, 74), t);
        for (int x = 0; x < LW; ++x) gLayer[y * LW + x] = c;
        /* The indexed twin stores the same picture as a row index, one palette
         * entry per row, so panel 2 can ask whether the palette path expands to
         * exactly what the 565 path drew with no nearest-colour search involved. */
        for (int x = 0; x < LW; ++x) gLayerIdx[y * LW + x] = (uint8_t)y;
    }
    vxpe_pal_reset(&gLayerPal);
    for (int y = 0; y < LH; ++y) vxpe_pal_add(&gLayerPal, gLayer[y * LW]);
}

/* A hooded lantern-bearer: the index is a lighting value, not a region id, so
 * the outline and the recolour panels have real shading to work on. */
void build_figure() {
    const int kHole = 0, kOutline = 1, kRamp0 = 2;
    uint16_t ramp[6];
    VxpeRamp2D cfg;
    vxpe_pal_ramp_default(&cfg);
    vxpe_pal_ramp(ramp, 6, rgb(196, 92, 58), &cfg);
    vxpe_pal_reset(&gFigPal);
    vxpe_pal_add(&gFigPal, rgb(6, 4, 10));      /* 0 hole */
    vxpe_pal_add(&gFigPal, rgb(26, 14, 24));    /* 1 outline */
    for (int i = 0; i < 6; ++i) vxpe_pal_add(&gFigPal, ramp[i]);
    for (int i = 0; i < 8; ++i) vxpe_pal_add(&gFigPal, rgb(56 + i * 22, 40 + i * 16, 100 - i * 6));

    std::memset(gBigMask, 0, sizeof(gBigMask));
    for (int y = 0; y < FIG; ++y) {
        for (int x = 0; x < FIG; ++x) {
            const int dx = x - 11, dy = y - 11;
            const int r2 = dx * dx + dy * dy * 3 / 2;
            int tone = kHole;
            if (r2 <= 110) {
                tone = (r2 > 88) ? kOutline : kRamp0 + (110 - r2) / 19;
                if (tone > kRamp0 + 5) tone = kRamp0 + 5;
            } else if (x >= 17 && x <= 20 && y >= 8 && y <= 12) {
                tone = 8 + ((x + y) & 3);        /* lantern */
            } else if (x >= 4 && x <= 7 && y >= 14 && y <= 19) {
                tone = 8 + ((x + y) & 3);        /* satchel */
            }
            gFigPlane[y * FIG + x] = (uint8_t)tone;
            for (int m = 0; m < FMAG; ++m) {
                for (int n = 0; n < FMAG; ++n) {
                    const int i = (y * FMAG + m) * FBIG + x * FMAG + n;
                    gBigPx[i] = gFigPal.color[tone];
                    gBigIdx[i] = (uint8_t)tone;
                    gBigCover[i] = (tone != kHole) ? 1 : 0;
                    if (tone != kHole)
                        gBigMask[i >> 3] |= (uint8_t)(0x80u >> (i & 7));
                }
            }
        }
    }

    gFigureBig.pixels = gBigPx; gFigureBig.mask = gBigMask;
    gFigureBig.width = FBIG; gFigureBig.height = FBIG;
    gFigureBig.stride = FBIG; gFigureBig.opaque = 0;
    gFigurePalBig.index = gBigIdx; gFigurePalBig.mask = nullptr;
    gFigurePalBig.width = FBIG; gFigurePalBig.height = FBIG;
    gFigurePalBig.stride = FBIG; gFigurePalBig.transparent = kHole;
    gFigurePalSmall.index = gFigPlane; gFigurePalSmall.mask = nullptr;
    gFigurePalSmall.width = FIG; gFigurePalSmall.height = FIG;
    gFigurePalSmall.stride = FIG; gFigurePalSmall.transparent = kHole;
}

/* A photo-ish frame: hue across, lightness down, a banded mid-section, so a
 * gradient map has something to flatten and a posteriser has bands to fold. */
void build_photo() {
    for (int y = 0; y < PHOTO_H; ++y) {
        const int v = 40 + 190 * y / (PHOTO_H - 1);
        for (int x = 0; x < PHOTO_W; ++x) {
            const int hue = x * 1024 / PHOTO_W;
            const VxpeHls hls{(int16_t)hue, 200, (uint8_t)v};
            uint16_t c = vxpe_pal_from_hls(&hls);
            if (y > PHOTO_H / 2 - 4 && y < PHOTO_H / 2 + 4)
                c = lerp565(c, rgb(250, 240, 200), (x & 3) * 60);
            gPhoto[y * PHOTO_W + x] = c;
        }
    }
}

/* Swatches built by moving whole 565 codes, so a tolerance of 8 admits exactly
 * one neighbouring red and one neighbouring blue - the granularity the module
 * header documents for a 5/6-bit grid. Block (0,0) is the target itself. */
void build_plane() {
    gRecolourTarget = rgb(196, 62, 74);
    gRecolourWith = rgb(64, 210, 180);
    const int tr = (gRecolourTarget >> 11) & 31;
    const int tg = (gRecolourTarget >> 5) & 63;
    const int tb = gRecolourTarget & 31;
    const int dcode[8] = {0, 1, 2, 3, 4, 6, 8, 12};
    for (int by = 0; by < 6; ++by) {
        for (int bx = 0; bx < 8; ++bx) {
            int r = tr + dcode[bx], b = tb - dcode[by];
            if (r > 31) r = 31;
            if (b < 0) b = 0;
            const uint16_t c = (uint16_t)((r << 11) | (tg << 5) | b);
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    gPlane[(by * 8 + y) * PL_W + bx * 8 + x] = c;
        }
    }
}

/* Six frames of a hopping spark: the silhouette moves, so an onion ghost is
 * unmistakably a different frame, and each frame carries its own hue, so a
 * cursor sequence can be read off the sheet. */
void build_atlas() {
    std::memset(gAtlas, 0, sizeof(gAtlas));
    std::memset(gAtlasMask, 0, sizeof(gAtlasMask));
    const int AW = ANIM_N * ANIM_FW; /* the sprite's width, and so its bit stride too */
    for (int f = 0; f < ANIM_N; ++f) {
        gFrames[f] = VxpeRectI{(int16_t)(f * ANIM_FW), 0, (uint16_t)ANIM_FW, (uint16_t)ANIM_FH};
        const int lift = (f % 3 == 0) ? 0 : (f % 3 == 1) ? 5 : 9;
        const int squash = (lift == 0) ? 3 : 0;
        const VxpeHls hue{(int16_t)(f * 170), 210, 235};
        const VxpeHls rim{(int16_t)(f * 170), 210, 120};
        const uint16_t body = vxpe_pal_from_hls(&hue);
        const uint16_t edge = vxpe_pal_from_hls(&rim);
        for (int y = 0; y < ANIM_FH; ++y) {
            for (int x = 0; x < ANIM_FW; ++x) {
                const int dx = x - 12, dy = y - (17 - lift - squash);
                const int ry = 8 - squash;
                const int d = dx * dx * ry + dy * dy * 9;
                const int lim = 9 * ry * ry;
                if (d > lim) continue;
                /* Row-major over the whole strip, exactly the way the blitter
                 * indexes a frame rectangle out of an atlas: (r.y + y) * width +
                 * (r.x + x). A per-frame block would make the census below count
                 * cells the core never reads. */
                const int i = y * AW + f * ANIM_FW + x;
                gAtlas[i] = (d > lim - 9 * ry) ? edge : body;
                gAtlasMask[i >> 3] |= (uint8_t)(0x80u >> (i & 7));
            }
        }
    }
    gAtlasSprite.pixels = gAtlas; gAtlasSprite.mask = gAtlasMask;
    gAtlasSprite.width = AW; gAtlasSprite.height = ANIM_FH;
    gAtlasSprite.stride = AW; gAtlasSprite.opaque = 0;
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

/*
 * The sheet's own layout law, separate from the module laws: text may never be
 * mistaken for the art. A caption has to fit inside its 320-pixel panel and a
 * label has to land in the gap above the window it names, both measured with the
 * font's own metrics rather than an assumed advance - a hard-coded "seven rows
 * up" left the glyph shadow on the picture's top row, which is the one row a
 * reviewer cannot tell apart from the effect under test. A layout that breaks
 * fails the run instead of quietly printing over a neighbour.
 */
constexpr int INK_SLACK = 2; /* the shadow effect inks past the logical box */

int label_rows(const VxpeFontStyle& st) { return vxpe_font_height(&st) + INK_SLACK; }
int label_px(const VxpeFontStyle& st, const char* text) {
    return vxpe_font_measure(text, &st) + INK_SLACK;
}

void caption(int col, int row, const char* text) {
    const VxpeFontStyle st = label_style(rgb(232, 226, 206));
    const int w = label_px(st, text);
    if (w > PANEL_W - 6)
        std::printf("   caption is %d px wide, limit %d: %s\n", w, PANEL_W - 6, text);
    check(w <= PANEL_W - 6, "a panel caption fits inside its own 320 pixels");
    vxpe_font_draw(gSheet, SHEET_W, SHEET_H, panel_x(col) + 3, panel_y(row) + 2, text, &st,
                   VxpeRectI{0, 0, SHEET_W, SHEET_H});
}

/* Names the window whose top edge is `top`, inside the clear space bounded by
 * `floor_y` above and `right_x` on the right - which for a grid is the next
 * cell's own x, so a label too long for its column fails the run instead of
 * printing over the neighbour it would otherwise slide under. Returns whether
 * the box fitted, so a panel can count it too. */
int label_above(int x, int top, int floor_y, int right_x, const char* text) {
    const VxpeFontStyle st = label_style(rgb(206, 200, 182));
    const int rows = label_rows(st);
    const int y = top - rows;
    const int w = label_px(st, text);
    const int fits = (y >= floor_y) && (x + w <= right_x);
    if (!fits)
        std::printf("   label \"%s\": box rows %d..%d in gap %d..%d, %d px wide at x=%d"
                    " limit %d\n", text, y, y + rows, floor_y, top, w, x, right_x);
    check(fits, "a label fits the gap above the window it names");
    vxpe_font_draw(gSheet, SHEET_W, SHEET_H, x, y, text, &st,
                   VxpeRectI{0, 0, SHEET_W, SHEET_H});
    return fits;
}

void copy_rect(uint16_t* dst, int stride, int ox, int oy, int w, int h) {
    for (int y = 0; y < h; ++y)
        std::memcpy(dst + (size_t)y * stride,
                    gSheet + (size_t)(oy + y) * SHEET_W + ox, (size_t)w * sizeof(uint16_t));
}

int count_changed(const uint16_t* before, int stride, int ox, int oy, int w, int h) {
    int n = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (gSheet[(size_t)(oy + y) * SHEET_W + (ox + x)] != before[(size_t)y * stride + x])
                ++n;
    return n;
}

int rect_diff(const uint16_t* a, int a_stride, int ax, int ay,
              const uint16_t* b, int b_stride, int bx, int by, int w, int h) {
    int n = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (a[(size_t)(ay + y) * a_stride + ax + x] !=
                b[(size_t)(by + y) * b_stride + bx + x]) ++n;
    return n;
}

void stamp(const uint16_t* buf, int bw, int bh, int ox, int oy) {
    for (int y = 0; y < bh; ++y)
        std::memcpy(gSheet + (size_t)(oy + y) * SHEET_W + ox, buf + (size_t)y * bw,
                    (size_t)bw * sizeof(uint16_t));
}

void h_ramp(int ox, int oy, int w, int h, uint16_t a, uint16_t b) {
    for (int x = 0; x < w; ++x) {
        const int t = w > 1 ? x * 255 / (w - 1) : 0;
        vxpe2d_fill_rect(gSheet, SHEET_W, SHEET_H, ox + x, oy, 1, h, lerp565(a, b, t));
    }
}

void checker(int ox, int oy, int w, int h, uint16_t a, uint16_t b, int cell) {
    for (int y = 0; y < h; y += cell)
        for (int x = 0; x < w; x += cell)
            vxpe2d_fill_rect(gSheet, SHEET_W, SHEET_H, ox + x, oy + y, cell, cell,
                             ((x / cell + y / cell) & 1) ? b : a);
}

/* Pixels of a rectangle that are neither of two colours, pointwise: the cell's
 * own backdrop and its own source, both read where they were drawn. An ordered
 * dither must score zero here and a blended one must not. `owned` counts the
 * cells that took the source outright. */
int count_off_pair(int ox, int oy, int w, int h, const uint16_t* src, int src_stride,
                   int* owned) {
    int invented = 0, taken = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const uint16_t res = gSheet[(size_t)(oy + y) * SHEET_W + ox + x];
            const uint16_t bg = gBefore[(size_t)y * w + x];
            const uint16_t sc = src[(size_t)y * src_stride + x];
            if (res == sc) ++taken;
            else if (res != bg) ++invented;
        }
    }
    if (owned) *owned = taken;
    return invented;
}

/* --- panel 1: the mode set (module A) ------------------------------------ */

/* Every claim here is a law of the editor's formula, not of the port's
 * arithmetic, which is what makes it worth printing: MULTIPLY can never come out
 * above the darker input, DARKEN is exactly the per-channel minimum, DODGE and
 * DIVIDE can only lift the backdrop. The composite modes with no inequality
 * (overlay, the two lights, exclusion) and the four HSL modes answer 0 and are
 * judged by the picture and by the distinctness count. */
int mode_law_violates(uint8_t mode, uint16_t bg, uint16_t src, uint16_t res) {
    const int br = chan_r(bg), bgc = chan_g(bg), bb = chan_b(bg);
    const int sr = chan_r(src), sg = chan_g(src), sb = chan_b(src);
    const int rr = chan_r(res), rg = chan_g(res), rb = chan_b(res);
    switch (mode) {
        case VXPE_BLEND_COPY:
        case VXPE_BLEND_ALPHA:
            return res != src;
        case VXPE_BLEND_DARKEN:
            return (rr != (br < sr ? br : sr)) || (rg != (bgc < sg ? bgc : sg)) ||
                   (rb != (bb < sb ? bb : sb));
        case VXPE_BLEND_LIGHTEN:
            return (rr != (br > sr ? br : sr)) || (rg != (bgc > sg ? bgc : sg)) ||
                   (rb != (bb > sb ? bb : sb));
        case VXPE_BLEND_MULTIPLY:
        case VXPE_BLEND_LINEAR_BURN:
            return !(rr <= br && rr <= sr && rg <= bgc && rg <= sg && rb <= bb && rb <= sb);
        case VXPE_BLEND_COLOR_BURN:
            /* 1 - (1 - b)/s only promises never to lift the backdrop: on a fully
             * lit channel the numerator is zero and the backdrop comes back
             * whole, however dark the layer is. Requiring "darker than both"
             * here is a wrong law, not a wrong core - a 5-bit sweep of the
             * formula puts 169 of 1024 codes above the source. A zero source
             * channel is the other half of the same clamp: nothing survives it. */
            if (sr == 0) return rr != 0;
            if (sg == 0) return rg != 0;
            if (sb == 0) return rb != 0;
            return !(rr <= br && rg <= bgc && rb <= bb);
        case VXPE_BLEND_ADD:
        case VXPE_BLEND_SCREEN:
            return !(rr >= br && rr >= sr && rg >= bgc && rg >= sg && rb >= bb && rb >= sb);
        case VXPE_BLEND_SUBTRACT:
            return !(rr <= br && rg <= bgc && rb <= bb);
        case VXPE_BLEND_COLOR_DODGE:
        case VXPE_BLEND_DIVIDE:
            return !(rr >= br && rg >= bgc && rb >= bb);
        case VXPE_BLEND_DIFFERENCE:
            return !(rr <= (br > sr ? br : sr) && rg <= (bgc > sg ? bgc : sg) &&
                     rb <= (bb > sb ? bb : sb));
        default:
            return 0;
    }
}

const char* kModeNames[21] = {
    "COPY", "ALPHA", "ADD", "MULT", "DARKEN", "C.BURN", "L.BURN", "LIGHTEN", "SCREEN",
    "DODGE", "OVERLAY", "SOFTL", "HARDL", "DIFFER", "EXCLUDE", "SUBTRACT", "DIVIDE",
    "HUE", "SAT", "COLOR", "LUM"};

void panel_blend_modes(int row) {
    const int ox = panel_x(0), oy = panel_y(row) + CAPTION_H;
    caption(0, row, "P1 21 LAYER MODES, RAMP OVER RAMP");
    const uint16_t rampA = rgb(24, 40, 96), rampB = rgb(226, 186, 92);
    uint32_t seen[21];
    const char* seen_by[21];
    int distinct = 0, law_bad = 0, untouched = 0, law_px = 0, collide = 0;
    for (int m = 0; m < 21; ++m) {
        const int cx = ox + 3 + (m % 4) * 80, cy = oy + 9 + (m / 4) * 40;
        h_ramp(cx, cy, MODE_W, MODE_H, rampA, rampB);
        copy_rect(gBefore, MODE_W, cx, cy, MODE_W, MODE_H);
        VxpeBlendOp op{};
        op.mode = (uint8_t)m;
        op.coverage = 255;
        op.opaque = 1;
        vxpe2d_blend_rect(gSheet, SHEET_W, SHEET_H, gLayer, MODE_W, MODE_H, LW, cx, cy, &op);
        uint32_t h = 2166136261u;
        int changed = 0, bad = 0, shown = 0;
        for (int y = 0; y < MODE_H; ++y) {
            for (int x = 0; x < MODE_W; ++x) {
                const uint16_t res = gSheet[(size_t)(cy + y) * SHEET_W + cx + x];
                const uint16_t bg = gBefore[(size_t)y * MODE_W + x];
                if (res != bg) ++changed;
                if (mode_law_violates((uint8_t)m, bg, gLayer[y * LW + x], res)) {
                    ++bad;
                    /* The law is a per-channel statement, so name the channel that
                     * broke it rather than guess from the packed pair. */
                    if (shown < 3) {
                        ++shown;
                        std::printf("   P1 %s at %d,%d: bg(%d,%d,%d) src(%d,%d,%d)"
                                    " res(%d,%d,%d)\n", kModeNames[m], x, y,
                                    chan_r(bg), chan_g(bg), chan_b(bg),
                                    chan_r(gLayer[y * LW + x]), chan_g(gLayer[y * LW + x]),
                                    chan_b(gLayer[y * LW + x]),
                                    chan_r(res), chan_g(res), chan_b(res));
                    }
                }
                h = (h ^ res) * 16777619u;
            }
        }
        law_bad += bad;
        law_px += (bad > 0);
        int clash = -1;
        for (int p = 0; p < m; ++p)
            if (seen[p] == h) { clash = p; break; }
        distinct += (clash < 0 ? 1 : 0);
        seen[m] = h;
        seen_by[m] = kModeNames[m];
        untouched += (changed == 0);
        /* Twenty of twenty-one cells being different pictures is the claim; the
         * pair that ties is part of it, because a reviewer who counts the cells
         * and sees one repeat needs to know it is this fixture, not a mode that
         * was wired to the wrong formula. */
        if (clash >= 0) {
            ++collide;
            std::printf("P1 %s drew the same picture as %s on this ramp pair\n",
                        kModeNames[m], seen_by[clash]);
        }
        /* The label lives in the gap above its cell, and label_above measures that
         * gap instead of assuming one: the ink box plus its shadow row is what used
         * to land on the picture's first row. The limit is the next cell's x, or the
         * panel edge in the last column, so eight-character mode names cannot slide
         * under each other. */
        label_above(cx + 1, cy, (m / 4) == 0 ? oy : cy - 40 + MODE_H,
                    (m % 4) == 3 ? ox + PANEL_W : cx + 80, kModeNames[m]);
        if (bad) std::printf("P1 %s: %d pixels broke the mode law\n", kModeNames[m], bad);
    }
    std::printf("P1 21 mode cells: %d distinct pictures, %d repeats, %d law violations in %d cells,"
                " %d cells left the ramp untouched\n", distinct, collide, law_bad, law_px, untouched);
    check(law_bad == 0, "no blend mode breaks the inequality its shader formula guarantees");
    check(untouched == 0, "a coverage-255 layer paints its whole rectangle in every mode");
    check(distinct >= 16, "the mode set is 21 different pictures, not 21 aliases");
}

/* --- panel 2: coverage, dither and the indexed layer (modules A + B) ------ */
void panel_layer_coverage(int row) {
    const int ox = panel_x(1), oy = panel_y(row) + CAPTION_H;
    caption(1, row, "P2 ONE LAYER, BLEND VS DITHER");
    constexpr int SW = 150, SH = 22;
    const uint8_t cov[4] = {255, 160, 80, 32};

    int invented_blend = 0, changed_blend = 0;
    int invented_dither = 0, rule_bad = 0, owned_bad = 0;
    for (int half = 0; half < 2; ++half) {
        const int hx = ox + 4 + half * HALF_W;
        label_above(hx, oy + 12, oy, hx + HALF_W - 4, half ? "BAYER 4X4" : "ALPHA BLEND");
        for (int i = 0; i < 4; ++i) {
            const int hy = oy + 12 + i * (SH + 8);
            h_ramp(hx, hy, SW, SH, rgb(30, 26, 48), rgb(150, 140, 110));
            copy_rect(gBefore, SW, hx, hy, SW, SH);
            VxpeBlendOp op{};
            op.mode = VXPE_BLEND_ALPHA;
            op.coverage = cov[i];
            op.opaque = 1;
            op.dither = (uint8_t)half;
            vxpe2d_blend_rect(gSheet, SHEET_W, SHEET_H, gLayer, SW, SH, LW, hx, hy, &op);
            int owned = 0;
            const int invented = count_off_pair(hx, hy, SW, SH, gLayer, LW, &owned);
            const int changed = count_changed(gBefore, SW, hx, hy, SW, SH);
            if (half) {
                /* The core's historic rule restated from the raw matrix, at the
                 * cell each screen position lands on: dither keys on the screen,
                 * not on the layer, so the phase has to be read in sheet
                 * coordinates or the count means nothing. */
                int expected = 0;
                for (int y = 0; y < SH; ++y)
                    for (int x = 0; x < SW; ++x) {
                        const int level = vxpe_bayer4[((hy + y) & 3) * 4 + ((hx + x) & 3)];
                        if (cov[i] >= 255u || cov[i] > level * 17) ++expected;
                    }
                rule_bad += (invented != 0);
                owned_bad += (owned != expected);
                invented_dither += invented;
                std::printf("P2 dither cov %3u: %d of %d cells own the source, the 4x4 rule"
                            " names %d, %d pixels off the pair\n",
                            cov[i], owned, SW * SH, expected, invented);
            } else {
                invented_blend += invented;
                changed_blend += changed;
                std::printf("P2 blend  cov %3u: %d of %d pixels are neither backdrop nor"
                            " source\n", cov[i], invented, SW * SH);
            }
        }
    }
    std::printf("P2 blended arms invented %d off-pair colours in %d changed pixels | dithered"
                " arms invented %d and missed the matrix count on %d strips\n",
                invented_blend, changed_blend, invented_dither, owned_bad);
    check(invented_dither == 0, "a dithered blend layer keeps every pixel on the pair it was given");
    check(owned_bad == 0, "the dithered layer owns exactly the cells the 4x4 rule names");
    check(rule_bad == 0, "no dithered cell was rewritten into a third colour");
    check(invented_blend > 1000, "the blended layer really does mix the pair into new colours");

    /* Two cells under the arms: Pixelorama's own `value >= threshold` step against
     * a 16x16 matrix, and the same layer from an index plane through a palette. */
    const int cy2 = oy + 12 + 4 * (SH + 8) + 4;
    const int bw = 150, bh = 22;
    const int bx = ox + 4;
    h_ramp(bx, cy2, bw, bh, rgb(20, 60, 40), rgb(120, 200, 160));
    copy_rect(gBefore, bw, bx, cy2, bw, bh);
    VxpeBlendOp pop{};
    pop.mode = VXPE_BLEND_ALPHA;
    pop.coverage = 128;
    pop.opaque = 1;
    pop.dither = 1;
    vxpe2d_blend_rect_pattern(gSheet, SHEET_W, SHEET_H, gLayer, bw, bh, LW, bx, cy2, &pop,
                              &vxpe_dither_pattern_bayer16);
    int pat_owned = 0;
    const int pat_invented = count_off_pair(bx, cy2, bw, bh, gLayer, LW, &pat_owned);
    int pat_expected = 0;
    for (int y = 0; y < bh; ++y)
        for (int x = 0; x < bw; ++x)
            if (128 >= vxpe_dither_bayer16[((cy2 + y) & 15) * 16 + ((bx + x) & 15)]) ++pat_expected;
    std::printf("P2 bayer16 layer at coverage 128: %d cells owned, the byte thresholds name"
                " %d, %d pixels off the pair\n", pat_owned, pat_expected, pat_invented);
    check(pat_invented == 0 && pat_owned == pat_expected,
          "the pattern entry point dithers with Pixelorama's own threshold step");
    label_above(bx, cy2, oy + 12 + 3 * (SH + 8) + SH, bx + HALF_W - 4, "BAYER 16X16");

    const int px2 = ox + HALF_W + 4;
    h_ramp(px2, cy2, bw, bh, rgb(20, 60, 40), rgb(120, 200, 160));
    VxpeBlendOp iop{};
    iop.mode = VXPE_BLEND_ALPHA;
    iop.coverage = 128;
    iop.opaque = 1;
    iop.dither = 1;
    vxpe2d_blend_rect_pal_pattern(gSheet, SHEET_W, SHEET_H, gLayerIdx, bw, bh, LW, &gLayerPal,
                                  0xFF, px2, cy2, &iop, &vxpe_dither_pattern_bayer16);
    const int differs = rect_diff(gSheet, SHEET_W, px2, cy2, gSheet, SHEET_W, bx, cy2, bw, bh);
    std::printf("P2 indexed layer through the palette vs the 565 layer over the identical"
                " ramp: %d pixels differ\n", differs);
    check(differs == 0, "a blend layer through a palette draws the picture it stores");
    label_above(px2, cy2, oy + 12 + 3 * (SH + 8) + SH, px2 + HALF_W - 4, "INDEXED 16X16");
}

/* --- panel 3: the dither library (module B) ------------------------------ */
void panel_dither_library(int row) {
    const int ox = panel_x(0), oy = panel_y(row) + CAPTION_H;
    caption(0, row, "P3 BAYER 4 SIZES, STRIPES, 3X3 REFUSED");
    const VxpeDitherPattern* pats[4] = {&vxpe_dither_pattern_bayer2, &vxpe_dither_pattern_bayer4,
                                        &vxpe_dither_pattern_bayer8, &vxpe_dither_pattern_bayer16};
    const int cw = 60, chh = 60;
    for (int i = 0; i < 4; ++i) {
        /* 78 apart, not 65: the pattern's own name is nine characters and the
         * label sits above the box it names, so a tighter pitch printed
         * "Bayer 2x2Bayer 4x4" over the first two boxes. */
        const int cx = ox + 5 + i * 78, cy = oy + 12;
        vxpe2d_fill_rect(gSheet, SHEET_W, SHEET_H, cx, cy, cw, chh, rgb(18, 14, 26));
        copy_rect(gBefore, cw, cx, cy, cw, chh);
        vxpe2d_fill_rect_dithered(gSheet, SHEET_W, SHEET_H, cx, cy, cw, chh,
                                  rgb(238, 196, 96), 128, pats[i]);
        const VxpeDitherPattern& p = *pats[i];
        int expected = 0;
        for (int y = 0; y < chh; ++y)
            for (int x = 0; x < cw; ++x)
                if (128 >= p.cells[((cy + y) & p.mask) * p.size + ((cx + x) & p.mask)]) ++expected;
        const int changed = count_changed(gBefore, cw, cx, cy, cw, chh);
        std::printf("P3 %-8s %2dx%-2d: %4d of %d cells painted, its table names %4d,"
                    " level shift %d\n", p.name, p.size, p.size, changed, cw * chh, expected,
                    p.level_shift);
        check(changed == expected, "an ordered pattern paints exactly its own thresholds");
        check(changed > 0 && changed < cw * chh, "coverage 128 is neither nothing nor everything");
        check(p.level_shift == (uint8_t)(8 - 2 * (i + 1)) && p.mask == (uint8_t)(p.size - 1),
              "each shipped matrix scales a byte by its own rank and tiles by masking");
        label_above(cx + 1, cy, oy, i == 3 ? ox + PANEL_W : cx + 78, p.name);
    }

    /* The library is open-ended upstream - the editor appends whatever is in
     * user://dither_matrices - so the sheet has to show a table that is not Bayer
     * at all. Vertical stripes also make the tiling law visible as a shape. */
    static const uint8_t stripes[16] = {0, 200, 0, 200, 0, 200, 0, 200,
                                        0, 200, 0, 200, 0, 200, 0, 200};
    VxpeDitherPattern custom{};
    const int okCustom = vxpe_dither_pattern_init(&custom, stripes, 4, "stripes");
    const int ay = oy + 12 + chh + 22, aw = 250, ah = 40, ax = ox + 5;
    vxpe2d_fill_rect(gSheet, SHEET_W, SHEET_H, ax, ay, aw, ah, rgb(18, 14, 26));
    copy_rect(gBefore, aw, ax, ay, aw, ah);
    if (okCustom)
        vxpe2d_fill_rect_dithered(gSheet, SHEET_W, SHEET_H, ax, ay, aw, ah,
                                  rgb(120, 220, 180), 128, &custom);
    int painted = 0, expected_stripe = 0, whole[4] = {0, 0, 0, 0}, partial_columns = 0;
    for (int x = 0; x < aw; ++x) {
        int in_column = 0;
        for (int y = 0; y < ah; ++y) {
            const bool hit =
                gSheet[(size_t)(ay + y) * SHEET_W + ax + x] != gBefore[(size_t)y * aw + x];
            painted += hit;
            if (128 >= stripes[((ay + y) & 3) * 4 + ((ax + x) & 3)]) ++expected_stripe;
            in_column += hit;
        }
        /* A striped table has to come out as whole columns. One pixel missing
         * from a column, or one extra, means the row term leaked into the
         * threshold and the table is not the shape it was authored as. */
        if (in_column == ah) ++whole[(ax + x) & 3];
        else if (in_column != 0) ++partial_columns;
    }
    std::printf("P3 authored stripes: init %d, %d of %d cells painted, table names %d;"
                " whole columns per parity %d/%d/%d/%d, %d columns partially painted\n",
                okCustom, painted, aw * ah, expected_stripe, whole[0], whole[1], whole[2],
                whole[3], partial_columns);
    check(okCustom == 1, "an authored power-of-two matrix is accepted");
    check(painted == expected_stripe, "the authored table tiles by masking, like the shipped ones");
    check(partial_columns == 0 && whole[1] == 0 && whole[3] == 0 && whole[0] > 0 && whole[2] > 0,
          "a striped table paints whole columns on two parities and nothing on the other two");

    /* A 3x3 table needs a divide to tile, so it is refused rather than
     * approximated, and a refused init leaves a pattern every sampler reads as
     * nothing. */
    static const uint8_t three[9] = {0, 8, 16, 24, 32, 40, 48, 56, 64};
    VxpeDitherPattern bad{};
    const int refused = vxpe_dither_pattern_init(&bad, three, 3, "three");
    vxpe2d_fill_rect(gSheet, SHEET_W, SHEET_H, ox + 261, ay, 54, ah, rgb(18, 14, 26));
    copy_rect(gBefore, 54, ox + 261, ay, 54, ah);
    vxpe2d_fill_rect_dithered(gSheet, SHEET_W, SHEET_H, ox + 261, ay, 54, ah,
                              rgb(240, 80, 80), 200, &bad);
    const int rw = 54;
    const int spilled = count_changed(gBefore, rw, ox + 261, ay, rw, ah);
    /* A refused pattern is not "no dither": the sampler degrades to the built-in
     * 4x4 so the layer stays in phase with the rest of the frame. So the right
     * expectation is the same threshold scan panel 3 runs on the shipped
     * matrices, against bayer4 at this coverage - not "everything painted". */
    int expected_refused = 0;
    for (int y = 0; y < ah; ++y)
        for (int x = 0; x < rw; ++x)
            if (200 >= vxpe_dither_pattern_cell(&vxpe_dither_pattern_bayer4, ox + 261 + x, ay + y))
                ++expected_refused;
    std::printf("P3 3x3 authored table: init %d, ok() %d, drawn with a refused pattern"
                " painted %d cells, the built-in 4x4 names %d of %d\n", refused,
                vxpe_dither_pattern_ok(&bad), spilled, expected_refused, rw * ah);
    check(refused == 0 && vxpe_dither_pattern_ok(&bad) == 0,
          "a non-power-of-two matrix is refused outright");
    check(spilled == expected_refused && expected_refused > 0 && expected_refused < rw * ah,
          "a refused pattern falls back to the built-in 4x4, in phase with the screen");
    label_above(ax, ay, oy + 12 + chh, ox + 261, "authored stripes");
    label_above(ox + 261, ay, oy + 12 + chh, ox + PANEL_W, "REFUSED");
}

/* --- panel 4: gradient map + posterize (module C) ------------------------ */
void panel_gradient_posterize(int row) {
    const int ox = panel_x(1), oy = panel_y(row) + CAPTION_H;
    caption(1, row, "P4 GRADIENT MAP, PALETTE MAP, POSTERISE");

    uint16_t ramp[8];
    const uint16_t keys2[2] = {rgb(16, 22, 54), rgb(248, 196, 92)};
    const int n2 = vxpe_gradient_ramp_from_keys(ramp, 4, keys2, 2);
    const VxpeGradientMap2D duotone{ramp, (uint8_t)n2};

    /* Surface form, as a before/after pair so the comparison needs no legend. */
    const int sx = ox + 5, sy = oy + 12;
    stamp(gPhoto, PHOTO_W, PHOTO_H, sx, sy);
    stamp(gPhoto, PHOTO_W, PHOTO_H, sx + PHOTO_W + 5, sy);
    copy_rect(gBefore, PHOTO_W, sx + PHOTO_W + 5, sy, PHOTO_W, PHOTO_H);
    vxpe2d_gradient_map_rect(gSheet, SHEET_W, SHEET_H, sx + PHOTO_W + 5, sy, PHOTO_W, PHOTO_H,
                            &duotone);
    int off_ramp = 0, used = 0, law_bad = 0, changed_map = 0, edge_slack = 0;
    int seen[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    for (int y = 0; y < PHOTO_H; ++y) {
        for (int x = 0; x < PHOTO_W; ++x) {
            const uint16_t out = gSheet[(size_t)(sy + y) * SHEET_W + sx + PHOTO_W + 5 + x];
            const uint16_t in = gPhoto[y * PHOTO_W + x];
            int hit = -1;
            for (int k = 0; k < n2; ++k)
                if (ramp[k] == out) { hit = k; break; }
            if (hit < 0) ++off_ramp;
            else ++seen[hit];
            /* The texel the shader's point sampler picks, from the widened Rec.709
             * luma: weights, floor and the repeat_disable clamp all restated here. */
            const int luma = harness_luma709(in);
            int idx = luma * n2 / 255;
            if (idx > n2 - 1) idx = n2 - 1;
            law_bad += (out != ramp[idx]);
            /* The upstream sampler uses a float luma, so a pixel within one code
             * of a bin edge is the only place the two can disagree. Counting them
             * keeps the exact-match claim honest instead of quietly rounding. */
            const int trunc = harness_luma709_truncated(in);
            int tidx = trunc * n2 / 255;
            if (tidx > n2 - 1) tidx = n2 - 1;
            edge_slack += (tidx != idx);
            changed_map += (out != gBefore[(size_t)y * PHOTO_W + x]);
        }
    }
    for (int k = 0; k < n2; ++k) used += (seen[k] > 0);
    std::printf("P4 gradient map %d steps: %d off-ramp pixels, %d steps used (%d/%d/%d/%d),"
                " %d sampler-law mismatches, %d pixels within one luma code of a bin edge,"
                " %d of %d px changed\n",
                n2, off_ramp, used, seen[0], seen[1], seen[2], seen[3], law_bad, edge_slack,
                changed_map, PHOTO_W * PHOTO_H);
    check(off_ramp == 0, "a gradient map only ever emits its own ramp");
    check(law_bad == 0, "the ramp texel is the one the shader's luma sampling picks");
    check(used >= 3, "a 4-step duotone uses more than two of its steps on real art");
    label_above(sx, sy, oy, sx + PHOTO_W + 5, "SOURCE");
    label_above(sx + PHOTO_W + 5, sy, oy, ox + HALF_W + 6, "DUOTONE 4");

    /* Palette form: the plane stays, only the entries move. This is the cheap
     * re-skin the module exists for, so the sheet counts both halves of the claim.
     * It maps the sprite's own palette, because an out-of-range index plane is a
     * fixture bug rather than a test of the remap. */
    {
        const int bx = sx, by = sy + PHOTO_H + 16;
        VxpePalette2D src = gFigPal, mapped = gFigPal;
        uint8_t plane_copy[FIG * FIG];
        std::memcpy(plane_copy, gFigPlane, sizeof(gFigPlane));
        const int remapped = vxpe_pal_gradient_map_palette(&mapped, &src, &duotone);
        int moved_entries = 0;
        for (int i = 0; i < src.count; ++i) moved_entries += (mapped.color[i] != src.color[i]);
        const bool plane_same =
            std::memcmp(plane_copy, gFigPlane, sizeof(gFigPlane)) == 0;
        checker(bx, by, PHOTO_W, PHOTO_H, rgb(26, 22, 34), rgb(40, 34, 52), 8);
        VxpeBlitPal op{};
        op.dst_x = (int16_t)(bx + (PHOTO_W - FIG) / 2);
        op.dst_y = (int16_t)(by + (PHOTO_H - FIG) / 2);
        op.alpha = 255;
        op.blend = VXPE_BLEND_COPY;
        op.tint565 = 0xFFFF;
        op.clip_x = (int16_t)bx; op.clip_y = (int16_t)by;
        op.clip_w = (uint16_t)PHOTO_W; op.clip_h = (uint16_t)PHOTO_H;
        vxpe_pal_blit(gSheet, SHEET_W, SHEET_H, &gFigurePalSmall, &src, &op);
        copy_rect(gBefore, PHOTO_W, bx, by, PHOTO_W, PHOTO_H);
        vxpe_pal_blit(gSheet, SHEET_W, SHEET_H, &gFigurePalSmall, &mapped, &op);
        const int moved_px = count_changed(gBefore, PHOTO_W, bx, by, PHOTO_W, PHOTO_H);
        int cells = 0;
        for (int i = 0; i < FIG * FIG; ++i) cells += (gFigPlane[i] != 0);
        std::printf("P4 palette gradient map: %d of %d entries rewritten, %d plane cells"
                    " repainted of %d covered, plane bytes %s\n", moved_entries, remapped,
                    moved_px, cells, plane_same ? "untouched" : "CHANGED");
        check(remapped == src.count, "every palette entry gets an answer");
        check(moved_entries > 0, "the map actually moves the palette, not one entry of it");
        check(plane_same, "mapping a palette leaves the index plane exactly as it was");
        check(moved_px > 100, "a palette-only remap repaints the sprite it indexes");
        label_above(bx, by, sy + PHOTO_H, ox + HALF_W + 6, "PLANE + MAPPED PALETTE");
    }

    /* Posterise: 4 levels flat, 4 levels at the shader's maximum offset (the
     * field is Q8 and its top is 256, not 255), and the identity setting the
     * header measures at colors 255. */
    const int rx = ox + HALF_W + 6;
    const int colors[3] = {4, 4, 255};
    const int dith[3] = {0, 256, 0};
    const char* labels[3] = {"post 4 flat", "post 4 dithered", "post 255 = identity"};
    int identity_changed = -1, sampler_bad = 0, band_bad = 0;
    uint16_t flat_out[PHOTO_W * PHOTO_H];
    uint16_t dith_out[PHOTO_W * PHOTO_H];
    for (int a = 0; a < 3; ++a) {
        const int ay = oy + 12 + a * (PHOTO_H + 14);
        stamp(gPhoto, PHOTO_W, PHOTO_H, rx, ay);
        VxpePosterize2D fx{};
        if (!vxpe_posterize_init(&fx, colors[a], dith[a])) {
            std::printf("P4 posterize_init(%d,%d) refused\n", colors[a], dith[a]);
            check(false, "the posteriser accepts every setting its uniform allows");
            continue;
        }
        copy_rect(gBefore, PHOTO_W, rx, ay, PHOTO_W, PHOTO_H);
        vxpe_posterize_rect(gSheet, SHEET_W, SHEET_H, rx, ay, PHOTO_W, PHOTO_H, &fx);
        /* One bitmap per channel, because the claim is about codes: posterising to
         * 4 levels must not leave more than 4+1 of them standing (the n+1 law the
         * header names). */
        uint64_t bits[3] = {0, 0, 0};
        int changed = 0;
        for (int y = 0; y < PHOTO_H; ++y) {
            for (int x = 0; x < PHOTO_W; ++x) {
                const uint16_t out = gSheet[(size_t)(ay + y) * SHEET_W + rx + x];
                bits[0] |= 1ull << ((out >> 11) & 31);
                bits[1] |= 1ull << ((out >> 5) & 63);
                bits[2] |= 1ull << (out & 31);
                changed += (out != gBefore[(size_t)y * PHOTO_W + x]);
                /* The rectangle loop has to read its parity off the screen, not off
                 * the rectangle, or a posterised sprite slides off the lattice a
                 * dithered background under it is already on. */
                sampler_bad += (out != vxpe_posterize_color(
                                   &fx, gPhoto[y * PHOTO_W + x], ((rx + x) + (ay + y)) & 1));
                if (a == 0) flat_out[y * PHOTO_W + x] = out;
                else if (a == 1) dith_out[y * PHOTO_W + x] = out;
            }
        }
        int codes = 0;
        for (int k = 0; k < 3; ++k)
            for (int b = 0; b < 64; ++b) codes += (int)((bits[k] >> b) & 1ull);
        std::printf("P4 %-18s colors %3d dither %3d: %d distinct channel codes, %d of %d px"
                    " changed\n", labels[a], colors[a], dith[a], codes, changed,
                    PHOTO_W * PHOTO_H);
        if (a == 2) identity_changed = changed;
        else if (dith[a] != 0) band_bad += (codes > 3 * (colors[a] + 1));
        else band_bad += (codes > 3 * (colors[a] + 1));
        label_above(rx, ay, a == 0 ? oy : ay - (PHOTO_H + 14) + PHOTO_H, ox + PANEL_W,
                    labels[a]);
    }
    /* The alternation, measured between the two pictures rather than inside one
     * of them: the flat pass and the offset pass share a source, so a pixel where
     * they disagree is a pixel the dither moved, and the disagreements have to sit
     * on both parities or the offset only shifted the whole image. The cells share
     * a column and their rows are an even number apart, so the local lattice here
     * is the screen lattice up to a constant phase. */
    int differ = 0, differ_even = 0, differ_odd = 0;
    for (int y = 0; y < PHOTO_H; ++y) {
        for (int x = 0; x < PHOTO_W; ++x) {
            if (flat_out[y * PHOTO_W + x] == dith_out[y * PHOTO_W + x]) continue;
            ++differ;
            if (((x + y) & 1) != 0) ++differ_odd;
            else ++differ_even;
        }
    }
    std::printf("P4 posterise: %d pixels the offset moved (%d even parity, %d odd),"
                " %d rectangle pixels off the single-colour sampler, %d band-law problems\n",
                differ, differ_even, differ_odd, sampler_bad, band_bad);
    check(identity_changed == 0, "colors 255 undithered is the identity the LUT measurement says");
    check(band_bad == 0, "a 4-level posterise keeps each channel inside its band");
    check(sampler_bad == 0, "the rectangle samples the same LUT half as the screen parity names");
    check(differ > 0 && differ_even > 0 && differ_odd > 0,
          "the 2x2 ordered offset moves pixels on both parities, so it alternates");
}

/* --- panel 5: outline (module D) ----------------------------------------- */
constexpr int FIG_HOLE = 0;
constexpr int BLK = 24; /* the solid block's side, used to measure the inside inset */

int big_cover(int x, int y) {
    if (x < 0 || y < 0 || x >= FBIG || y >= FBIG) return 0;
    return gBigCover[y * FBIG + x];
}

/* A block has no interior holes, so the only empty neighbour an inside ring can
 * find is the void past the sprite's own rectangle. A square kernel at width w
 * reaches w pixels out, so a body pixel one w-cell window away from the edge is
 * the first whose kernel is entirely in bounds: the untouched interior is
 * (side - 2*w)^2. That is the same law the module test hand-computes for a 5x5
 * at width 1 (16 eaten, 3x3 left), scaled up so the sheet can see it. */
int block_cover(int x, int y) {
    return (x >= 0 && y >= 0 && x < BLK && y < BLK) ? 1 : 0;
}

/* Names the pixels where two cells disagree, because a count alone cannot say
 * whether the indexed path disagrees at the shape's edge (a real module bug) or
 * at one stray cell of the fixture (a sheet bug). `pad` is the sprite's margin
 * inside its window, so the coverage column reads the fixture at the local
 * coordinate that actually produced the pixel; the pattern column is the
 * checker's own phase, which says whether the two backdrops were ever equal. */
void diff_report(const char* tag, int aw, int ah, int ax, int ay, int bx, int by, int pad) {
    int shown = 0, total = 0;
    for (int y = 0; y < ah; ++y) {
        for (int x = 0; x < aw; ++x) {
            const uint16_t p = gSheet[(size_t)(ay + y) * SHEET_W + ax + x];
            const uint16_t q = gSheet[(size_t)(by + y) * SHEET_W + bx + x];
            if (p == q) continue;
            ++total;
            if (shown < 8) {
                ++shown;
                std::printf("   %s differ at %d,%d: 565 #%04x vs indexed #%04x"
                            " (cover %d, checker %d)\n", tag, x, y, p, q,
                            big_cover(x - pad, y - pad), ((x / 8 + y / 8) & 1));
            }
        }
    }
    if (total > shown) std::printf("   %s: %d further differences\n", tag, total - shown);
}

struct RingCensus {
    int changed, ring, body;
};

RingCensus census_window(int wx, int wy, int ww, int wh, int sx, int sy,
                         int (*cover)(int, int) = big_cover) {
    RingCensus c{0, 0, 0};
    for (int y = 0; y < wh; ++y) {
        for (int x = 0; x < ww; ++x) {
            const uint16_t before = gBefore[(size_t)y * ww + x];
            const uint16_t now = gSheet[(size_t)(wy + y) * SHEET_W + wx + x];
            if (now == before) continue;
            ++c.changed;
            const int lx = wx + x - sx, ly = wy + y - sy;
            if (cover(lx, ly)) ++c.body;
            else ++c.ring;
        }
    }
    return c;
}

/*
 * The inside cell cannot be read with the census above. border_only is off, so
 * every covered pixel is written: the eaten band gets the outline colour and the
 * interior keeps the sprite's own, and against a checker backdrop both count as
 * "changed", which is how a 320-pixel band hid inside a 576-pixel footprint.
 * Sorting the covered cells by what they look like separates them, and at full
 * alpha the two answers are the sprite colour and the outline colour outright.
 */
struct InsetCensus {
    int own, eaten, unwritten, stray, outside;
};

InsetCensus census_inset(int wx, int wy, int ww, int wh, int sx, int sy,
                         uint16_t body_color, uint16_t ring_color) {
    InsetCensus v{0, 0, 0, 0, 0};
    for (int y = 0; y < wh; ++y) {
        for (int x = 0; x < ww; ++x) {
            const uint16_t now = gSheet[(size_t)(wy + y) * SHEET_W + wx + x];
            const uint16_t before = gBefore[(size_t)y * ww + x];
            const int lx = wx + x - sx, ly = wy + y - sy;
            if (!block_cover(lx, ly)) {
                v.outside += (now != before);
                continue;
            }
            if (now == body_color) ++v.own;
            else if (now == ring_color) ++v.eaten;
            else if (now == before) ++v.unwritten;
            else ++v.stray;
        }
    }
    return v;
}

void panel_outline(int row) {
    const int ox = panel_x(0), oy = panel_y(row) + CAPTION_H;
    caption(0, row, "P5 OUTLINE: BRUSHES, INSIDE, BORDER, BLOCK");
    const int ww = FBIG + 8, wh = FBIG + 8;   /* the 1x ring window plus a margin */
    int coverCells = 0;
    for (int i = 0; i < FBIG * FBIG; ++i) coverCells += gBigCover[i];

    /* A solid opaque block, used for the two cells whose counts can be exact.
     * The figure has holes, so its ring size depends on the art; the block's
     * depends only on the kernel, which is the claim worth printing. */
    static uint16_t blkpx[BLK * BLK];
    const uint16_t blk_color = rgb(70, 120, 200);
    for (int i = 0; i < BLK * BLK; ++i) blkpx[i] = blk_color;
    VxpeSprite565 blk{};
    blk.pixels = blkpx; blk.mask = nullptr;
    blk.width = BLK; blk.height = BLK; blk.stride = BLK; blk.opaque = 1;

    /* Short enough to sit inside a 78-pitch column: the shape each cell names is
     * the brush plus the mode, and the printf lines carry the counts. */
    const char* labels[9] = {"DIAMOND", "CIRCLE", "SQUARE", "INSIDE", "BORDER",
                             "INDEXED",  "BLOCK OUT", "BLOCK IN", "W0 BORDER"};
    RingCensus c[9] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0},
                       {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
    InsetCensus ins{0, 0, 0, 0, 0};
    int cell_xy[9][2];
    for (int i = 0; i < 9; ++i) {
        const int col = i % 4, r = i / 4;
        const int cx = ox + 4 + col * 78, cy = oy + 16 + r * 68;
        cell_xy[i][0] = cx; cell_xy[i][1] = cy;
        checker(cx, cy, ww, wh, rgb(30, 26, 40), rgb(52, 46, 66), 8);
        copy_rect(gBefore, ww, cx, cy, ww, wh);
        const bool block = (i == 6 || i == 7);
        const int side = block ? BLK : FBIG;
        const int off = (ww - side) / 2;   /* centres the smaller fixture */
        VxpeOutlineOp op{};
        op.dst_x = (int16_t)(cx + off);
        op.dst_y = (int16_t)(cy + off);
        op.color565 = rgb(248, 232, 120);
        op.width = (i == 8) ? 0 : 4;
        op.brush = (i == 0) ? VXPE_OUTLINE_DIAMOND : (i == 1) ? VXPE_OUTLINE_CIRCLE
                                                            : VXPE_OUTLINE_SQUARE;
        op.inside = (i == 3 || i == 7) ? 1 : 0;
        op.border_only = (i == 4 || i == 8) ? 1 : 0;
        op.alpha = 255;
        op.clip_x = (int16_t)cx;
        op.clip_y = (int16_t)cy;
        op.clip_w = (uint16_t)ww;
        op.clip_h = (uint16_t)wh;
        if (i == 5)
            vxpe2d_blit_outline_pal(gSheet, SHEET_W, SHEET_H, &gFigurePalBig, &gFigPal, &op);
        else if (block)
            vxpe2d_blit_outline565(gSheet, SHEET_W, SHEET_H, &blk, &op);
        else
            vxpe2d_blit_outline565(gSheet, SHEET_W, SHEET_H, &gFigureBig, &op);
        c[i] = census_window(cx, cy, ww, wh, cx + off, cy + off,
                             block ? block_cover : big_cover);
        if (i == 7)
            ins = census_inset(cx, cy, ww, wh, cx + off, cy + off, blk_color, op.color565);
        /* The label goes in the gap above the window it names, bounded by the next
         * column's x: a name that cannot fit its own cell is a layout bug, and the
         * run says so instead of the sheet arriving with ink over the neighbour. */
        label_above(cx + 1, cy, r == 0 ? oy : cy - 68 + wh,
                    col == 3 ? ox + PANEL_W : cx + 78, labels[i]);
    }
    /* Kernel half-extents at width 4, from the three brush laws: the diamond is
     * 4-|i|, the circle is isqrt(20-i*i), the square is 4. Those are strictly
     * ordered, so the grown rings have to be too - a circle that came out smaller
     * than its diamond means the square root or the row loop is wrong. */
    const int block_ring_expected = (BLK + 2 * 4) * (BLK + 2 * 4) - BLK * BLK;
    const int block_core = (BLK - 2 * 4) * (BLK - 2 * 4);
    const int block_eaten_expected = BLK * BLK - block_core;
    std::printf("P5 body has %d covered cells of %d | rings: diamond %d, circle %d, square %d"
                " | figure inside %d, border-only %d ring and %d body, indexed %d\n",
                coverCells, FBIG * FBIG, c[0].ring, c[1].ring, c[2].ring, c[3].body,
                c[4].ring, c[4].body, c[5].ring);
    std::printf("P5 solid block: outside ring %d cells (rule names %d), body under it %d of %d"
                " | inside ate %d and left %d its own colour (rule names %d eaten, %d left),"
                " %d third colours, %d body cells not drawn, %d ring cells written outside\n",
                c[6].ring, block_ring_expected, c[6].body, BLK * BLK, ins.eaten, ins.own,
                block_eaten_expected, block_core, ins.stray, ins.unwritten, ins.outside);
    check(c[0].ring < c[1].ring && c[1].ring < c[2].ring,
          "the three brushes stay in the order their kernels guarantee");
    check(c[0].body == coverCells && c[2].body == coverCells,
          "an outside outline still draws the whole sprite body");
    /* The figure is thin and holey, so a width-4 inside ring can legitimately eat
     * every cell of it; "never past the shape, and at least one cell eaten" is the
     * law that holds for any art. The exact count lives on the block cell. */
    check(c[3].ring == 0 && c[3].body > 0 && c[3].body <= coverCells,
          "an inside ring eats into the shape and never grows past it");
    check(c[4].body == 0 && c[4].ring == c[2].ring,
          "keep_border_only drops the body and keeps exactly the same ring");
    check(c[5].ring == c[2].ring && c[5].body == coverCells,
          "the indexed outline agrees with the 565 one cell for cell");
    check(c[6].ring == block_ring_expected && c[6].body == BLK * BLK,
          "a square kernel on a hole-free shape inflates it to exactly side + 2*width");
    /* The three counts together are the inside law: the band the kernel reaches
     * out of is the outline colour, everything deeper keeps the body colour, and
     * nothing lands outside the sprite rectangle. */
    check(ins.eaten == block_eaten_expected && ins.own == block_core,
          "an inside ring eats a band of exactly width and leaves the core its own colour");
    check(ins.stray == 0 && ins.unwritten == 0,
          "the inside cell draws every covered pixel, in one of the two legal colours");
    check(ins.outside == 0 && c[7].ring == 0,
          "an inside ring never writes past the sprite rectangle");
    const int indexed_diff = rect_diff(gSheet, SHEET_W, cell_xy[5][0], cell_xy[5][1],
                                       gSheet, SHEET_W, cell_xy[2][0], cell_xy[2][1], ww, wh);
    std::printf("P5 indexed vs 565 outline pictures: %d pixels differ\n", indexed_diff);
    if (indexed_diff) diff_report("P5 indexed", ww, wh, cell_xy[5][0], cell_xy[5][1],
                                  cell_xy[2][0], cell_xy[2][1], 4);
    check(indexed_diff == 0, "one shape, two storage forms, one picture");

    /* Width 0 with keep_border_only is the invisible sprite the header works
     * through: the kernel is the pixel's own position, so the paint test
     * contradicts the neighbour test everywhere and nothing at all is written. */
    std::printf("P5 width 0, border only: %d pixels changed\n", c[8].changed);
    check(c[8].changed == 0, "a width-0 border-only outline is invisible, as the law says");
}

/* --- panel 6: drop shadow (module D) ------------------------------------- */
int expected_shadow(int sx, int sy, int dx, int dy, int wx, int wy, int ww, int wh) {
    int n = 0;
    for (int y = 0; y < wh; ++y) {
        for (int x = 0; x < ww; ++x) {
            const int px = wx + x, py = wy + y;
            if (big_cover(px - sx, py - sy)) continue;            /* erased under the body */
            if (!big_cover(px - sx - dx, py - sy - dy)) continue; /* off-plane sample: nothing */
            ++n;
        }
    }
    return n;
}

void panel_shadow(int row) {
    const int ox = panel_x(1), oy = panel_y(row) + CAPTION_H;
    caption(1, row, "P6 DROP SHADOW, ERASED BODY, INDEXED");
    const char* labels[4] = {"SHADOW + BODY", "SHADOW ONLY", "OFFSET -9,+7", "INDEXED"};
    const int ww = FBIG + 12, wh = FBIG + 12;
    const int dxs[4] = {5, 5, -9, 5}, dys[4] = {5, 5, 7, 5};
    int expect_total = 0, painted_total = 0;
    int cell_xy[4][2];
    /* The shadow-only cell's own pre-shadow picture, kept past the loop: gBefore
     * is reused by every cell, and reading it after the fact compares one cell
     * against another cell's backdrop, which always "moves" the whole sprite. */
    uint16_t shadow_snap[72 * 72];
    const int snap_stride = 72;
    for (int i = 0; i < 4; ++i) {
        /* A 150-wide column pitch, not a 66 one: the window is only 60 across, and
         * a name like "OFFSET -9,+7" needs the room the gap gives it. The panel is
         * 320 wide, so the pair of cells still sits inside its own half. */
        const int col = i % 2, r = i / 2;
        const int cx = ox + 8 + col * 150, cy = oy + 24 + r * (wh + 40);
        cell_xy[i][0] = cx; cell_xy[i][1] = cy;
        const int sx = cx + 2, sy = cy + 2;
        checker(cx, cy, ww, wh, rgb(40, 34, 54), rgb(66, 58, 84), 8);
        copy_rect(gBefore, ww, cx, cy, ww, wh);
        if (i != 1) {
            VxpeBlit565 b{};
            b.dst_x = (int16_t)sx;
            b.dst_y = (int16_t)sy;
            b.alpha = 255;
            b.blend = VXPE_BLEND_COPY;
            b.tint565 = 0xFFFF;
            b.clip_x = (int16_t)cx; b.clip_y = (int16_t)cy;
            b.clip_w = (uint16_t)ww; b.clip_h = (uint16_t)wh;
            vxpe2d_blit(gSheet, SHEET_W, SHEET_H, &gFigureBig, &b);
        }
        copy_rect(gBefore, ww, cx, cy, ww, wh);
        if (i == 1) copy_rect(shadow_snap, snap_stride, cx, cy, ww, wh);
        VxpeShadowOp op{};
        op.dst_x = (int16_t)sx;
        op.dst_y = (int16_t)sy;
        op.dx = (int16_t)dxs[i];
        op.dy = (int16_t)dys[i];
        op.color565 = VXPE_SHADOW_DEFAULT_COLOR565;
        op.alpha = VXPE_SHADOW_DEFAULT_ALPHA;
        op.clip_x = (int16_t)cx; op.clip_y = (int16_t)cy;
        op.clip_w = (uint16_t)ww; op.clip_h = (uint16_t)wh;
        if (i == 3) vxpe2d_blit_shadow_pal(gSheet, SHEET_W, SHEET_H, &gFigurePalBig, &gFigPal, &op);
        else vxpe2d_blit_shadow565(gSheet, SHEET_W, SHEET_H, &gFigureBig, &op);
        const int painted = count_changed(gBefore, ww, cx, cy, ww, wh);
        const int expected = expected_shadow(sx, sy, dxs[i], dys[i], cx, cy, ww, wh);
        expect_total += expected;
        painted_total += painted;
        std::printf("P6 %-15s offset %+d,%+d: %d cells painted, the silhouette rule"
                    " names %d\n", labels[i], dxs[i], dys[i], painted, expected);
        check(painted == expected, "the shadow lands on exactly the shifted silhouette the"
                                   " shader's erase leaves");
        label_above(cx + 1, cy, r == 0 ? oy : cy - (wh + 40) + wh,
                    col == 1 ? ox + PANEL_W : cx + 150, labels[i]);
    }
    /* The body's own pixels are never a shadow: that is DropShadow.gdshaderinc:17
     * arriving as a hole in the mask rather than as a colour under the sprite. */
    int body_touched = 0;
    for (int y = 0; y < FBIG; ++y)
        for (int x = 0; x < FBIG; ++x) {
            if (!big_cover(x, y)) continue;
            const int px = cell_xy[1][0] + 2 + x, py = cell_xy[1][1] + 2 + y;
            body_touched += (gSheet[(size_t)py * SHEET_W + px] !=
                             shadow_snap[(size_t)(py - cell_xy[1][1]) * snap_stride +
                                          (px - cell_xy[1][0])]);
        }
    std::printf("P6 shadow-only cell: %d body pixels moved by the shadow blit, %d painted of"
                " %d expected across the four cells\n", body_touched, painted_total, expect_total);
    check(body_touched == 0, "a shadow never paints where the sprite body already is");
    const int indexed_diff = rect_diff(gSheet, SHEET_W, cell_xy[3][0], cell_xy[3][1],
                                       gSheet, SHEET_W, cell_xy[0][0], cell_xy[0][1], ww, wh);
    std::printf("P6 indexed shadow + body vs the 565 pair: %d pixels differ\n", indexed_diff);
    if (indexed_diff) diff_report("P6 indexed", ww, wh, cell_xy[3][0], cell_xy[3][1],
                                  cell_xy[0][0], cell_xy[0][1], 2);
    check(indexed_diff == 0, "the indexed shadow blit draws the 565 shadow's picture");
}

/* --- panel 7: tolerance recolour (module E) ------------------------------ */
/* The editor's acceptance law, restated per pixel: abs() on each of r, g, b
 * against the same tolerance, on widened channels. Nothing about the core's
 * range-scan optimisation is reused, which is the point of the count. */
int accepts(const VxpeReplaceColor565& fx, uint16_t c) {
    if (fx.tolerance == 0u) return c == fx.target;
    return abs_int(chan_r(c) - chan_r(fx.target)) <= fx.tolerance &&
           abs_int(chan_g(c) - chan_g(fx.target)) <= fx.tolerance &&
           abs_int(chan_b(c) - chan_b(fx.target)) <= fx.tolerance;
}

void panel_recolour(int row) {
    const int ox = panel_x(0), oy = panel_y(row) + CAPTION_H;
    caption(0, row, "P7 TOLERANCE 0/8/24/100, PLANE AND INDEX");
    const int tols[4] = {0, 8, 24, 100};
    uint16_t scratch[PL_W * PL_H];
    int law_bad = 0, idempotent_bad = 0;
    for (int i = 0; i < 4; ++i) {
        const int sx = ox + 5, dx = ox + 5 + PL_W + 8;
        const int y = oy + 14 + i * (PL_H + 10);
        if (y + PL_H > oy + PANEL_H) break;
        std::memcpy(scratch, gPlane, sizeof(scratch));
        stamp(gPlane, PL_W, PL_H, sx, y);
        VxpeReplaceColor565 fx{};
        if (!vxpe_replace_color_init(&fx, gRecolourTarget, gRecolourWith, tols[i])) {
            std::printf("P7 init(%d) refused\n", tols[i]);
            check(false, "every tolerance the slider can hold is accepted");
            continue;
        }
        stamp(gPlane, PL_W, PL_H, dx, y);
        copy_rect(gBefore, PL_W, dx, y, PL_W, PL_H);
        vxpe2d_replace_color_rect(gPlane, scratch, PL_W, PL_H, 0, 0, 0, PL_W, PL_H, &fx);
        /* Write the recoloured plane into the cell, then count what moved. The
         * expectation comes from the box law over the source pixels, not from the
         * resolved ranges the core built. */
        stamp(scratch, PL_W, PL_H, dx, y);
        int expected = 0, changed = 0, wrong = 0;
        for (int p = 0; p < PL_W * PL_H; ++p) {
            const bool hit = accepts(fx, gPlane[p]);
            expected += hit;
            if (hit && scratch[p] != fx.replacement) ++wrong;
            if (!hit && scratch[p] != gPlane[p]) ++wrong;
        }
        for (int p = 0; p < PL_W * PL_H; ++p)
            if (scratch[p] != gBefore[(size_t)(p / PL_W) * PL_W + (p % PL_W)]) ++changed;
        law_bad += (wrong != 0 || changed != expected);
        /* Idempotence, which the header states outright: the replacement is
         * outside the band, so a second pass has nothing left to do. */
        copy_rect(gBefore, PL_W, dx, y, PL_W, PL_H);
        vxpe2d_replace_color_rect(scratch, scratch, PL_W, PL_H, 0, 0, 0, PL_W, PL_H, &fx);
        idempotent_bad += count_changed(gBefore, PL_W, dx, y, PL_W, PL_H);

        std::printf("P7 tol %3d: %d of %d px accepted (band %dx%dx%d codes), %d recoloured,"
                    " %d wrong, second pass moved %d\n", tols[i], expected, PL_W * PL_H,
                    fx.n_r, fx.n_g, fx.n_b, changed, wrong,
                    count_changed(gBefore, PL_W, dx, y, PL_W, PL_H));
        char lab[32];
        std::snprintf(lab, sizeof(lab), "tol %d", tols[i]);
        label_above(sx, y, i == 0 ? oy : y - (PL_H + 10) + PL_H, dx, "SOURCE");
        label_above(dx, y, i == 0 ? oy : y - (PL_H + 10) + PL_H, ox + HALF_W, lab);
    }
    std::printf("P7 plane arms: %d rule violations, %d pixels a second pass moved\n",
                law_bad, idempotent_bad);
    check(law_bad == 0, "the accepted set is exactly the editor's per-channel box");
    check(idempotent_bad == 0, "running the same recolour twice is a no-op");

    /* The two indexed questions, side by side: rewrite the palette (O(count), the
     * plane untouched) or move the bytes (O(pixels), the palette untouched). */
    const int rx = ox + HALF_W + 4;
    {
        /* The sprite's own palette, so every index the plane holds is in range and
         * the only thing moving between the two blits is the entry table. */
        VxpePalette2D pal = gFigPal, copy = gFigPal;
        VxpeReplaceColor565 fx{};
        vxpe_replace_color_init(&fx, gFigPal.color[4], rgb(60, 220, 190), 24);
        int expected_entries = 0;
        for (int i = 0; i < pal.count; ++i) expected_entries += accepts(fx, pal.color[i]);
        const int rewritten = vxpe_pal_replace_color(&copy, &fx);
        int actually_moved = 0;
        for (int i = 0; i < pal.count; ++i)
            actually_moved += (copy.color[i] != pal.color[i]);
        std::printf("P7 palette recolour: %d of %d entries in the band, %d reported rewritten,"
                    " %d visibly moved\n", expected_entries, pal.count, rewritten, actually_moved);
        check(rewritten == expected_entries && rewritten > 0,
              "the palette form rewrites exactly the entries the box admits");
        check(actually_moved == expected_entries,
              "an entry outside the band keeps the colour it had");
        /* Draw the sprite through both palettes: the plane bytes never changed, yet
         * the picture does, which is the O(count) claim made visible. The exact
         * count is the plane's cells whose tone sits in the band. */
        const int px = rx, py = oy + 14;
        checker(px, py, PHOTO_W, PHOTO_H, rgb(26, 22, 34), rgb(44, 38, 58), 8);
        VxpeBlitPal op{};
        op.dst_x = (int16_t)(px + (PHOTO_W - FIG) / 2);
        op.dst_y = (int16_t)(py + (PHOTO_H - FIG) / 2);
        op.alpha = 255;
        op.blend = VXPE_BLEND_COPY;
        op.tint565 = 0xFFFF;
        op.clip_x = (int16_t)px; op.clip_y = (int16_t)py;
        op.clip_w = (uint16_t)PHOTO_W; op.clip_h = (uint16_t)PHOTO_H;
        vxpe_pal_blit(gSheet, SHEET_W, SHEET_H, &gFigurePalSmall, &pal, &op);
        copy_rect(gBefore, PHOTO_W, px, py, PHOTO_W, PHOTO_H);
        vxpe_pal_blit(gSheet, SHEET_W, SHEET_H, &gFigurePalSmall, &copy, &op);
        const int repainted = count_changed(gBefore, PHOTO_W, px, py, PHOTO_W, PHOTO_H);
        int expected_px = 0;
        for (int i = 0; i < FIG * FIG; ++i)
            expected_px += (gFigPlane[i] != 0 && accepts(fx, pal.color[gFigPlane[i]]));
        std::printf("P7 same plane, remapped palette: %d sprite pixels repainted, the band"
                    " names %d of them\n", repainted, expected_px);
        check(repainted == expected_px && repainted > 0,
              "a palette-only recolour repaints exactly the pixels of the moved tones");
        label_above(px, py, oy, ox + PANEL_W, "PALETTE FORM");
    }
    {
        /* Byte form: a dithered pair of tones collapsed onto one. The hole index
         * and any byte past the palette are never accepted, whatever they look
         * like, so the plane's transparent cells have to come back unchanged. */
        uint8_t plane[FIG * FIG];
        std::memcpy(plane, gFigPlane, sizeof(plane));
        VxpePalette2D pal;
        vxpe_pal_reset(&pal);
        for (int i = 0; i < gFigPal.count; ++i) vxpe_pal_add(&pal, gFigPal.color[i]);
        const uint8_t transparent = 0;
        const int src_index = 4, dst_index = 6;
        VxpeReplaceColor565 fx{};
        vxpe_replace_color_init(&fx, pal.color[src_index], pal.color[dst_index], 0);
        int expected_bytes = 0, holes = 0;
        for (int i = 0; i < FIG * FIG; ++i) {
            const bool hit = plane[i] != transparent && plane[i] < pal.count &&
                             vxpe_replace_color_match565(&fx, pal.color[plane[i]]);
            expected_bytes += hit;
            holes += (plane[i] == transparent);
        }
        vxpe_pal_replace_index_rect(plane, FIG, FIG, 0, 0, 0, FIG, FIG, &pal, &fx, transparent,
                                    dst_index);
        int moved = 0, hole_broken = 0, past = 0;
        for (int i = 0; i < FIG * FIG; ++i) {
            moved += (plane[i] != gFigPlane[i]);
            hole_broken += (gFigPlane[i] == transparent && plane[i] != transparent);
            past += (plane[i] != dst_index && plane[i] != transparent &&
                     gFigPlane[i] != plane[i]);
        }
        std::printf("P7 index collapse %d->%d: %d bytes moved, rule names %d, %d holes broken,"
                    " %d unexpected values, %d hole cells in the sprite\n", src_index, dst_index,
                    moved, expected_bytes, hole_broken, past, holes);
        check(moved == expected_bytes && moved > 0, "the byte form moves exactly the accepted cells");
        check(hole_broken == 0, "a transparent index is never accepted, whatever it looks like");
        check(past == 0, "an accepted byte lands on the destination index and nowhere else");
        const int px = rx, py = oy + 14 + PHOTO_H + 16;
        if (py + PHOTO_H <= oy + PANEL_H) {
            /* The untouched plane on the left, the collapsed bytes on the right,
             * both through the same unchanged palette: the picture moves exactly
             * where the plane moved, which is the O(pixels) half of the pair.
             * The two sprites sit side by side, so the compare is footprint to
             * footprint rather than window to window, and the backdrop is flat -
             * on a checker the two sprites' own holes would disagree on colour
             * and the count would measure the pattern, not the plane. */
            vxpe2d_fill_rect(gSheet, SHEET_W, SHEET_H, px, py, PHOTO_W, PHOTO_H,
                             rgb(30, 26, 40));
            VxpeSpritePal sp{};
            sp.index = plane; sp.width = FIG; sp.height = FIG; sp.stride = FIG;
            sp.transparent = transparent;
            VxpeSpritePal sp0{};
            sp0.index = gFigPlane; sp0.width = FIG; sp0.height = FIG; sp0.stride = FIG;
            sp0.transparent = transparent;
            VxpeBlitPal op{};
            const int sprite_y = py + (PHOTO_H - FIG) / 2;
            op.dst_y = (int16_t)sprite_y;
            op.alpha = 255;
            op.blend = VXPE_BLEND_COPY;
            op.tint565 = 0xFFFF;
            op.clip_x = (int16_t)px; op.clip_y = (int16_t)py;
            op.clip_w = (uint16_t)PHOTO_W; op.clip_h = (uint16_t)PHOTO_H;
            op.dst_x = (int16_t)(px + 4);
            vxpe_pal_blit(gSheet, SHEET_W, SHEET_H, &sp0, &pal, &op);
            op.dst_x = (int16_t)(px + 4 + FIG + 6);
            vxpe_pal_blit(gSheet, SHEET_W, SHEET_H, &sp, &pal, &op);
            const int moved_px = rect_diff(gSheet, SHEET_W, px + 4, sprite_y,
                                           gSheet, SHEET_W, px + 4 + FIG + 6, sprite_y,
                                           FIG, FIG);
            std::printf("P7 byte form beside the untouched plane: %d pixels differ, the plane"
                        " moved %d bytes\n", moved_px, moved);
            check(moved_px == moved, "the two pictures disagree exactly where the bytes did");
            label_above(px, py, oy + 14 + PHOTO_H, ox + PANEL_W, "BYTE FORM COLLAPSED");
        }
    }
}

/* --- panel 8: tags, cursor modes, onion skin (module F) ------------------ */
void panel_anim(int row) {
    const int ox = panel_x(1), oy = panel_y(row) + CAPTION_H;
    caption(1, row, "P8 ONION SKIN, CURSORS, TAG SNAP");

    static const VxpeAnimTag kTags[2] = {{"walk", 0, 3}, {"attack", 4, 5}};
    VxpeAnimClip clip{};
    clip.frames = gFrames;
    clip.frame_count = ANIM_N;
    clip.frame_ms = 40;
    clip.tags = kTags;
    clip.tag_count = 2;
    clip.mode = VXPE_ANIM_MODE_CYCLE;

    /* Onion cells: the ghosts land on the current frame's own rectangle, which is
     * the only arrangement that makes an afterimage read as motion. */
    VxpeOnionSkin skin{};
    skin.past = 2;
    skin.future = 2;
    skin.opacity = VXPE_ONION_OPACITY_DEFAULT;
    skin.blue_red = 1;
    const int cs = 96, ch = 84;
    const int cur = 3;
    int ghost_alpha_bad = 0, ghost_px_bad = 0, refused_bad = 0;
    for (int variant = 0; variant < 3; ++variant) {
        const int cx = ox + 5 + variant * (cs + 5), cy = oy + 14;
        VxpeOnionSkin s = skin;
        if (variant == 1) s.blue_red = 0;
        if (variant == 2) { s.opacity = 60; s.past = 4; s.future = 4; }
        checker(cx, cy, cs, ch, rgb(24, 20, 32), rgb(40, 34, 52), 8);
        const int fx = cx + (cs - ANIM_FW * ANIM_SCALE) / 2, fy = cy + 10;
        /* Draw farthest first so the nearest ghost lies over the ones behind it,
         * the same order the editor composites its afterimage layers in. */
        for (int side = 0; side < 2; ++side) {
            for (int layer = VXPE_ONION_MAX; layer >= 1; --layer) {
                VxpeBlit565 op{};
                const int got = vxpe_onion_blit(&clip, &s, cur, layer, side, fx, fy,
                                                ANIM_FW * ANIM_SCALE, ANIM_FH * ANIM_SCALE, &op);
                const int limit = side ? s.future : s.past;
                const int want = vxpe_onion_frame(cur, layer, side, ANIM_N);
                if ((got != 0) != (want >= 0 && layer <= limit)) ++refused_bad;
                if (!got) continue;
                if (want < 0) continue;
                const int exp_alpha = s.opacity / layer;
                if (op.alpha != (uint8_t)exp_alpha) ++ghost_alpha_bad;
                copy_rect(gBefore, cs, cx, cy, cs, ch);
                op.clip_x = (int16_t)cx; op.clip_y = (int16_t)cy;
                op.clip_w = (uint16_t)cs; op.clip_h = (uint16_t)ch;
                vxpe2d_blit(gSheet, SHEET_W, SHEET_H, &gAtlasSprite, &op);
                const int painted = count_changed(gBefore, cs, cx, cy, cs, ch);
                int cells = 0;
                const VxpeRectI r = clip.frames[want];
                for (int y = 0; y < r.h; ++y)
                    for (int x = 0; x < r.w; ++x)
                        cells += gAtlasMask[((r.y + y) * gAtlasSprite.width + r.x + x) >> 3] &
                                 (0x80u >> (((r.y + y) * gAtlasSprite.width + r.x + x) & 7))
                                     ? 1
                                     : 0;
                /* The ghost is a scaled blit, so each covered source cell lands as
                 * ANIM_SCALE^2 pixels; a ghost that painted a third of its frame is
                 * a clipped rectangle, not a faint one. */
                const int want_px = cells * ANIM_SCALE * ANIM_SCALE;
                if (painted != want_px) {
                    ++ghost_px_bad;
                    std::printf("   P8 ghost variant %d side %d layer %d frame %d: %d px painted,"
                                " %d cells scaled = %d\n", variant, side, layer, want, painted,
                                cells, want_px);
                }
                if (variant == 0 && layer == 1 && side == 0)
                    std::printf("P8 onion layer 1 past: frame %d, alpha %d of %d, %d px painted"
                                " over %d cells\n", want, op.alpha, s.opacity, painted, cells);
            }
        }
        VxpeBlit565 b{};
        b.src = clip.frames[cur];
        b.dst_x = (int16_t)fx;
        b.dst_y = (int16_t)fy;
        b.dst_w = ANIM_FW * ANIM_SCALE;
        b.dst_h = ANIM_FH * ANIM_SCALE;
        b.alpha = 255;
        b.blend = VXPE_BLEND_COPY;
        b.tint565 = 0xFFFF;
        b.clip_x = (int16_t)cx; b.clip_y = (int16_t)cy;
        b.clip_w = (uint16_t)cs; b.clip_h = (uint16_t)ch;
        vxpe2d_blit(gSheet, SHEET_W, SHEET_H, &gAtlasSprite, &b);
        /* Above the window, not inside it: drawn at the cell's own top row these
         * names used to sit on the afterimages they label, and a ghost that reads
         * as ink is a ghost nobody can judge. */
        label_above(cx, cy, oy, variant == 2 ? ox + PANEL_W : cx + cs + 5,
                    variant == 0 ? "RED BLUE TINT"
                                  : variant == 1 ? "UNTINTED" : "OP 60, 4+4");
    }
    std::printf("P8 onion skin: %d falloff mismatches, %d ghosts with the wrong cell count,"
                " %d window refusals disagreed\n", ghost_alpha_bad, ghost_px_bad, refused_bad);
    check(ghost_alpha_bad == 0, "the ghost opacity falls off as opacity/i, truncating");
    check(ghost_px_bad == 0, "each ghost draws exactly its frame's covered cells");
    check(refused_bad == 0, "a layer off either end, or past the descriptor's window, draws nothing");

    /* Cursor modes over the walk region 0..3: the visited sequence is what an
     * artist judges in the timeline, so it is drawn as a strip of tiles, one per
     * step, coloured by frame. */
    const char* modeLabel[3] = {"ONCE  ", "CYCLE ", "PINGPONG"};
    const uint8_t modes[3] = {VXPE_ANIM_MODE_ONCE, VXPE_ANIM_MODE_CYCLE, VXPE_ANIM_MODE_PINGPONG};
    const uint16_t frameColors[ANIM_N] = {
        rgb(220, 60, 60), rgb(220, 150, 60), rgb(220, 220, 70), rgb(90, 210, 90),
        rgb(80, 170, 230), rgb(170, 110, 240)};
    int seq_bad = 0, batch_bad = 0, mode_bad = 0;
    for (int a = 0; a < 3; ++a) {
        const int ry = oy + 14 + ch + 8 + a * 22;
        const int rx = ox + 5;
        VxpeAnimClip c = clip;
        c.mode = modes[a];
        VxpeAnimState st{};
        vxpe_anim_reset_at(&st, &c, &kTags[0]);
        uint16_t seq[14];
        for (int s = 0; s < 14; ++s) {
            seq[s] = st.frame;
            vxpe_anim_step(&st, &c, &kTags[0], 40);
        }
        for (int s = 0; s < 14; ++s)
            vxpe2d_fill_rect(gSheet, SHEET_W, SHEET_H, rx + s * 10, ry + 10, 9, 9,
                             frameColors[seq[s] % ANIM_N]);
        std::printf("P8 mode %s: %d %d %d %d | %d %d %d %d | %d %d %d %d  (finished %d)\n",
                    modeLabel[a], seq[0], seq[1], seq[2], seq[3], seq[4], seq[5], seq[6], seq[7],
                    seq[8], seq[9], seq[10], seq[11], (int)st.finished);
        /* Laws, not a re-run of the advance loop: once stops on the region's last
         * frame and says so; cycle comes back round every four steps; ping-pong
         * never finishes and its step sequence is symmetric around the turn. */
        if (a == 0) {
            mode_bad += (seq[3] != 3 || seq[13] != 3 || st.finished == 0);
        } else if (a == 1) {
            for (int s = 0; s < 14; ++s) seq_bad += (seq[s] != s % 4);
        } else {
            int forward = 1, prev = seq[0];
            for (int s = 1; s < 14; ++s) {
                const int d = seq[s] - prev;
                if (d != forward && d != -forward) ++seq_bad;
                if (d == 0) ++seq_bad;
                if (seq[s] == 3 || seq[s] == 0) forward = -forward;
                prev = seq[s];
            }
            mode_bad += (st.finished != 0);
        }
        /* The advance consumes delta one frame at a time, so a single 560 ms tick
         * has to land on the same frame as fourteen 40 ms ones. */
        VxpeAnimState big{};
        vxpe_anim_reset_at(&big, &c, &kTags[0]);
        vxpe_anim_step(&big, &c, &kTags[0], 560);
        batch_bad += (big.frame != st.frame);
        /* The mode name goes over the strip it names; on the strip row it used to
         * print through the first four tiles. */
        label_above(rx, ry + 10, a == 0 ? oy + 14 + ch : ry - 22 + 19, ox + PANEL_W,
                    modeLabel[a]);
    }
    std::printf("P8 cursor laws: %d sequence violations, %d mode endpoint problems,"
                " %d batching disagreements\n", seq_bad, mode_bad, batch_bad);
    check(seq_bad == 0, "cycle and ping-pong step over the region exactly as the editor's"
                        " timeout handler does");
    check(mode_bad == 0, "once stops and reports it, ping-pong never finishes");
    check(batch_bad == 0, "one big delta crosses the same frames as the same time in ticks");

    /* Tag lookup and the duration scale, measured under the mode rows. */
    const int foundWalk = vxpe_anim_tag_find(&clip, "walk");
    const int foundCase = vxpe_anim_tag_find(&clip, "Walk");
    const int foundMiss = vxpe_anim_tag_find(&clip, "idle");
    uint16_t from = 99, to = 99;
    const int regionOk = vxpe_anim_tag_region(&clip, &kTags[1], &from, &to);
    VxpeAnimClip over = clip;
    static const VxpeAnimTag kOver = {"over", 4, 40};
    over.tags = &kOver;
    over.tag_count = 1;
    uint16_t of2 = 99, ot2 = 99;
    const int clampOk = vxpe_anim_tag_region(&over, &kOver, &of2, &ot2);
    VxpeAnimState snap{};
    vxpe_anim_reset_at(&snap, &clip, &kTags[1]);
    std::printf("P8 tags: walk at %d, Walk at %d, idle at %d, attack region [%u,%u] ok %d,"
                " region 4..40 clamped to [%u,%u] ok %d, snap lands on frame %u\n",
                foundWalk, foundCase, foundMiss, from, to, regionOk, of2, ot2, clampOk,
                snap.frame);
    check(foundWalk == 0 && foundCase == -1 && foundMiss == -1,
          "tag lookup is an exact byte compare, so two spellings are two names");
    check(regionOk == 1 && from == 4 && to == 5, "a tag resolves to its inclusive region");
    check(clampOk == 1 && of2 == 4 && ot2 == ANIM_N - 1,
          "a region running past the sheet clamps instead of playing off it");
    check(snap.frame == 4, "switching tags lands on the new region's first frame");

    VxpeAnimClip slow = clip;
    slow.duration_scale_q8 = 512;
    VxpeAnimState s256{}, s512{};
    vxpe_anim_reset_at(&s256, &clip, &kTags[0]);
    vxpe_anim_reset_at(&s512, &slow, &kTags[0]);
    vxpe_anim_step(&s256, &clip, &kTags[0], 40);
    vxpe_anim_step(&s512, &slow, &kTags[0], 40);
    const uint16_t d256 = vxpe_anim_frame_duration_ms(&clip, 0);
    const uint16_t d512 = vxpe_anim_frame_duration_ms(&slow, 0);
    std::printf("P8 duration: frame 0 is %u ms at scale 256 and %u ms at 512; one 40 ms tick"
                " advanced to %u and %u\n", d256, d512, s256.frame, s512.frame);
    check(d256 == 40 && d512 == 80, "the duration scale is a Q8.8 multiplier on each frame");
    check(s256.frame == 1 && s512.frame == 0, "a doubled scale holds every frame twice as long");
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
    build_layer();
    build_figure();
    build_photo();
    build_plane();
    build_atlas();
    vxpe2d_fill_rect(gSheet, SHEET_W, SHEET_H, 0, 0, SHEET_W, SHEET_H, rgb(16, 14, 22));

    panel_blend_modes(0);
    panel_layer_coverage(0);
    panel_dither_library(1);
    panel_gradient_posterize(1);
    panel_outline(2);
    panel_shadow(2);
    panel_recolour(3);
    panel_anim(3);

    const char* path = argc > 1 ? argv[1] : "pixelorama_sheet.ppm";
    write_ppm(path);
    std::printf("pixelorama_sheet: wrote %s (%dx%d)\n", path, SHEET_W, SHEET_H);
    if (gFailures) {
        std::printf("pixelorama_sheet: %d FAILURES\n", gFailures);
        return 1;
    }
    std::printf("pixelorama_sheet: OK\n");
    return 0;
}
