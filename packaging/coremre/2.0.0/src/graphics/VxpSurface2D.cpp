#include "graphics/VxpSurface2D.h"

#include <stddef.h>
#include <string.h>

namespace {

inline int clamp_i(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline int min_i(int a, int b) { return a < b ? a : b; }
inline int max_i(int a, int b) { return a > b ? a : b; }
inline int abs_i(int v) { return v < 0 ? -v : v; }

/* Prefer 32-bit division on ARMv5TE; the 64-bit path is only needed when a
 * clipped endpoint or an extreme polygon coordinate overflows int32. */
inline int64_t div_i64(int64_t value, int64_t divisor) {
    if (value >= -2147483647LL - 1 && value <= 2147483647LL &&
        divisor >= -2147483647LL - 1 && divisor <= 2147483647LL) {
        return static_cast<int64_t>(
            static_cast<int32_t>(value) / static_cast<int32_t>(divisor));
    }
    return value / divisor;
}

/* Integer square root. Used by span fills so no float/libm is needed on ARM. */
inline uint32_t isqrt32(uint32_t value) {
    uint32_t result = 0;
    uint32_t bit = 1u << 30;
    while (bit > value) bit >>= 2;
    while (bit) {
        if (value >= result + bit) {
            value -= result + bit;
            result = (result >> 1) + bit;
        } else {
            result >>= 1;
        }
        bit >>= 2;
    }
    return result;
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
    const uint16_t multiplied =
        static_cast<uint16_t>((mr << 11) | (mg << 5) | mb);
    return alpha565(dst, multiplied, alpha);
}

inline uint16_t blend565(uint16_t dst, uint16_t src, uint8_t alpha, uint8_t mode) {
    switch (mode) {
        case VXPE_BLEND_ADD:
            return add565(dst, src, alpha);
        case VXPE_BLEND_MULTIPLY:
            return multiply565(dst, src, alpha);
        case VXPE_BLEND_ALPHA:
        case VXPE_BLEND_COPY:
        default:
            return alpha565(dst, src, alpha);
    }
}

inline int surface_stride(const VxpeSurface565* surface) {
    return surface->stride > 0 ? surface->stride : surface->width;
}

inline bool surface_valid(const VxpeSurface565* surface) {
    return surface != nullptr && surface->pixels != nullptr &&
           surface->width > 0 && surface->height > 0 &&
           surface_stride(surface) >= surface->width;
}

inline bool clip_empty(const VxpeClipRect& clip) {
    return clip.x1 <= clip.x0 || clip.y1 <= clip.y0;
}

inline bool clip_contains(const VxpeClipRect& clip, int x, int y) {
    return x >= clip.x0 && x < clip.x1 && y >= clip.y0 && y < clip.y1;
}

inline void put_pixel(VxpeSurface565* surface, int x, int y, uint16_t color) {
    if (!clip_contains(surface->clip, x, y) || surface->alpha == 0) return;

    uint16_t* pixel = surface->pixels +
                      static_cast<int64_t>(y) * surface_stride(surface) + x;
    if (surface->alpha == 255 && surface->blend == VXPE_BLEND_COPY) {
        *pixel = color;
    } else {
        *pixel = blend565(*pixel, color, surface->alpha, surface->blend);
    }
}

/* Cohen-Sutherland outcodes for a half-open clip window. */
inline int out_code(const VxpeClipRect& clip, int x, int y) {
    int code = 0;
    if (x < clip.x0) code |= 1;
    else if (x >= clip.x1) code |= 2;
    if (y < clip.y0) code |= 4;
    else if (y >= clip.y1) code |= 8;
    return code;
}

void circle_outline_impl(
    VxpeSurface565* surface, int cx, int cy, int radius, uint16_t color) {
    if (radius < 0 || radius > 32767) return;
    if (radius == 0) {
        put_pixel(surface, cx, cy, color);
        return;
    }

    int x = 0;
    int y = radius;
    int d = 3 - 2 * radius;
    while (x <= y) {
        put_pixel(surface, cx + x, cy + y, color);
        put_pixel(surface, cx + x, cy - y, color);
        if (x != 0) {
            put_pixel(surface, cx - x, cy + y, color);
            put_pixel(surface, cx - x, cy - y, color);
        }
        if (x != y) {
            put_pixel(surface, cx + y, cy + x, color);
            put_pixel(surface, cx - y, cy + x, color);
            if (x != 0) {
                put_pixel(surface, cx + y, cy - x, color);
                put_pixel(surface, cx - y, cy - x, color);
            }
        }
        if (d <= 0) {
            d += 4 * x + 6;
        } else {
            d += 4 * (x - y) + 10;
            --y;
        }
        ++x;
    }
}

void fill_circle_impl(
    VxpeSurface565* surface, int cx, int cy, int radius, uint16_t color) {
    if (radius < 0 || radius > 32767) return;
    if (radius == 0) {
        put_pixel(surface, cx, cy, color);
        return;
    }

    const uint32_t r2 = static_cast<uint32_t>(radius) * static_cast<uint32_t>(radius);
    for (int dy = -radius; dy <= radius; ++dy) {
        const uint32_t remain = r2 - static_cast<uint32_t>(dy * dy);
        const int dx = static_cast<int>(isqrt32(remain));
        vxpe2d_surface_hline(surface, cx - dx, cy + dy, dx * 2 + 1, color);
    }
}

/*
 * Row-span ellipse outline. The x extent is sampled per row, then adjacent
 * extents are connected with horizontal runs so steep caps do not leave gaps.
 * Unlike a naive per-row pixel plot this keeps the outline 8-connected and
 * never writes a pixel twice, which matters when the surface uses alpha.
 */
void ellipse_outline_impl(
    VxpeSurface565* surface, int cx, int cy, int rx, int ry, uint16_t color) {
    if (rx < 0 || ry < 0 || rx > 32767 || ry > 32767) return;
    if (rx == 0 && ry == 0) {
        put_pixel(surface, cx, cy, color);
        return;
    }
    if (rx == 0) {
        vxpe2d_surface_vline(surface, cx, cy - ry, ry * 2 + 1, color);
        return;
    }
    if (ry == 0) {
        vxpe2d_surface_hline(surface, cx - rx, cy, rx * 2 + 1, color);
        return;
    }

    const uint32_t ry2 = static_cast<uint32_t>(ry) * static_cast<uint32_t>(ry);
    const auto extent_at = [&](int dy) {
        const uint32_t remain = ry2 - static_cast<uint32_t>(dy * dy);
        return static_cast<int32_t>(rx) * static_cast<int32_t>(isqrt32(remain)) / ry;
    };

    for (int dy = -ry; dy <= ry; ++dy) {
        const int extent = extent_at(dy);

        /* Connect towards the nearest pole, not towards the previous loop
         * row. This keeps the top and bottom caps mirror-symmetric. */
        int outer_dy = dy < 0 ? dy - 1 : dy + 1;
        if (dy == 0) outer_dy = -1;
        int outer_extent = 0;
        if (outer_dy >= -ry && outer_dy <= ry) outer_extent = extent_at(outer_dy);

        if (extent > outer_extent) {
            const int span = extent - outer_extent;
            vxpe2d_surface_hline(surface, cx + outer_extent + 1, cy + dy, span, color);
            vxpe2d_surface_hline(surface, cx - extent, cy + dy, span, color);
        } else if (extent < outer_extent) {
            const int span = outer_extent - extent;
            if (extent > 0) {
                vxpe2d_surface_hline(surface, cx + extent, cy + dy, span, color);
                vxpe2d_surface_hline(surface, cx - outer_extent + 1, cy + dy, span, color);
            } else {
                if (span > 1) {
                    vxpe2d_surface_hline(surface, cx + 1, cy + dy, span - 1, color);
                    vxpe2d_surface_hline(surface, cx - outer_extent + 1, cy + dy, span - 1, color);
                }
                put_pixel(surface, cx, cy + dy, color);
            }
        } else {
            put_pixel(surface, cx + extent, cy + dy, color);
            if (extent != 0) put_pixel(surface, cx - extent, cy + dy, color);
        }
    }
}

void fill_ellipse_impl(
    VxpeSurface565* surface, int cx, int cy, int rx, int ry, uint16_t color) {
    if (rx < 0 || ry < 0 || rx > 32767 || ry > 32767) return;
    if (rx == 0 && ry == 0) {
        put_pixel(surface, cx, cy, color);
        return;
    }
    if (rx == 0) {
        vxpe2d_surface_vline(surface, cx, cy - ry, ry * 2 + 1, color);
        return;
    }
    if (ry == 0) {
        vxpe2d_surface_hline(surface, cx - rx, cy, rx * 2 + 1, color);
        return;
    }

    const uint32_t ry2 = static_cast<uint32_t>(ry) * static_cast<uint32_t>(ry);
    for (int dy = -ry; dy <= ry; ++dy) {
        const uint32_t remain = ry2 - static_cast<uint32_t>(dy * dy);
        const int extent = static_cast<int32_t>(rx) *
                           static_cast<int32_t>(isqrt32(remain)) / ry;
        vxpe2d_surface_hline(surface, cx - extent, cy + dy, extent * 2 + 1, color);
    }
}

void fill_round_rect_impl(
    VxpeSurface565* surface, int x, int y, int w, int h, int radius,
    uint16_t color) {
    if (!surface_valid(surface) || radius < 0 || w <= 0 || h <= 0) return;
    int r = radius;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r <= 0) {
        vxpe2d_surface_fill_rect(surface, x, y, w, h, color);
        return;
    }

    const uint32_t r2 = static_cast<uint32_t>(r) * static_cast<uint32_t>(r);
    for (int row = 0; row < h; ++row) {
        const int edge = row < h - 1 - row ? row : h - 1 - row;
        int inset = 0;
        if (edge < r) {
            const int dy = r - edge;
            const uint32_t remain = r2 - static_cast<uint32_t>(dy) * static_cast<uint32_t>(dy);
            inset = r - static_cast<int>(isqrt32(remain));
        }
        const int span = w - inset * 2;
        if (span <= 0) {
            put_pixel(surface, x + inset, y + row, color);
        } else {
            vxpe2d_surface_hline(surface, x + inset, y + row, span, color);
        }
    }
}

void round_rect_outline_impl(
    VxpeSurface565* surface, int x, int y, int w, int h, int radius,
    uint16_t color) {
    if (!surface_valid(surface) || radius < 0 || w <= 0 || h <= 0) return;
    int r = radius;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r <= 0) {
        vxpe2d_surface_rect(surface, x, y, w, h, color);
        return;
    }

