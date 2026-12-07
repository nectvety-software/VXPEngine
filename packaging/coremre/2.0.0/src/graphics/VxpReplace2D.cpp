#include "graphics/VxpReplace2D.h"

#include <string.h>

/*
 * Channel widening follows VxpColorGrade.cpp:20-25, which is what
 * VxpToneMap2D.cpp:11-16 reuses for the same reason: a tolerance band measured on
 * a different 565 <-> 8-bit mapping would accept a different set of colours than
 * the gradient map and the colour grade applied to the same frame disagree about.
 * These are the only two divides in the module, and both run at init.
 */
static inline int widen5(int code) {
    return (code * 255 + 15) / 31;
}

static inline int widen6(int code) {
    return (code * 255 + 31) / 63;
}

namespace {

/* The half-open range test the struct documents: a code below lo wraps to a value
 * far above any n, so one subtraction and one unsigned compare decide a channel. */
inline uint32_t channel_delta(int code, int lo) {
    return (uint32_t)(code - lo);
}

inline int accepts(const VxpeReplaceColor565* fx, uint16_t color) {
    return channel_delta((color >> 11) & 31u, fx->lo_r) < fx->n_r
        && channel_delta((color >> 5) & 63u, fx->lo_g) < fx->n_g
        && channel_delta(color & 31u, fx->lo_b) < fx->n_b;
}

/* The accepted run of one channel: every code whose widened value sits within
 * `tol` of the target's. Scanned rather than solved, because the band's edges fall
 * between codes and the widening is a floor - the 32 (or 64) candidates are fewer
 * instructions than the reasoning needed to skip them, and this runs once a stroke.
 *
 * Widening is non-decreasing in the code, so the accepted codes are contiguous and
 * first..last is the whole set. The regression test re-derives the set code by
 * code rather than trusting that. */
void scan_range(uint8_t* lo, uint8_t* n, int target_code, int max_code, int tol,
                int six_bit) {
    const int tv = six_bit ? widen6(target_code) : widen5(target_code);
    int first = -1;
    int last = -1;
    for (int code = 0; code <= max_code; ++code) {
        const int v = six_bit ? widen6(code) : widen5(code);
        const int d = v > tv ? v - tv : tv - v;
        if (d <= tol) {
            if (first < 0) {
                first = code;
            }
            last = code;
        }
    }
    if (first < 0) {
        /* Unreachable for a tolerance of 0..255 - the target code is always inside
         * its own band - but a half-open range with n 0 is the honest answer, and
         * it is the encoding that means "matches nothing". */
        *lo = 0;
        *n = 0;
        return;
    }
    *lo = (uint8_t)first;
    *n = (uint8_t)(last - first + 1);
}

/* Same clip the tone operations use: no wrap, nothing drawn when the window
 * misses the plane, and the additions widened so an offscreen negative origin
 * cannot overflow into a positive bound and recolour the far side. */
inline int replace_window(int width, int height, int x, int y, int w, int h,
                          int* x0, int* y0, int* x1, int* y1) {
    if (w <= 0 || h <= 0 || width <= 0 || height <= 0) {
        return 0;
    }
    const int64_t right = (int64_t)x + w;
    const int64_t bottom = (int64_t)y + h;
    if (right <= 0 || bottom <= 0 || x >= width || y >= height) {
        return 0;
    }
    *x0 = x < 0 ? 0 : x;
    *y0 = y < 0 ? 0 : y;
    *x1 = right > width ? width : (int)right;
    *y1 = bottom > height ? height : (int)bottom;
    return (*x0 < *x1 && *y0 < *y1) ? 1 : 0;
}

} // namespace

