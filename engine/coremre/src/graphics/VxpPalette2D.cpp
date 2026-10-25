/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * VxpPalette2D implementation: integer HLS colour control, luma-weighted
 * nearest-index search, palette-lock and Bayer palette dithering, and the
 * indexed sprite blitter. No heap, no floating point.
 */
#include "graphics/VxpPalette2D.h"

#include "graphics/VxpBlend2D.h"

#include <stddef.h>

namespace {

/* Each graphics module keeps its own blend helpers; see VxpSpriteFx.cpp and
 * VxpVfx2D.cpp for the same idiom. Sharing them would put a header in the hot
 * include chain of every blit for four inlined lines. The modes beyond those
 * four are not duplicated: they dispatch into VxpBlend2D, so an indexed layer
 * and an RGB565 layer in the same frame agree on what SCREEN means. */
inline int clamp_i(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline uint16_t tint565(uint16_t src, uint16_t tint) {
    if (tint == 0xFFFFu) return src;
    const uint32_t sr = (src >> 11) & 31u;
    const uint32_t sg = (src >> 5) & 63u;
    const uint32_t sb = src & 31u;
    const uint32_t tr = (tint >> 11) & 31u;
    const uint32_t tg = (tint >> 5) & 63u;
    const uint32_t tb = tint & 31u;
    const uint32_t r = (sr * tr + 15u) / 31u;
    const uint32_t g = (sg * tg + 31u) / 63u;
    const uint32_t b = (sb * tb + 15u) / 31u;
    return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

inline uint16_t alpha565(uint16_t dst, uint16_t src, uint8_t alpha) {
    if (alpha == 0) return dst;
    if (alpha == 255) return src;
    const uint32_t inv = 255u - alpha;
    const uint32_t dr = (dst >> 11) & 31u;
    const uint32_t dg = (dst >> 5) & 63u;
    const uint32_t db = dst & 31u;
    const uint32_t sr = (src >> 11) & 31u;
    const uint32_t sg = (src >> 5) & 63u;
    const uint32_t sb = src & 31u;
    const uint32_t r = (sr * alpha + dr * inv + 127u) / 255u;
    const uint32_t g = (sg * alpha + dg * inv + 127u) / 255u;
    const uint32_t b = (sb * alpha + db * inv + 127u) / 255u;
    return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

inline uint16_t add565(uint16_t dst, uint16_t src, uint8_t alpha) {
    if (alpha == 0) return dst;
    uint32_t dr = (dst >> 11) & 31u;
    uint32_t dg = (dst >> 5) & 63u;
    uint32_t db = dst & 31u;
    const uint32_t sr = ((src >> 11) & 31u) * alpha / 255u;
    const uint32_t sg = ((src >> 5) & 63u) * alpha / 255u;
    const uint32_t sb = (src & 31u) * alpha / 255u;
    dr += sr; if (dr > 31u) dr = 31u;
    dg += sg; if (dg > 63u) dg = 63u;
    db += sb; if (db > 31u) db = 31u;
    return static_cast<uint16_t>((dr << 11) | (dg << 5) | db);
}

inline uint16_t multiply565(uint16_t dst, uint16_t src, uint8_t alpha) {
    if (alpha == 0) return dst;
    const uint32_t dr = (dst >> 11) & 31u;
    const uint32_t dg = (dst >> 5) & 63u;
    const uint32_t db = dst & 31u;
    const uint32_t sr = (src >> 11) & 31u;
    const uint32_t sg = (src >> 5) & 63u;
    const uint32_t sb = src & 31u;
    const uint32_t mr = (dr * sr + 15u) / 31u;
    const uint32_t mg = (dg * sg + 31u) / 63u;
    const uint32_t mb = (db * sb + 15u) / 31u;
    return alpha565(dst, static_cast<uint16_t>((mr << 11) | (mg << 5) | mb), alpha);
}

inline uint16_t blend565(uint16_t dst, uint16_t src, uint8_t alpha, uint8_t mode) {
    switch (mode) {
        case VXPE_BLEND_ADD: return add565(dst, src, alpha);
        case VXPE_BLEND_MULTIPLY: return multiply565(dst, src, alpha);
        case VXPE_BLEND_COPY:
        case VXPE_BLEND_ALPHA: return alpha565(dst, src, alpha);
        default:
            /* DARKEN..LUMINOSITY (VXPE_BLEND_DARKEN upward) live in VxpBlend2D so
             * the indexed and the RGB565 layers share one formula per mode. */
            return vxpe_blend_cover565(dst, src, mode, alpha);
    }
}

inline uint16_t pack565(int r8, int g8, int b8) {
    const int r = (r8 * 31 + 127) / 255;
    const int g = (g8 * 63 + 127) / 255;
    const int b = (b8 * 31 + 127) / 255;
    return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

inline void unpack565(uint16_t c, int& r, int& g, int& b) {
    r = (((c >> 11) & 31) * 255 + 15) / 31;
    g = (((c >> 5) & 63) * 255 + 31) / 63;
    b = ((c & 31) * 255 + 15) / 31;
}

/* Rec.601 luma in 0..255, integer only. */
inline int luma565(uint16_t c) {
    int r, g, b;
    unpack565(c, r, g, b);
    return (r * 77 + g * 150 + b * 29) >> 8;
}

/* Hue is Q10 turns: 1024 units = 360 degrees, so one unit is 0.35 degrees.
 * Saturation and luminance are 0..255. */
inline void hls565(uint16_t c, int& h, int& s, int& l) {
    int r, g, b;
    unpack565(c, r, g, b);
    const int mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
    const int mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    const int sum = mx + mn;
    const int d = mx - mn;
    l = sum / 2;
    if (d == 0) { h = 0; s = 0; return; }
    const int denom = l <= 127 ? sum : (510 - sum);
    s = (d * 255 + denom / 2) / denom;
    int q;
    int k;
    if (mx == r) { q = ((g - b) * 170 + d / 2) / d; k = (g >= b) ? 0 : 6; }
    else if (mx == g) { q = ((b - r) * 170 + d / 2) / d; k = 2; }
    else { q = ((r - g) * 170 + d / 2) / d; k = 4; }
    h = (q + (k * 1024) / 6 + 1024) & 1023;
}

inline int hue2rgb(int p, int q, int t) {
    if (t < 0) t += 1024;
    if (t >= 1024) t -= 1024;
    if (t * 6 < 1024) return p + (q - p) * t * 6 / 1024;
    if (t * 2 < 1024) return q;
    if (t * 3 < 2048) return p + (q - p) * (683 - t) * 6 / 1024;
    return p;
}

inline uint16_t from_hls(int h, int s, int l) {
    h &= 1023;
    s = clamp_i(s, 0, 255);
    l = clamp_i(l, 0, 255);
    if (s == 0) return pack565(l, l, l);
    const int q = l < 128 ? (l * (256 + s)) / 256 : (l + s - (l * s) / 256);
    const int p = 2 * l - q;
    return pack565(clamp_i(hue2rgb(p, q, h + 341), 0, 255),
                   clamp_i(hue2rgb(p, q, h), 0, 255),
                   clamp_i(hue2rgb(p, q, h - 341), 0, 255));
}

inline int lerp_i(int a, int b, int t255) {
    return a + (b - a) * t255 / 255;
}

/* Nearest and second-nearest entry under the editor's luma-weighted metric.
 * The pair is what the dithered lock needs; nearest alone would have to be
 * recomputed twice per pixel. */
inline void nearest2(const VxpePalette2D* p, uint16_t c, int& best, int& alt) {
    int r, g, b;
    unpack565(c, r, g, b);
    int b0 = -1, b1 = -1;
    long d0 = 0, d1 = 0;
    for (int i = 0; i < p->count; ++i) {
        int pr, pg, pb;
        unpack565(p->color[i], pr, pg, pb);
        const long dr = r - pr, dg = g - pg, db = b - pb;
        const long d = 2 * dr * dr + 4 * dg * dg + db * db;
        if (b0 < 0 || d < d0) { d1 = d0; b1 = b0; d0 = d; b0 = i; }
        else if (b1 < 0 || d < d1) { d1 = d; b1 = i; }
    }
    best = b0 < 0 ? 0 : b0;
    alt = b1 < 0 ? best : b1;
}

inline uint32_t cache_slot(uint16_t c) {
    return (static_cast<uint32_t>(c) * 2654435761u) >> 24 & (VXPE_PALCACHE_SLOTS - 1);
}

}  // namespace

extern "C" {

/* The Bayer matrices themselves are defined in VxpRender2D.cpp, the translation
 * unit every build links; they are declared in this module's header so the whole
 * core shares one dither phase. */

void vxpe_pal_reset(VxpePalette2D* palette) {
    if (palette == nullptr) return;
    palette->count = 0;
}

int vxpe_pal_add(VxpePalette2D* palette, uint16_t color565) {
    if (palette == nullptr || palette->count >= VXPE_PALETTE_MAX) return -1;
    palette->color[palette->count] = color565;
    return palette->count++;
}

int vxpe_pal_from565(VxpePalette2D* palette, const uint16_t* colors, int count) {
    if (palette == nullptr || colors == nullptr || count <= 0) return 0;
    vxpe_pal_reset(palette);
    for (int i = 0; i < count; ++i) {
        if (vxpe_pal_add(palette, colors[i]) < 0) break;
    }
    return palette->count;
}

void vxpe_pal_cache_reset(VxpePalCache* cache) {
    if (cache == nullptr) return;
    for (int i = 0; i < VXPE_PALCACHE_SLOTS; ++i) cache->valid[i] = 0;
}

uint8_t vxpe_pal_index(const VxpePalette2D* palette, uint16_t color565) {
    if (palette == nullptr || palette->count == 0) return 0;
    int best, alt;
    nearest2(palette, color565, best, alt);
    return static_cast<uint8_t>(best);
}

uint8_t vxpe_pal_index_cached(const VxpePalette2D* palette, VxpePalCache* cache,
                              uint16_t color565) {
    if (palette == nullptr || palette->count == 0) return 0;
    if (cache == nullptr) return vxpe_pal_index(palette, color565);
    const uint32_t slot = cache_slot(color565);
    if (cache->valid[slot] && cache->tag[slot] == color565) return cache->index[slot];
    int best, alt;
    nearest2(palette, color565, best, alt);
    cache->tag[slot] = color565;
    cache->index[slot] = static_cast<uint8_t>(best);
    cache->alt[slot] = static_cast<uint8_t>(alt);
    cache->valid[slot] = 1;
    return static_cast<uint8_t>(best);
}

void vxpe_pal_lock_rect(const VxpePalette2D* palette, VxpePalCache* cache,
                        uint16_t* fb, int fb_w, int fb_h,
                        int x, int y, int w, int h) {
    if (palette == nullptr || palette->count == 0 || fb == nullptr) return;
    if (fb_w <= 0 || fb_h <= 0 || w <= 0 || h <= 0) return;
    const int x0 = clamp_i(x, 0, fb_w);
    const int x1 = clamp_i(x + w, 0, fb_w);
    const int y0 = clamp_i(y, 0, fb_h);
    const int y1 = clamp_i(y + h, 0, fb_h);
    for (int py = y0; py < y1; ++py) {
        uint16_t* row = fb + py * fb_w;
        for (int px = x0; px < x1; ++px) {
            row[px] = palette->color[vxpe_pal_index_cached(palette, cache, row[px])];
        }
    }
}

void vxpe_pal_lock_rect_dither(const VxpePalette2D* palette, VxpePalCache* cache,
                               uint16_t* fb, int fb_w, int fb_h,
                               int x, int y, int w, int h) {
    if (palette == nullptr || palette->count < 2 || fb == nullptr) return;
    if (fb_w <= 0 || fb_h <= 0 || w <= 0 || h <= 0) return;
    const int x0 = clamp_i(x, 0, fb_w);
    const int x1 = clamp_i(x + w, 0, fb_w);
    const int y0 = clamp_i(y, 0, fb_h);
    const int y1 = clamp_i(y + h, 0, fb_h);
    VxpePalCache local;
    VxpePalCache* use = cache;
    if (use == nullptr) {
        vxpe_pal_cache_reset(&local);
        use = &local;
    }
    for (int py = y0; py < y1; ++py) {
        uint16_t* row = fb + py * fb_w;
        const int brow = (py & 3) * 4;
        for (int px = x0; px < x1; ++px) {
            const uint16_t c = row[px];
            const uint32_t slot = cache_slot(c);
            uint16_t a, b;
            if (use->valid[slot] && use->tag[slot] == c) {
                a = palette->color[use->index[slot]];
                b = palette->color[use->alt[slot]];
            } else {
                int best, alt;
                nearest2(palette, c, best, alt);
                use->tag[slot] = c;
                use->index[slot] = static_cast<uint8_t>(best);
                use->alt[slot] = static_cast<uint8_t>(alt);
                use->valid[slot] = 1;
                a = palette->color[best];
                b = palette->color[alt];
            }
            if (a == c || a == b) { row[px] = a; continue; }
            const int la = luma565(a), lb = luma565(b), lc = luma565(c);
            int lo = la, hi = lb, span;
            if (lo <= hi) { span = hi - lo; }
            else { lo = lb; hi = la; span = hi - lo; }
            if (span <= 0) { row[px] = a; continue; }
            /* How far the ideal colour sits between the two palette entries, as
             * 0..255, compared against the screen-space Bayer threshold. The
             * threshold runs from the dark entry to the bright one, so the
             * weight only needs inverting when the nearest entry is the dark
             * side of the pair. */
            int w_a = (lc - lo) * 255 / span;
            if (la < lb) w_a = 255 - w_a;
            w_a = clamp_i(w_a, 0, 255);
            const int threshold = vxpe_bayer4[brow + (px & 3)] * 17;
            row[px] = (w_a > threshold) ? a : b;
        }
    }
}

void vxpe_pal_blit(uint16_t* fb, int fb_w, int fb_h,
                   const VxpeSpritePal* sprite, const VxpePalette2D* palette,
                   const VxpeBlitPal* op) {
    if (fb == nullptr || sprite == nullptr || palette == nullptr || op == nullptr) return;
    if (palette->count == 0 || sprite->index == nullptr) return;
    if (fb_w <= 0 || fb_h <= 0 || sprite->width == 0 || sprite->height == 0) return;
    if (op->alpha == 0) return;

    int sx = op->src.x, sy = op->src.y;
    int sw = op->src.w, sh = op->src.h;
    if (sw <= 0 || sh <= 0) { sx = 0; sy = 0; sw = sprite->width; sh = sprite->height; }
    if (sx < 0) { sw += sx; sx = 0; }
    if (sy < 0) { sh += sy; sy = 0; }
    if (sx + sw > sprite->width) sw = sprite->width - sx;
    if (sy + sh > sprite->height) sh = sprite->height - sy;
    if (sw <= 0 || sh <= 0) return;

    int cx = op->clip_x, cy = op->clip_y, cw = op->clip_w, ch = op->clip_h;
    if (cw <= 0 || ch <= 0) { cx = 0; cy = 0; cw = fb_w; ch = fb_h; }
    const int clip_x0 = clamp_i(cx, 0, fb_w);
    const int clip_y0 = clamp_i(cy, 0, fb_h);
    const int clip_x1 = clamp_i(cx + cw, 0, fb_w);
    const int clip_y1 = clamp_i(cy + ch, 0, fb_h);

    /* Tinting a 565 sprite costs three multiplies per pixel; on an indexed
     * sprite it costs three per palette entry, so the row is resolved once. */
    uint16_t lut[VXPE_PALETTE_MAX];
    for (int i = 0; i < palette->count; ++i) {
        lut[i] = tint565(palette->color[i], op->tint565);
    }

    const uint16_t stride = sprite->stride ? sprite->stride : sprite->width;
    const int use_dither = op->dither;
    for (int row = 0; row < sh; ++row) {
        const int dy = op->dst_y + row;
        if (dy < clip_y0 || dy >= clip_y1) continue;
        const int sy_full = sy + (op->flip_y ? (sh - 1 - row) : row);
        uint16_t* dst = fb + dy * fb_w;
        const uint8_t* src = sprite->index + static_cast<uint32_t>(sy_full) * stride;
        for (int col = 0; col < sw; ++col) {
            const int dx = op->dst_x + col;
            if (dx < clip_x0 || dx >= clip_x1) continue;
            const int sx_full = sx + (op->flip_x ? (sw - 1 - col) : col);
            const uint8_t idx = src[sx_full];
            if (idx == sprite->transparent) continue;
            if (sprite->mask != nullptr) {
                const uint32_t bit = static_cast<uint32_t>(sy_full) * sprite->width
                                   + static_cast<uint32_t>(sx_full);
                if ((sprite->mask[bit >> 3] & static_cast<uint8_t>(0x80u >> (bit & 7u))) == 0) {
                    continue;
                }
            }
            if (use_dither) {
                /* Hard-pixel coverage: the sprite either owns this screen cell or
                 * it does not, so the palette is never left behind. The blend mode
                 * still applies, at full strength, in the owned cells. */
                if (op->alpha < 255u) {
                    const int threshold = vxpe_bayer4[(dy & 3) * 4 + (dx & 3)] * 17;
                    if (op->alpha <= threshold) continue;
                }
                dst[dx] = blend565(dst[dx], lut[idx], 255u, op->blend);
                continue;
            }
            dst[dx] = blend565(dst[dx], lut[idx], op->alpha, op->blend);
        }
    }
}

void vxpe_pal_remap(VxpePalette2D* out, const VxpePalette2D* src,
                    const uint8_t* index_of, int count) {
    if (out == nullptr || src == nullptr || index_of == nullptr) return;
    if (count <= 0 || count > VXPE_PALETTE_MAX) count = src->count;
    if (count > VXPE_PALETTE_MAX) count = VXPE_PALETTE_MAX;
    vxpe_pal_reset(out);
    for (int i = 0; i < count; ++i) {
        const uint8_t from = index_of[i];
        /* An out-of-range source index maps to entry 0 rather than dropping the
         * entry: index planes must stay the same length to stay drawable. */
        vxpe_pal_add(out, src->color[from < src->count ? from : 0]);
    }
}

uint16_t vxpe_pal_shift565(uint16_t color565, int16_t hue_q10,
                           uint16_t sat_q8, uint16_t val_q8) {
    int h, s, l;
    hls565(color565, h, s, l);
    h = (h + hue_q10) & 1023;
    s = s * sat_q8 / 256;
    l = l * val_q8 / 256;
    return from_hls(h, s, l);
}

void vxpe_pal_hls(uint16_t color565, VxpeHls* out) {
    if (out == nullptr) return;
    int h, s, l;
    hls565(color565, h, s, l);
    out->h_q10 = static_cast<int16_t>(h);
    out->s = static_cast<uint8_t>(s);
    out->l = static_cast<uint8_t>(l);
}

uint16_t vxpe_pal_from_hls(const VxpeHls* hls) {
    if (hls == nullptr) return 0;
    return from_hls(hls->h_q10, hls->s, hls->l);
}

void vxpe_pal_ramp_default(VxpeRamp2D* cfg) {
    if (cfg == nullptr) return;
    /* +-60 Q10 units is +-21 degrees, so the ramp travels 42 degrees of hue end
     * to end - the mean within-ramp drift measured over the ten newest front
     * page pieces on 2026-10-22 (reports/pixeljoint-survey/survey.json, re-run
     * with reports/harness_pixeljoint_survey.py). The widest piece in that
     * sample reached 88 degrees, so anything much past a tenth of the wheel
     * starts reading as two hues rather than one shaded object. */
    cfg->hue_start_q10 = -60;
    cfg->hue_end_q10 = 60;
    /* The same survey puts the dark end at mean saturation 0.482 and the light
     * end at 0.647, a ratio of 0.745, so the dark end keeps 191/256 of the base
     * saturation. The ramp still desaturates into shadow - that is the practice
     * - just not as far as an eyeballed preset did. */
    cfg->sat_start = 191;
    cfg->sat_end = 256;
    cfg->val_start = 56;
    cfg->val_end = 232;
}

int vxpe_pal_ramp(uint16_t* out, int n, uint16_t base565, const VxpeRamp2D* cfg) {
    if (out == nullptr || cfg == nullptr || n <= 0) return 0;
    if (n > VXPE_PALETTE_MAX) n = VXPE_PALETTE_MAX;
    int h0, s0, l0;
    hls565(base565, h0, s0, l0);
    for (int i = 0; i < n; ++i) {
        const int t = (n > 1) ? (i * 255) / (n - 1) : 0;
        const int hue = h0 + lerp_i(cfg->hue_start_q10, cfg->hue_end_q10, t);
        const int sat = (s0 * lerp_i(cfg->sat_start, cfg->sat_end, t)) / 256;
        const int val = lerp_i(cfg->val_start, cfg->val_end, t);
        out[i] = from_hls(hue, sat, val);
    }
    return n;
}

}  /* extern "C" */