    /* Straight edges, excluding the corner apex pixels owned by the arcs. */
    const int top_x0 = x + r + 1;
    const int top_x1 = x + w - r - 2;
    if (top_x1 >= top_x0) {
        vxpe2d_surface_hline(surface, top_x0, y, top_x1 - top_x0 + 1, color);
        vxpe2d_surface_hline(surface, top_x0, y + h - 1, top_x1 - top_x0 + 1, color);
    }

    const int side_y0 = y + r + 1;
    const int side_y1 = y + h - r - 2;
    if (side_y1 >= side_y0) {
        vxpe2d_surface_vline(surface, x, side_y0, side_y1 - side_y0 + 1, color);
        vxpe2d_surface_vline(surface, x + w - 1, side_y0, side_y1 - side_y0 + 1, color);
    }

    VxpeSurface565 corner = *surface;
    vxpe2d_surface_intersect_clip(&corner, x, y, r + 1, r + 1);
    circle_outline_impl(&corner, x + r, y + r, r, color);

    corner = *surface;
    vxpe2d_surface_intersect_clip(&corner, x + w - r - 1, y, r + 1, r + 1);
    circle_outline_impl(&corner, x + w - r - 1, y + r, r, color);

    corner = *surface;
    vxpe2d_surface_intersect_clip(&corner, x, y + h - r - 1, r + 1, r + 1);
    circle_outline_impl(&corner, x + r, y + h - r - 1, r, color);

