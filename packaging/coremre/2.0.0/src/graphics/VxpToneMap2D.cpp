#include "graphics/VxpToneMap2D.h"

#include <string.h>

/*
 * Channel widening and narrowing follow VxpColorGrade.cpp:20-25 exactly, because
 * a posterise LUT built on a different 565 <-> 8-bit mapping would disagree with
 * the colour grade applied to the same frame. Both are round-to-nearest on the
 * way up and truncate on the way back down.
 */
static inline int widen5(int code) {
    return (code * 255 + 15) / 31;
}

static inline int widen6(int code) {
    return (code * 255 + 31) / 63;
}

uint8_t vxpe_luma709_565(uint16_t color565) {
    const int r = widen5((color565 >> 11) & 31u);
    const int g = widen6((color565 >> 5) & 63u);
    const int b = widen5(color565 & 31u);
    /* 55*255 + 183*255 + 18*255 = 65280, so the weighted sum plus the rounding
     * half is 65408 and the whole expression still fits 16 bits. The +128 is not
     * decoration: truncating instead lands mid-tones a code below the float
     * luma (measured on all 65536 colours: max error 2 truncated, 1 rounded),
     * and a luma that is systematically dark shifts every gradient-map bin. */
    return (uint8_t)((55 * r + 183 * g + 18 * b + 128) >> 8);
}

uint8_t vxpe_gradient_map_index(uint8_t luma, uint8_t count) {
    if (count == 0u) {
        return 0u;
    }
    /* floor((luma/255) * count), which is the texel a filter_nearest sampler
     * picks for that coordinate. The top edge is where repeat_disable shows:
     * luma 255 gives count, one past the ramp, and clamping to the last entry is
     * what the editor's sampler does rather than wrapping to the first. */
    int index = (int)luma * (int)count / 255;
    if (index > (int)count - 1) {
        index = (int)count - 1;
    }
    return (uint8_t)index;
}

/* Shared clip for both rectangle operations: no wrap, nothing drawn when the
 * window misses the surface, and the additions widened so an offscreen negative
 * origin cannot overflow into a positive bound. */
static inline int tone_window(int fb_w, int fb_h, int x, int y, int w, int h,
                              int* x0, int* y0, int* x1, int* y1) {
    if (w <= 0 || h <= 0 || fb_w <= 0 || fb_h <= 0) {
        return 0;
    }
    const int64_t right = (int64_t)x + w;
    const int64_t bottom = (int64_t)y + h;
    if (right <= 0 || bottom <= 0 || x >= fb_w || y >= fb_h) {
        return 0;
    }
    *x0 = x < 0 ? 0 : x;
    *y0 = y < 0 ? 0 : y;
    *x1 = right > fb_w ? fb_w : (int)right;
    *y1 = bottom > fb_h ? fb_h : (int)bottom;
    return (*x0 < *x1 && *y0 < *y1) ? 1 : 0;
}

void vxpe2d_gradient_map_rect(uint16_t* fb, int fb_w, int fb_h,
                              int x, int y, int w, int h,
                              const VxpeGradientMap2D* map) {
    if (fb == nullptr || map == nullptr || map->ramp == nullptr ||
        map->count == 0u) {
        return;
    }
    int x0, y0, x1, y1;
    if (!tone_window(fb_w, fb_h, x, y, w, h, &x0, &y0, &x1, &y1)) {
        return;
    }
    for (int row = y0; row < y1; ++row) {
        uint16_t* line = fb + (size_t)row * (size_t)fb_w;
        for (int col = x0; col < x1; ++col) {
            line[col] = map->ramp[vxpe_gradient_map_index(
                vxpe_luma709_565(line[col]), map->count)];
        }
    }
}

int vxpe_pal_gradient_map_palette(VxpePalette2D* out, const VxpePalette2D* src,
                                  const VxpeGradientMap2D* map) {
    if (out == nullptr || src == nullptr || map == nullptr ||
        map->ramp == nullptr || map->count == 0u || src->count == 0u) {
        return 0;
    }
    int n = src->count;
    if (n > VXPE_PALETTE_MAX) {
        n = VXPE_PALETTE_MAX;
    }
    /* Each entry is read before it is written and no entry feeds another, so
     * out == src remaps in place correctly - the form a runtime palette swap
     * wants, since the index plane stays untouched either way. */
    for (int i = 0; i < n; ++i) {
        const uint8_t luma = vxpe_luma709_565(src->color[i]);
        out->color[i] = map->ramp[vxpe_gradient_map_index(luma, map->count)];
    }
    out->count = (uint8_t)n;
    return n;
}

