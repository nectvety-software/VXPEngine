/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * VxpBlend2D implementation: Pixelorama's blend cases at RGB565 channel depth.
 *
 * Every formula is the shader's, evaluated with the channel's own maximum (31
 * for R and B, 63 for G) instead of 1.0, so no expansion to 8 bits and no
 * requantisation loss happens on the way in and out. The three modes whose
 * normalised form divides by a *variable* (color burn, color dodge, divide) read
 * a q8 reciprocal of that variable, and soft light's sqrt reads a q8 table
 * indexed by the channel value: 192 uint16 of rodata total, which is what buys
 * a hot loop with no software divide on ARMv5TE.
 */
#include "graphics/VxpBlend2D.h"

#include <stddef.h>

#include "graphics/VxpRender2D.h"

namespace {

/* recipN[t] = round(256 * N / t) for t = 1..N; slot 0 is the caller's "divide by
 * zero" case and is never read (each mode decides what an empty channel means). */
static const uint16_t vxpe_blend_recip5[32] = {
        0,  7936,  3968,  2645,  1984,  1587,  1323,  1134,
      992,   882,   794,   721,   661,   610,   567,   529,
      496,   467,   441,   418,   397,   378,   361,   345,
      331,   317,   305,   294,   283,   274,   265,   256,
};
static const uint16_t vxpe_blend_recip6[64] = {
        0, 16128,  8064,  5376,  4032,  3226,  2688,  2304,
     2016,  1792,  1613,  1466,  1344,  1241,  1152,  1075,
     1008,   949,   896,   849,   806,   768,   733,   701,
      672,   645,   620,   597,   576,   556,   538,   520,
      504,   489,   474,   461,   448,   436,   424,   414,
      403,   393,   384,   375,   367,   358,   351,   343,
      336,   329,   323,   316,   310,   304,   299,   293,
      288,   283,   278,   273,   269,   264,   260,   256,
};
/* sqrtN[v] = round(256 * sqrt(v / N)), the soft light branch's normalised sqrt. */
static const uint16_t vxpe_blend_sqrt5[32] = {
        0,    46,    65,    80,    92,   103,   113,   122,
      130,   138,   145,   152,   159,   166,   172,   178,
      184,   190,   195,   200,   206,   211,   216,   221,
      225,   230,   234,   239,   243,   248,   252,   256,
};
static const uint16_t vxpe_blend_sqrt6[64] = {
        0,    32,    46,    56,    65,    72,    79,    85,
       91,    97,   102,   107,   112,   116,   121,   125,
      129,   133,   137,   141,   144,   148,   151,   155,
      158,   161,   164,   168,   171,   174,   177,   180,
      182,   185,   188,   191,   194,   196,   199,   201,
      204,   207,   209,   211,   214,   216,   219,   221,
      223,   226,   228,   230,   233,   235,   237,   239,
      241,   244,   246,   248,   250,   252,   254,   256,
};

inline int clamp_i(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

template <int M>
inline const uint16_t* recip_table();
template <> inline const uint16_t* recip_table<31>() { return vxpe_blend_recip5; }
template <> inline const uint16_t* recip_table<63>() { return vxpe_blend_recip6; }

template <int M>
inline const uint16_t* sqrt_table();
template <> inline const uint16_t* sqrt_table<31>() { return vxpe_blend_sqrt5; }
template <> inline const uint16_t* sqrt_table<63>() { return vxpe_blend_sqrt6; }

/* The two modes the light modes are built from, so overlay and hard light cost
 * the same as either of them rather than re-deriving the products. */
inline int mul_chan(int b, int s, int M) { return (b * s + (M >> 1)) / M; }
inline int screen_chan(int b, int s, int M) {
    return M - mul_chan(M - b, M - s, M);
}

/* Overlay and hard light are one pair of branches with the driver swapped:
 * 2 * base * blend while the driving channel is under half lit, then
 * 1 - 2 * (1 - base) * (1 - blend) above it. Both carry the factor two, which is
 * what separates them from plain multiply and screen - dropping it is what the
 * exhaustive sweep caught on the first run. GLSL's round() of a normalised
 * channel is 1 as soon as the channel passes half its maximum, so the tie
 * belongs to the lighter branch: 2 * driver >= M. */
inline int overlay_chan(int b, int s, int M, bool base_drives) {
    const int driver = base_drives ? b : s;
    if (2 * driver < M) {
        return clamp_i((2 * b * s + (M >> 1)) / M, 0, M);
    }
    return clamp_i(M - (2 * (M - b) * (M - s) + (M >> 1)) / M, 0, M);
}

inline int soft_light_chan(int b, int s, int M, const uint16_t* sqrt_q8) {
    const int x = (b * 256 + (M >> 1)) / M;
    const int y = (s * 256 + (M >> 1)) / M;
    int out_q8;
    if (2 * b < M) {
        /* 2xy + x^2 * (1 - 2y), in q8: (512XY + X^2(256-2Y)) / 65536 */
        out_q8 = (512 * x * y + x * x * (256 - 2 * y) + 32768) >> 16;
    } else {
        /* sqrt(x)(2y - 1) + 2x(1 - y), in q8 */
        const int sq = sqrt_q8[b];
        out_q8 = (sq * (2 * y - 256) + 2 * x * (256 - y) + 128) >> 8;
    }
    out_q8 = clamp_i(out_q8, 0, 256);
    return (out_q8 * M + 128) >> 8;
}

template <int M>
inline int chan_blend(int b, int s, uint8_t mode) {
    switch (mode) {
        case VXPE_BLEND_DARKEN: return b < s ? b : s;
        case VXPE_BLEND_LIGHTEN: return b > s ? b : s;
        case VXPE_BLEND_MULTIPLY: return mul_chan(b, s, M);
        case VXPE_BLEND_ADD: return clamp_i(b + s, 0, M);
        case VXPE_BLEND_LINEAR_BURN: return clamp_i(b + s - M, 0, M);
        case VXPE_BLEND_SCREEN: return screen_chan(b, s, M);
        case VXPE_BLEND_SUBTRACT: return clamp_i(b - s, 0, M);
        case VXPE_BLEND_DIFFERENCE: return b > s ? b - s : s - b;
        case VXPE_BLEND_EXCLUSION: return clamp_i(b + s - 2 * mul_chan(b, s, M), 0, M);
        case VXPE_BLEND_OVERLAY: return overlay_chan(b, s, M, true);
        case VXPE_BLEND_HARD_LIGHT: return overlay_chan(b, s, M, false);
        case VXPE_BLEND_SOFT_LIGHT:
            return soft_light_chan(b, s, M, sqrt_table<M>());
        case VXPE_BLEND_COLOR_BURN: {
            /* 1 - (1 - x)/y, y == 0 -> black, which is what clamping produces. */
            if (s <= 0) return 0;
            const int t = ((M - b) * recip_table<M>()[s] + 128) >> 8;
            return clamp_i(M - t, 0, M);
        }
        case VXPE_BLEND_COLOR_DODGE: {
            /* x/(1-y); a fully lit blend channel blows the base out to white. */
            const int d = M - s;
            if (d <= 0) return b > 0 ? M : 0;
            return clamp_i((b * recip_table<M>()[d] + 128) >> 8, 0, M);
        }
        case VXPE_BLEND_DIVIDE: {
            /* x/y; an empty blend channel leaves nothing to divide by. */
            if (s <= 0) return b > 0 ? M : 0;
            return clamp_i((b * recip_table<M>()[s] + 128) >> 8, 0, M);
        }
        case VXPE_BLEND_COPY:
        case VXPE_BLEND_ALPHA:
        default:
            return s;
    }
}

/* The four non-separable cases: split both colours with the core's one HLS
 * model, swap the components the mode names, re-join. */
inline uint16_t hls_blend(uint16_t backdrop, uint16_t blend, uint8_t mode) {
    VxpeHls a, b;
    vxpe_pal_hls(backdrop, &a);
    vxpe_pal_hls(blend, &b);
    switch (mode) {
        case VXPE_BLEND_HUE:        a.h_q10 = b.h_q10; break;
        case VXPE_BLEND_SATURATION: a.s = b.s; break;
        case VXPE_BLEND_COLOR:      a.h_q10 = b.h_q10; a.s = b.s; break;
        case VXPE_BLEND_LUMINOSITY: a.l = b.l; break;
        default: break;
    }
    return vxpe_pal_from_hls(&a);
}

inline bool is_hls_mode(uint8_t mode) {
    return mode >= VXPE_BLEND_HUE && mode <= VXPE_BLEND_LUMINOSITY;
}

inline uint16_t pack565(int r, int g, int b) {
    r = clamp_i(r, 0, 31);
    g = clamp_i(g, 0, 63);
    b = clamp_i(b, 0, 31);
    return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

/* Source-over with the mode's result as the incoming colour: the shader's
 * `mix(prev.rgb, result.rgb, cur.a)` at 0..255 coverage, per channel. */
inline uint16_t cover565(uint16_t backdrop, uint16_t result, uint8_t coverage) {
    const int inv = 256 - coverage;
    const int br = (backdrop >> 11) & 31;
    const int bg = (backdrop >> 5) & 63;
    const int bb = backdrop & 31;
    const int rr = (result >> 11) & 31;
    const int rg = (result >> 5) & 63;
    const int rb = result & 31;
    return pack565((br * inv + rr * coverage + 128) >> 8,
                   (bg * inv + rg * coverage + 128) >> 8,
                   (bb * inv + rb * coverage + 128) >> 8);
}

inline int positive_mod(int value, int mod) {
    if (mod <= 0) return 0;
    const int r = value % mod;
    return r < 0 ? r + mod : r;
}

/* Same ownership rule as the blitter's bayer_owned(): coverage 255 owns every
 * cell, and below that the shared 4x4 matrix decides. Reading it from
 * screen coordinates is what keeps a dithered layer in phase with the layers
 * under it.
 *
 * The *_pattern entry points pass a VxpeDitherPattern, which opts that layer out
 * of the historic scaling and onto Pixelorama's byte thresholds with its
 * `value >= threshold` step. NULL - what vxpe2d_blend_rect and every shipped
 * call site pass - keeps the rule the layer already dithered against, and so does
 * a pattern that fails its own size check. */
inline int dither_owned(int dx, int dy, uint8_t coverage,
                        const VxpeDitherPattern* pattern) {
    if (pattern != nullptr && vxpe_dither_pattern_ok(pattern)) {
        return vxpe_dither_pattern_owned(pattern, dx, dy, coverage);
    }
    if (coverage >= 255u) return 1;
    return coverage > static_cast<uint32_t>(vxpe_bayer4[positive_mod(dy, 4) * 4
                                                    + positive_mod(dx, 4)]) * 17u;
}

} // namespace

extern "C" {

uint16_t vxpe_blend565(uint16_t backdrop, uint16_t blend, uint8_t mode) {
    /* An id past the table behaves like the editor's switch default, which is
     * NORMAL: the upper colour simply lands on the target. */
    if (mode > VXPE_BLEND_LUMINOSITY) return blend;
    if (is_hls_mode(mode)) return hls_blend(backdrop, blend, mode);
    switch (mode) {
        case VXPE_BLEND_COPY:
        case VXPE_BLEND_ALPHA:
            return blend;
        default: break;
    }
    const int br = (backdrop >> 11) & 31;
    const int bg = (backdrop >> 5) & 63;
    const int bb = backdrop & 31;
    const int sr = (blend >> 11) & 31;
    const int sg = (blend >> 5) & 63;
    const int sb = blend & 31;
    return pack565(chan_blend<31>(br, sr, mode),
                   chan_blend<63>(bg, sg, mode),
                   chan_blend<31>(bb, sb, mode));
}

uint16_t vxpe_blend_cover565(uint16_t backdrop, uint16_t source,
                             uint8_t mode, uint8_t coverage) {
    if (coverage == 0u) return backdrop;
    const uint16_t result = vxpe_blend565(backdrop, source, mode);
    if (coverage >= 255u) return result;
    return cover565(backdrop, result, coverage);
}

static void blend_rect_impl(uint16_t* fb, int fb_w, int fb_h,
                            const uint16_t* src, int src_w, int src_h, int src_stride,
                            int x, int y, const VxpeBlendOp* op,
                            const VxpeDitherPattern* pattern) {
    if (fb == nullptr || src == nullptr || op == nullptr ||
        fb_w <= 0 || fb_h <= 0 || src_w <= 0 || src_h <= 0) {
        return;
    }
    if (src_stride <= 0) src_stride = src_w;
    if (op->coverage == 0u) return;

    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + src_w;
    int y1 = y + src_h;
    if (x1 > fb_w) x1 = fb_w;
    if (y1 > fb_h) y1 = fb_h;

    for (int dy = y0; dy < y1; ++dy) {
        const int sy = dy - y;
        uint16_t* row = fb + static_cast<size_t>(dy) * fb_w;
        const uint16_t* srow = src + static_cast<size_t>(sy) * src_stride;
        for (int dx = x0; dx < x1; ++dx) {
            const int sx = dx - x;
            if (op->mask != nullptr && !op->opaque) {
                const int bit = sy * src_w + sx;
                if ((op->mask[bit >> 3] & static_cast<uint8_t>(0x80u >> (bit & 7))) == 0) {
                    continue;
                }
            }
            uint16_t* dst = row + dx;
            if (op->dither) {
                if (!dither_owned(dx, dy, op->coverage, pattern)) continue;
                *dst = vxpe_blend565(*dst, srow[sx], op->mode);
            } else {
                *dst = vxpe_blend_cover565(*dst, srow[sx], op->mode, op->coverage);
            }
        }
    }
}

void vxpe2d_blend_rect(uint16_t* fb, int fb_w, int fb_h,
                       const uint16_t* src, int src_w, int src_h, int src_stride,
                       int x, int y, const VxpeBlendOp* op) {
    blend_rect_impl(fb, fb_w, fb_h, src, src_w, src_h, src_stride, x, y, op, nullptr);
}

void vxpe2d_blend_rect_pattern(uint16_t* fb, int fb_w, int fb_h,
                               const uint16_t* src, int src_w, int src_h,
                               int src_stride, int x, int y,
                               const VxpeBlendOp* op,
                               const VxpeDitherPattern* pattern) {
    blend_rect_impl(fb, fb_w, fb_h, src, src_w, src_h, src_stride, x, y, op, pattern);
}

static void blend_rect_pal_impl(uint16_t* fb, int fb_w, int fb_h,
                                const uint8_t* index, int src_w, int src_h, int stride,
                                const VxpePalette2D* palette, uint8_t transparent,
                                int x, int y, const VxpeBlendOp* op,
                                const VxpeDitherPattern* pattern) {
    if (fb == nullptr || index == nullptr || palette == nullptr || op == nullptr ||
        fb_w <= 0 || fb_h <= 0 || src_w <= 0 || src_h <= 0 || palette->count == 0u) {
        return;
    }
    if (stride <= 0) stride = src_w;
    if (op->coverage == 0u) return;

    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + src_w;
    int y1 = y + src_h;
    if (x1 > fb_w) x1 = fb_w;
    if (y1 > fb_h) y1 = fb_h;

    for (int dy = y0; dy < y1; ++dy) {
        const int sy = dy - y;
        uint16_t* row = fb + static_cast<size_t>(dy) * fb_w;
        const uint8_t* irow = index + static_cast<size_t>(sy) * stride;
        for (int dx = x0; dx < x1; ++dx) {
            const int sx = dx - x;
            const uint8_t idx = irow[sx];
            if (idx == transparent || idx >= palette->count) continue;
            if (op->mask != nullptr && !op->opaque) {
                const int bit = sy * src_w + sx;
                if ((op->mask[bit >> 3] & static_cast<uint8_t>(0x80u >> (bit & 7))) == 0) {
                    continue;
                }
            }
            uint16_t* dst = row + dx;
            const uint16_t source = palette->color[idx];
            if (op->dither) {
                if (!dither_owned(dx, dy, op->coverage, pattern)) continue;
                *dst = vxpe_blend565(*dst, source, op->mode);
            } else {
                *dst = vxpe_blend_cover565(*dst, source, op->mode, op->coverage);
            }
        }
    }
}

void vxpe2d_blend_rect_pal(uint16_t* fb, int fb_w, int fb_h,
                           const uint8_t* index, int src_w, int src_h, int stride,
                           const VxpePalette2D* palette, uint8_t transparent,
                           int x, int y, const VxpeBlendOp* op) {
    blend_rect_pal_impl(fb, fb_w, fb_h, index, src_w, src_h, stride, palette,
                        transparent, x, y, op, nullptr);
}

void vxpe2d_blend_rect_pal_pattern(uint16_t* fb, int fb_w, int fb_h,
                                   const uint8_t* index, int src_w, int src_h,
                                   int stride, const VxpePalette2D* palette,
                                   uint8_t transparent, int x, int y,
                                   const VxpeBlendOp* op,
                                   const VxpeDitherPattern* pattern) {
    blend_rect_pal_impl(fb, fb_w, fb_h, index, src_w, src_h, stride, palette,
                        transparent, x, y, op, pattern);
}

} /* extern "C" */