    corner = *surface;
    vxpe2d_surface_intersect_clip(
        &corner, x + w - r - 1, y + h - r - 1, r + 1, r + 1);
    circle_outline_impl(&corner, x + w - r - 1, y + h - r - 1, r, color);
}

} // namespace

extern "C" {

void vxpe2d_surface_init(
    VxpeSurface565* surface, uint16_t* pixels, int width, int height, int stride) {
    if (surface == nullptr) return;
    memset(surface, 0, sizeof(*surface));
    if (pixels == nullptr || width <= 0 || height <= 0) return;

    surface->pixels = pixels;
    surface->width = width;
    surface->height = height;
    surface->stride = stride > 0 ? stride : width;
    if (surface->stride < width) surface->stride = width;
    surface->clip.x0 = 0;
    surface->clip.y0 = 0;
    surface->clip.x1 = width;
    surface->clip.y1 = height;
    surface->alpha = 255;
    surface->blend = VXPE_BLEND_COPY;
}

void vxpe2d_surface_set_clip(
    VxpeSurface565* surface, int x, int y, int w, int h) {
    if (!surface_valid(surface)) return;
    if (w <= 0 || h <= 0) {
        surface->clip.x0 = 0;
        surface->clip.y0 = 0;
        surface->clip.x1 = 0;
        surface->clip.y1 = 0;
        return;
    }

    const int x0 = clamp_i(x, 0, surface->width);
    const int y0 = clamp_i(y, 0, surface->height);
    const int64_t x_end = static_cast<int64_t>(x) + w;
    const int64_t y_end = static_cast<int64_t>(y) + h;
    const int x1 = x_end <= 0 ? 0
                    : x_end >= surface->width ? surface->width
                    : static_cast<int>(x_end);
    const int y1 = y_end <= 0 ? 0
                    : y_end >= surface->height ? surface->height
                    : static_cast<int>(y_end);
    surface->clip.x0 = x0;
    surface->clip.y0 = y0;
    surface->clip.x1 = x1 < x0 ? x0 : x1;
    surface->clip.y1 = y1 < y0 ? y0 : y1;
}

void vxpe2d_surface_intersect_clip(
    VxpeSurface565* surface, int x, int y, int w, int h) {
    if (!surface_valid(surface)) return;
    if (w <= 0 || h <= 0 || clip_empty(surface->clip)) {
        surface->clip.x0 = 0;
        surface->clip.y0 = 0;
        surface->clip.x1 = 0;
        surface->clip.y1 = 0;
        return;
    }

    const int x0 = clamp_i(x, 0, surface->width);
    const int y0 = clamp_i(y, 0, surface->height);
    const int64_t x_end = static_cast<int64_t>(x) + w;
    const int64_t y_end = static_cast<int64_t>(y) + h;
    const int x1 = x_end <= 0 ? 0
                    : x_end >= surface->width ? surface->width
                    : static_cast<int>(x_end);
    const int y1 = y_end <= 0 ? 0
                    : y_end >= surface->height ? surface->height
                    : static_cast<int>(y_end);

    surface->clip.x0 = max_i(surface->clip.x0, x0);
    surface->clip.y0 = max_i(surface->clip.y0, y0);
    surface->clip.x1 = min_i(surface->clip.x1, x1 < x0 ? x0 : x1);
    surface->clip.y1 = min_i(surface->clip.y1, y1 < y0 ? y0 : y1);
    if (clip_empty(surface->clip)) {
        surface->clip.x0 = 0;
        surface->clip.y0 = 0;
        surface->clip.x1 = 0;
        surface->clip.y1 = 0;
    }
}

void vxpe2d_surface_reset_clip(VxpeSurface565* surface) {
    if (!surface_valid(surface)) return;
    surface->clip.x0 = 0;
    surface->clip.y0 = 0;
    surface->clip.x1 = surface->width;
    surface->clip.y1 = surface->height;
}

void vxpe2d_surface_set_alpha(VxpeSurface565* surface, uint8_t alpha) {
    if (surface == nullptr) return;
    surface->alpha = alpha;
}

void vxpe2d_surface_set_blend(VxpeSurface565* surface, uint8_t blend_mode) {
    if (surface == nullptr) return;
    surface->blend = blend_mode <= static_cast<uint8_t>(VXPE_BLEND_MULTIPLY)
                         ? blend_mode
                         : static_cast<uint8_t>(VXPE_BLEND_ALPHA);
}

void vxpe2d_surface_pixel(
    VxpeSurface565* surface, int x, int y, uint16_t color) {
    if (!surface_valid(surface) || clip_empty(surface->clip)) return;
    put_pixel(surface, x, y, color);
}

void vxpe2d_surface_hline(
    VxpeSurface565* surface, int x, int y, int w, uint16_t color) {
    if (!surface_valid(surface) || w <= 0 || surface->alpha == 0) return;
    if (clip_empty(surface->clip) || y < surface->clip.y0 || y >= surface->clip.y1) {
        return;
    }

    const int x0 = clamp_i(x, surface->clip.x0, surface->clip.x1);
    const int64_t x_end = static_cast<int64_t>(x) + w;
    const int x1 = x_end <= surface->clip.x0 ? surface->clip.x0
                    : x_end >= surface->clip.x1 ? surface->clip.x1
                    : static_cast<int>(x_end);
    if (x1 <= x0) return;

    uint16_t* row = surface->pixels +
                    static_cast<int64_t>(y) * surface_stride(surface);
    if (surface->alpha == 255 && surface->blend == VXPE_BLEND_COPY) {
        for (int px = x0; px < x1; ++px) row[px] = color;
    } else {
        for (int px = x0; px < x1; ++px) {
            row[px] = blend565(row[px], color, surface->alpha, surface->blend);
        }
    }
}

void vxpe2d_surface_vline(
    VxpeSurface565* surface, int x, int y, int h, uint16_t color) {
    if (!surface_valid(surface) || h <= 0 || surface->alpha == 0) return;
    if (clip_empty(surface->clip) || x < surface->clip.x0 || x >= surface->clip.x1) {
        return;
    }

    const int y0 = clamp_i(y, surface->clip.y0, surface->clip.y1);
    const int64_t y_end = static_cast<int64_t>(y) + h;
    const int y1 = y_end <= surface->clip.y0 ? surface->clip.y0
                    : y_end >= surface->clip.y1 ? surface->clip.y1
                    : static_cast<int>(y_end);
    if (y1 <= y0) return;

    const int stride = surface_stride(surface);
    for (int py = y0; py < y1; ++py) {
        uint16_t* pixel = surface->pixels + static_cast<int64_t>(py) * stride + x;
        if (surface->alpha == 255 && surface->blend == VXPE_BLEND_COPY) {
            *pixel = color;
        } else {
            *pixel = blend565(*pixel, color, surface->alpha, surface->blend);
        }
    }
}

void vxpe2d_surface_line(
    VxpeSurface565* surface, int x0, int y0, int x1, int y1, uint16_t color) {
    if (!surface_valid(surface) || surface->alpha == 0 || clip_empty(surface->clip)) {
        return;
    }

    if (y0 == y1) {
        if (x0 > x1) { const int t = x0; x0 = x1; x1 = t; }
        vxpe2d_surface_hline(surface, x0, y0, x1 - x0 + 1, color);
        return;
    }
    if (x0 == x1) {
        if (y0 > y1) { const int t = y0; y0 = y1; y1 = t; }
        vxpe2d_surface_vline(surface, x0, y0, y1 - y0 + 1, color);
        return;
    }

    const VxpeClipRect clip = surface->clip;
    int64_t ax = x0, ay = y0, bx = x1, by = y1;
    bool accepted = false;
    for (int guard = 0; guard < 16; ++guard) {
        const int c0 = out_code(clip, static_cast<int>(ax), static_cast<int>(ay));
        const int c1 = out_code(clip, static_cast<int>(bx), static_cast<int>(by));
        if ((c0 | c1) == 0) { accepted = true; break; }
        if ((c0 & c1) != 0) return;

        const int code = c0 != 0 ? c0 : c1;
        int64_t nx = ax;
        int64_t ny = ay;
        if (code & 4) {
            ny = clip.y0;
            nx = ax + div_i64((bx - ax) * (clip.y0 - ay), by - ay);
        } else if (code & 8) {
            ny = clip.y1 - 1;
            nx = ax + div_i64((bx - ax) * (clip.y1 - 1 - ay), by - ay);
        } else if (code & 2) {
            nx = clip.x1 - 1;
            ny = ay + div_i64((by - ay) * (clip.x1 - 1 - ax), bx - ax);
        } else if (code & 1) {
            nx = clip.x0;
            ny = ay + div_i64((by - ay) * (clip.x0 - ax), bx - ax);
        }

        if (code == c0) { ax = nx; ay = ny; }
        else { bx = nx; by = ny; }
    }
    if (!accepted) return;

    int ix0 = clamp_i(static_cast<int>(ax), clip.x0, clip.x1 - 1);
    int iy0 = clamp_i(static_cast<int>(ay), clip.y0, clip.y1 - 1);
    const int ix1 = clamp_i(static_cast<int>(bx), clip.x0, clip.x1 - 1);
    const int iy1 = clamp_i(static_cast<int>(by), clip.y0, clip.y1 - 1);

    int dx = abs_i(ix1 - ix0);
    const int sx = ix0 < ix1 ? 1 : -1;
    int dy = -abs_i(iy1 - iy0);
    const int sy = iy0 < iy1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        put_pixel(surface, ix0, iy0, color);
        if (ix0 == ix1 && iy0 == iy1) break;
        const int e2 = err * 2;
        if (e2 >= dy) { err += dy; ix0 += sx; }
        if (e2 <= dx) { err += dx; iy0 += sy; }
    }
}