int vxpe_replace_color_init(VxpeReplaceColor565* fx, uint16_t target,
                            uint16_t replacement, int tolerance) {
    if (fx == nullptr || tolerance < 0 || tolerance > 255) {
        if (fx != nullptr) {
            memset(fx, 0, sizeof(*fx));
        }
        return 0;
    }
    fx->target = target;
    fx->replacement = replacement;
    fx->tolerance = (uint8_t)tolerance;
    fx->spare = 0;
    scan_range(&fx->lo_r, &fx->n_r, (target >> 11) & 31u, 31, tolerance, 0);
    scan_range(&fx->lo_g, &fx->n_g, (target >> 5) & 63u, 63, tolerance, 1);
    scan_range(&fx->lo_b, &fx->n_b, target & 31u, 31, tolerance, 0);
    return 1;
}

int vxpe_replace_color_match565(const VxpeReplaceColor565* fx, uint16_t color) {
    if (fx == nullptr) {
        return 0;
    }
    return accepts(fx, color) ? 1 : 0;
}

void vxpe2d_replace_color_rect(const uint16_t* src, uint16_t* dst, int width,
                               int height, int stride, int x, int y, int w,
                               int h, const VxpeReplaceColor565* fx) {
    if (src == nullptr || dst == nullptr || fx == nullptr || width <= 0 ||
        height <= 0) {
        return;
    }
    const int row_pixels = stride > 0 ? stride : width;
    if (row_pixels < width) {
        return;
    }
    int x0, y0, x1, y1;
    if (!replace_window(width, height, x, y, w, h, &x0, &y0, &x1, &y1)) {
        return;
    }
    for (int row = y0; row < y1; ++row) {
        const uint16_t* sline = src + (size_t)row * (size_t)row_pixels;
        uint16_t* dline = dst + (size_t)row * (size_t)row_pixels;
        for (int col = x0; col < x1; ++col) {
            const uint16_t color = sline[col];
            dline[col] = accepts(fx, color) ? fx->replacement : color;
        }
    }
}

int vxpe_pal_replace_color(VxpePalette2D* pal, const VxpeReplaceColor565* fx) {
    if (pal == nullptr || fx == nullptr) {
        return 0;
    }
    int n = (int)pal->count;
    if (n > VXPE_PALETTE_MAX) {
        n = VXPE_PALETTE_MAX;
    }
    int written = 0;
    for (int i = 0; i < n; ++i) {
        /* Each entry is read before it is written and no entry feeds another, so
         * one pass is the whole recolour - and an entry that already holds the
         * replacement still counts as written. */
        if (accepts(fx, pal->color[i])) {
            pal->color[i] = fx->replacement;
            ++written;
        }
    }
    return written;
}

void vxpe_pal_replace_index_rect(uint8_t* plane, int width, int height, int stride,
                                 int x, int y, int w, int h,
                                 const VxpePalette2D* pal,
                                 const VxpeReplaceColor565* fx,
                                 uint8_t transparent, uint8_t dst_index) {
    if (plane == nullptr || pal == nullptr || fx == nullptr || width <= 0 ||
        height <= 0) {
        return;
    }
    const int row_pixels = stride > 0 ? stride : width;
    if (row_pixels < width) {
        return;
    }
    int count = (int)pal->count;
    if (count > VXPE_PALETTE_MAX) {
        count = VXPE_PALETTE_MAX;
    }
    if (dst_index >= (uint8_t)count || dst_index == transparent) {
        /* Either end of this makes the recolour an eraser: an index the palette
         * cannot resolve draws nothing, and the transparent slot is a hole rather
         * than a colour. Refusing is the same stricter-than-the-blit rule that
         * makes a stale index empty. */
        return;
    }
    int x0, y0, x1, y1;
    if (!replace_window(width, height, x, y, w, h, &x0, &y0, &x1, &y1)) {
        return;
    }
    for (int row = y0; row < y1; ++row) {
        uint8_t* line = plane + (size_t)row * (size_t)row_pixels;
        for (int col = x0; col < x1; ++col) {
            const uint8_t idx = line[col];
            if (idx == transparent || idx >= (uint8_t)count) {
                continue;
            }
            if (accepts(fx, pal->color[idx])) {
                line[col] = dst_index;
            }
        }
    }
}