int vxpe_gradient_ramp_from_keys(uint16_t* out, int n, const uint16_t* keys,
                                 int key_count) {
    if (out == nullptr || keys == nullptr || n <= 0 || key_count <= 0) {
        return 0;
    }
    /* The ramp a VxpeGradientMap2D can carry is indexed by a uint8_t count, so a
     * longer one is not a longer gradient but a caller error: the last entries
     * would be unreachable and the map would silently stop early. */
    if (n > 255 || key_count > 255) {
        return 0;
    }
    if (n == 1 || key_count == 1) {
        for (int i = 0; i < n; ++i) {
            out[i] = keys[0];
        }
        return n;
    }
    const int steps = n - 1;
    for (int i = 0; i < n; ++i) {
        const int pos = i * (key_count - 1);
        const int segment = pos / steps;
        const int rem = pos % steps;
        const uint16_t a = keys[segment];
        const uint16_t b = keys[segment + 1 < key_count ? segment + 1
                                                        : key_count - 1];
        const int r = (widen5((a >> 11) & 31u) * (steps - rem) +
                       widen5((b >> 11) & 31u) * rem + (steps >> 1)) / steps;
        const int g = (widen6((a >> 5) & 63u) * (steps - rem) +
                       widen6((b >> 5) & 63u) * rem + (steps >> 1)) / steps;
        const int bl = (widen5(a & 31u) * (steps - rem) +
                        widen5(b & 31u) * rem + (steps >> 1)) / steps;
        out[i] = vxpe2d_rgb565((uint8_t)r, (uint8_t)g, (uint8_t)bl);
    }
    return n;
}

int vxpe_pal_gradient_map_init(VxpePalGradientMap* fx, const VxpePalette2D* src,
                               const VxpePalette2D* dst, uint16_t base565,
                               const VxpeRamp2D* ramp_cfg, int ramp_count,
                               int transparent) {
    if (fx == nullptr) {
        return 0;
    }
    /* Identity first, always, including on the rejection paths below: the plane
     * loop indexes this table with whatever byte it finds, so an entry that was
     * never resolved still has to answer. */
    for (int i = 0; i < 256; ++i) {
        fx->index_of[i] = (uint8_t)i;
    }
    memset(fx->ramp, 0, sizeof(fx->ramp));
    fx->src_count = 0;
    fx->ramp_count = 0;
    fx->dst_count = 0;
    fx->transparent = VXPE_PAL_GRADIENT_NO_TRANSPARENT;
    if (src == nullptr || dst == nullptr || ramp_cfg == nullptr ||
        src->count == 0u || dst->count == 0u || ramp_count <= 0) {
        return 0;
    }
    int n = ramp_count > VXPE_PALETTE_MAX ? VXPE_PALETTE_MAX : ramp_count;
    if (vxpe_pal_ramp(fx->ramp, n, base565, ramp_cfg) <= 0) {
        return 0;
    }
    int sn = src->count > VXPE_PALETTE_MAX ? VXPE_PALETTE_MAX : src->count;
    int dn = dst->count > VXPE_PALETTE_MAX ? VXPE_PALETTE_MAX : dst->count;
    for (int i = 0; i < sn; ++i) {
        const uint8_t luma = vxpe_luma709_565(src->color[i]);
        /* Sampled by position, so fx->ramp[0] is the dark end whether or not
         * val_start < val_end - the same reading GradientMap.gdshaderinc:14 makes
         * of its sampler, and what turns an inverted ramp into a duotone negative
         * instead of a no-op. */
        const uint16_t want =
            fx->ramp[vxpe_gradient_map_index(luma, (uint8_t)n)];
        fx->index_of[i] = vxpe_pal_index(dst, want);
    }
    if (transparent >= 0 && transparent < VXPE_PALETTE_MAX) {
        /* Pinned after resolution: a hole has no colour, so no luma, so there is
         * nothing to sample. Mapping it would repurpose a byte the blitter
         * already skips into a colour the destination palette has. */
        fx->index_of[transparent] = (uint8_t)transparent;
        fx->transparent = (uint8_t)transparent;
    }
    fx->src_count = (uint8_t)sn;
    fx->ramp_count = (uint8_t)n;
    fx->dst_count = (uint8_t)dn;
    return 1;
}

uint8_t vxpe_pal_gradient_map_index(const VxpePalGradientMap* fx, uint8_t index) {
    return fx == nullptr ? index : fx->index_of[index];
}

void vxpe_pal_gradient_map_rect(const uint8_t* src, uint8_t* dst, int width,
                                int height, int stride, int x, int y, int w,
                                int h, const VxpePalGradientMap* fx) {
    if (src == nullptr || dst == nullptr || fx == nullptr || width <= 0 ||
        height <= 0) {
        return;
    }
    const int row_bytes = stride > 0 ? stride : width;
    if (row_bytes < width) {
        /* A stride narrower than the plane would make the last columns of every
         * row alias onto the first columns of the next one. That is a caller bug,
         * and drawing it would corrupt the sprite rather than the call. */
        return;
    }
    int x0, y0, x1, y1;
    if (!tone_window(width, height, x, y, w, h, &x0, &y0, &x1, &y1)) {
        return;
    }
    for (int row = y0; row < y1; ++row) {
        const uint8_t* sline = src + (size_t)row * (size_t)row_bytes;
        uint8_t* dline = dst + (size_t)row * (size_t)row_bytes;
        for (int col = x0; col < x1; ++col) {
            dline[col] = fx->index_of[sline[col]];
        }
    }
}