void vxpe2d_surface_rect(
    VxpeSurface565* surface, int x, int y, int w, int h, uint16_t color) {
    if (w <= 0 || h <= 0) return;

    vxpe2d_surface_hline(surface, x, y, w, color);
    if (h > 1) vxpe2d_surface_hline(surface, x, y + h - 1, w, color);
    if (h > 2) {
        vxpe2d_surface_vline(surface, x, y + 1, h - 2, color);
        if (w > 1) vxpe2d_surface_vline(surface, x + w - 1, y + 1, h - 2, color);
    }
}

void vxpe2d_surface_fill_rect(
    VxpeSurface565* surface, int x, int y, int w, int h, uint16_t color) {
    if (w <= 0 || h <= 0) return;
    for (int row = 0; row < h; ++row) {
        vxpe2d_surface_hline(surface, x, y + row, w, color);
    }
}

void vxpe2d_surface_round_rect(
    VxpeSurface565* surface, int x, int y, int w, int h, int radius,
    uint16_t color) {
    round_rect_outline_impl(surface, x, y, w, h, radius, color);
}

void vxpe2d_surface_fill_round_rect(
    VxpeSurface565* surface, int x, int y, int w, int h, int radius,
    uint16_t color) {
    fill_round_rect_impl(surface, x, y, w, h, radius, color);
}

void vxpe2d_surface_circle(
    VxpeSurface565* surface, int cx, int cy, int radius, uint16_t color) {
    if (!surface_valid(surface) || surface->alpha == 0) return;
    circle_outline_impl(surface, cx, cy, radius, color);
}

void vxpe2d_surface_fill_circle(
    VxpeSurface565* surface, int cx, int cy, int radius, uint16_t color) {
    if (!surface_valid(surface) || surface->alpha == 0) return;
    fill_circle_impl(surface, cx, cy, radius, color);
}

void vxpe2d_surface_ellipse(
    VxpeSurface565* surface, int cx, int cy, int rx, int ry, uint16_t color) {
    if (!surface_valid(surface) || surface->alpha == 0) return;
    ellipse_outline_impl(surface, cx, cy, rx, ry, color);
}

void vxpe2d_surface_fill_ellipse(
    VxpeSurface565* surface, int cx, int cy, int rx, int ry, uint16_t color) {
    if (!surface_valid(surface) || surface->alpha == 0) return;
    fill_ellipse_impl(surface, cx, cy, rx, ry, color);
}

void vxpe2d_surface_triangle(
    VxpeSurface565* surface, int x0, int y0, int x1, int y1, int x2, int y2,
    uint16_t color) {
    vxpe2d_surface_line(surface, x0, y0, x1, y1, color);
    vxpe2d_surface_line(surface, x1, y1, x2, y2, color);
    vxpe2d_surface_line(surface, x2, y2, x0, y0, color);
}