/*
 * One row of Posterize.gdshaderinc:21-27 for one channel value.
 *
 * The shader computes round(v * colors + d) / colors with v = code/255 and
 * d = +/- dither_intensity, where dither_intensity is in [0, 0.5]. Scaling the
 * rounding argument by 255 * 512 = 130560 turns the round into one floor
 * division on integers:
 *
 *   num = code * colors * 512 +/- dither_q8 * 255 + 65280
 *   level = num / 130560
 *
 * dither_q8 is 2 * dither_intensity in Q8, so dither_q8/512 is the uniform. The
 * half-integer bias 65280 is floor(x + 0.5), i.e. round-half-up, while GLSL
 * round() is round-half-away-from-zero. The two disagree only on exactly -0.5,
 * which happens at code 0 with the maximum minus offset (65280 - 65280 = 0), and
 * there both paths end on channel 0: the shader's -1/colors clamps to zero on the
 * float-to-byte store, this one is zero already.
 *
 * level is then clamped to [0, colors]. The shader's own top case is v = 1.0 with
 * the plus offset, which rounds colors + 0.5 up to colors + 1 and divides past
 * white; clamping the level instead of the byte lands on the same 255 the store
 * would have produced, so the clamp is a port of the store, not a change.
 */
static inline int posterize_code(int code8, int colors, int dither_q8,
                                 int plus, int narrow_shift) {
    int num = code8 * colors * 512 + 65280;
    const int offset = dither_q8 * 255;
    num += plus ? offset : -offset;
    int level = num / 130560;
    if (level < 0) {
        level = 0;
    } else if (level > colors) {
        level = colors;
    }
    /* round(level * 255 / colors) without a floating divide: the +colors/2 is
     * folded into the numerator so one integer division does the rounding. */
    const int byte = (level * 510 + colors) / (2 * colors);
    return byte >> narrow_shift;
}

int vxpe_posterize_init(VxpePosterize2D* fx, int colors, int dither_q8) {
    if (fx == nullptr) {
        return 0;
    }
    if (colors < 1 || colors > 255 || dither_q8 < 0 || dither_q8 > 256) {
        /* Zeroing is not optional: a caller that ignores the return value would
         * otherwise index uninitialised LUTs into random colours. colors 0 makes
         * every operation below a defined pass-through instead. */
        memset(fx, 0, sizeof(*fx));
        return 0;
    }
    fx->colors = (uint8_t)colors;
    fx->dither_q8 = (uint16_t)dither_q8;
    /* r and b come out byte-identical - measured over all 65535 settings this
     * accepts, they differ nowhere - because both 5-bit fields resolve from the
     * same widen5(code). The two tables are kept apart so the draw loop reads a
     * field per channel instead of remembering which two share a law. */
    for (int i = 0; i < 32; ++i) {
        const int code = widen5(i);
        fx->r[0][i] = (uint8_t)posterize_code(code, colors, dither_q8, 0, 3);
        fx->r[1][i] = (uint8_t)posterize_code(code, colors, dither_q8, 1, 3);
        fx->b[0][i] = (uint8_t)posterize_code(code, colors, dither_q8, 0, 3);
        fx->b[1][i] = (uint8_t)posterize_code(code, colors, dither_q8, 1, 3);
    }
    for (int i = 0; i < 64; ++i) {
        const int code = widen6(i);
        fx->g[0][i] = (uint8_t)posterize_code(code, colors, dither_q8, 0, 2);
        fx->g[1][i] = (uint8_t)posterize_code(code, colors, dither_q8, 1, 2);
    }
    return 1;
}

uint16_t vxpe_posterize_color(const VxpePosterize2D* fx, uint16_t color,
                              int parity) {
    if (fx == nullptr || fx->colors == 0u) {
        return color;
    }
    const int p = parity & 1;
    /* Three table reads and the three field shifts VxpeColorGrade565 avoided by
     * pre-shifting its LUTs. Here the bytes buy the second parity half its place
     * in 256 bytes instead of 512. */
    return (uint16_t)((fx->r[p][(color >> 11) & 31u] << 11) |
                      (fx->g[p][(color >> 5) & 63u] << 5) |
                      fx->b[p][color & 31u]);
}

void vxpe_posterize_rect(uint16_t* fb, int fb_w, int fb_h,
                         int x, int y, int w, int h,
                         const VxpePosterize2D* fx) {
    if (fb == nullptr || fx == nullptr || fx->colors == 0u) {
        return;
    }
    int x0, y0, x1, y1;
    if (!tone_window(fb_w, fb_h, x, y, w, h, &x0, &y0, &x1, &y1)) {
        return;
    }
    for (int row = y0; row < y1; ++row) {
        uint16_t* line = fb + (size_t)row * (size_t)fb_w;
        /* Screen-anchored phase: (col + row) & 1 in framebuffer coordinates, so
         * a posterised sprite lands on the same 2x2 lattice as a posterised
         * background drawn under it, the way the dither lattice is shared. */
        for (int col = x0; col < x1; ++col) {
            line[col] = vxpe_posterize_color(fx, line[col], col + row);
        }
    }
}