void vxpe2d_surface_fill_triangle(
    VxpeSurface565* surface, int x0, int y0, int x1, int y1, int x2, int y2,
    uint16_t color) {
    const int16_t vertices[6] = {
        static_cast<int16_t>(x0), static_cast<int16_t>(y0),
        static_cast<int16_t>(x1), static_cast<int16_t>(y1),
        static_cast<int16_t>(x2), static_cast<int16_t>(y2)};
    vxpe2d_surface_fill_polygon(surface, vertices, 3, color);
}

void vxpe2d_surface_polygon(
    VxpeSurface565* surface, const int16_t* vertices, int count,
    uint16_t color) {
    if (!surface_valid(surface) || vertices == nullptr || count < 2) return;

    if (count == 2) {
        vxpe2d_surface_line(
            surface, vertices[0], vertices[1], vertices[2], vertices[3], color);
        return;
    }

    for (int i = 0; i + 1 < count; ++i) {
        vxpe2d_surface_line(
            surface, vertices[i * 2], vertices[i * 2 + 1],
            vertices[i * 2 + 2], vertices[i * 2 + 3], color);
    }
    vxpe2d_surface_line(
        surface, vertices[0], vertices[1],
        vertices[(count - 1) * 2], vertices[(count - 1) * 2 + 1], color);
}

void vxpe2d_surface_fill_polygon(
    VxpeSurface565* surface, const int16_t* vertices, int count,
    uint16_t color) {
    if (!surface_valid(surface) || vertices == nullptr || count < 3 ||
        count > VXPE2D_POLYGON_MAX_VERTICES || surface->alpha == 0 ||
        clip_empty(surface->clip)) {
        return;
    }

    int min_y = vertices[1];
    int max_y = vertices[1];
    int min_x = vertices[0];
    int max_x = vertices[0];
    for (int i = 1; i < count; ++i) {
        const int vx = vertices[i * 2];
        const int vy = vertices[i * 2 + 1];
        min_x = min_i(min_x, vx);
        max_x = max_i(max_x, vx);
        min_y = min_i(min_y, vy);
        max_y = max_i(max_y, vy);
    }

    if (min_y == max_y) {
        vxpe2d_surface_hline(surface, min_x, min_y, max_x - min_x + 1, color);
        return;
    }

    const int y0 = max_i(min_y, surface->clip.y0);
    const int y1 = min_i(max_y, surface->clip.y1 - 1);
    if (y1 < y0) return;

    int nodes[VXPE2D_POLYGON_MAX_VERTICES];
    for (int y = y0; y <= y1; ++y) {
        int node_count = 0;
        int previous = count - 1;
        for (int i = 0; i < count; ++i) {
            const int ax = vertices[i * 2];
            const int ay = vertices[i * 2 + 1];
            const int bx = vertices[previous * 2];
            const int by = vertices[previous * 2 + 1];
            if ((ay <= y && by > y) || (by <= y && ay > y)) {
                const int64_t numerator =
                    static_cast<int64_t>(y - ay) * (bx - ax);
                const int x = ax + static_cast<int>(div_i64(numerator, by - ay));
                if (node_count < VXPE2D_POLYGON_MAX_VERTICES) {
                    nodes[node_count++] = x;
                }
            }
            previous = i;
        }

        for (int i = 1; i < node_count; ++i) {
            const int key = nodes[i];
            int j = i - 1;
            while (j >= 0 && nodes[j] > key) {
                nodes[j + 1] = nodes[j];
                --j;
            }
            nodes[j + 1] = key;
        }

        for (int i = 0; i + 1 < node_count; i += 2) {
            int left = nodes[i];
            int right = nodes[i + 1];
            if (right < left) { const int t = left; left = right; right = t; }
            if (right >= left) {
                vxpe2d_surface_hline(surface, left, y, right - left + 1, color);
            }
        }
    }
}

} // extern "C"
