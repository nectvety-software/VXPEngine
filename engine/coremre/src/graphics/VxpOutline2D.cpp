#include "graphics/VxpOutline2D.h"

#include <string.h>

#include "graphics/VxpBlend2D.h"

/*
 * floor(sqrt(n)) for n >= 0, by the restoring digit-pair method: ARMv5TE has no
 * hardware divide and no float sqrt, and the circle brush needs this once per
 * kernel row at init - never per pixel.
 */
static int outline_isqrt(int value) {
    if (value <= 0) {
        return 0;
    }
    int bit = 1 << 30;
    while (bit > value) {
        bit >>= 2;
    }
    int result = 0;
    while (bit != 0) {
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

int vxpe_outline_kernel_init(VxpeOutlineKernel* k, int width, int brush) {
    if (k == nullptr) {
        return 0;
    }
    if (width < 0 || width > VXPE_OUTLINE_MAX_WIDTH ||
        (brush != VXPE_OUTLINE_DIAMOND && brush != VXPE_OUTLINE_CIRCLE &&
         brush != VXPE_OUTLINE_SQUARE)) {
        memset(k, 0, sizeof(*k));
        return 0;
    }
    /* The uniform's step is 1, so ceil(width) is width and every bound the
     * shader's ceil() would take is already an integer. */
    k->width = (uint8_t)width;
    k->brush = (uint8_t)brush;
    k->radius = (int8_t)width;
    k->rows = (uint8_t)(2 * width + 1);
    for (int i = -width; i <= width; ++i) {
        int half;
        if (brush == VXPE_OUTLINE_SQUARE) {
            half = width;
        } else if (brush == VXPE_OUTLINE_DIAMOND) {
            half = width - (i < 0 ? -i : i);
        } else {
            /* floor(sqrt(pow(width + 0.5, 2) - i * i)) without the float: the
             * argument is n + 0.25 with n = width*width + width - i*i, and for an
             * integer n the floor of sqrt(n + 0.25) is isqrt(n), because n <
             * (k+1)^2 leaves room for the quarter below it. n is never negative
             * either: the outer loop stops at i = width, and width*width + width
             * - width*width = width. */
            half = outline_isqrt(width * width + width - i * i);
        }
        k->half[i + width] = (int8_t)half;
    }
    return 1;
}

/*
 * Request rectangle, intersected with the caller's clip (empty clip = whole
 * framebuffer) and then with the surface. int64 throughout so an offscreen
 * negative origin plus a wide inflate cannot overflow into a positive bound and
 * draw somewhere it was not asked to.
 */
static int fx_window(int fb_w, int fb_h, int x, int y, int w, int h,
                     int clip_x, int clip_y, int clip_w, int clip_h,
                     int* x0, int* y0, int* x1, int* y1) {
    if (w <= 0 || h <= 0 || fb_w <= 0 || fb_h <= 0) {
        return 0;
    }
    int64_t left = x;
    int64_t top = y;
    int64_t right = (int64_t)x + w;
    int64_t bottom = (int64_t)y + h;
    if (clip_w > 0 && clip_h > 0) {
        if ((int64_t)clip_x > left) {
            left = clip_x;
        }
        if ((int64_t)clip_y > top) {
            top = clip_y;
        }
        if ((int64_t)clip_x + clip_w < right) {
            right = (int64_t)clip_x + clip_w;
        }
        if ((int64_t)clip_y + clip_h < bottom) {
            bottom = (int64_t)clip_y + clip_h;
        }
    }
    if (left < 0) {
        left = 0;
    }
    if (top < 0) {
        top = 0;
    }
    if (right > fb_w) {
        right = fb_w;
    }
    if (bottom > fb_h) {
        bottom = fb_h;
    }
    if (left >= right || top >= bottom) {
        return 0;
    }
    *x0 = (int)left;
    *y0 = (int)top;
    *x1 = (int)right;
    *y1 = (int)bottom;
    return 1;
}

/*
 * Coverage, one per sprite form. The 565 test is VxpRender2D.cpp:52-56's
 * mask_visible and the indexed one is VxpPalette2D.cpp:356-364's, including the
 * mask bit indexed by the sprite's width rather than its stride. An outline that
 * disagreed with the blit about what counts as empty would grow a ring around a
 * hole it cannot see.
 *
 * The indexed form adds one rule the blitter lacks: an index at or above
 * palette->count is empty, because that is not a colour that can be drawn - it is
 * a read past the 32-entry table. VxpBlend2D.cpp:334 makes the same test; the
 * blit here has to, or a stale byte in an otherwise legal plane grows a ring
 * around nothing.
 */
static int cover565_at(const VxpeSprite565* s, int lx, int ly) {
    if (lx < 0 || ly < 0 || lx >= s->width || ly >= s->height) {
        return 0;
    }
    if (s->opaque || s->mask == nullptr) {
        return 1;
    }
    const uint32_t bit = (uint32_t)ly * s->width + (uint32_t)lx;
    return (s->mask[bit >> 3] & (uint8_t)(0x80u >> (bit & 7u))) != 0;
}

static uint16_t color565_at(const VxpeSprite565* s, int lx, int ly) {
    const uint16_t stride = s->stride ? s->stride : s->width;
    return s->pixels[(uint32_t)ly * stride + (uint32_t)lx];
}

static int cover_pal_at(const VxpeSpritePal* s, const VxpePalette2D* p,
                        int lx, int ly) {
    if (lx < 0 || ly < 0 || lx >= s->width || ly >= s->height) {
        return 0;
    }
    const uint16_t stride = s->stride ? s->stride : s->width;
    const uint8_t idx = s->index[(uint32_t)ly * stride + (uint32_t)lx];
    if (idx == s->transparent || idx >= p->count) {
        return 0;
    }
    if (s->mask != nullptr) {
        const uint32_t bit = (uint32_t)ly * s->width + (uint32_t)lx;
        if ((s->mask[bit >> 3] & (uint8_t)(0x80u >> (bit & 7u))) == 0) {
            return 0;
        }
    }
    return 1;
}

static uint16_t color_pal_at(const VxpeSpritePal* s, const VxpePalette2D* p,
                             int lx, int ly) {
    const uint16_t stride = s->stride ? s->stride : s->width;
    const uint8_t idx = s->index[(uint32_t)ly * stride + (uint32_t)lx];
    return p->color[idx];
}

/*
 * The neighbour test, read off OutlineInline.gdshaderinc:29 and :52.
 *
 *   contrary = OR over the kernel of (neighbour_empty == inside)
 *   paint    = (body == inside) && contrary
 *
 * With inside 0 that is "an empty pixel with at least one opaque neighbour", the
 * ring grown outside the shape; with inside 1 it is "a shape pixel with at least
 * one empty neighbour", the same ring eaten into it. Out of bounds reads as empty
 * either way, which is why an outside ring cannot wrap past the sprite's own edge
 * (an off-sprite neighbour never satisfies the inside-0 test) while an inside ring
 * does eat in along it (off-sprite satisfies the inside-1 test).
 *
 * The kernel is symmetric in i and j for all three brushes, so the destination
 * flip only has to be applied to the base position, not to the offsets.
 *
 * The body test is the shader's first operand and it gates the scan, not just the
 * write: a covered pixel in the inside-false mode can never paint, so it is also
 * the guard that keeps the caller from reading a colour at an out-of-bounds local
 * coordinate in the inside-true mode.
 */
static int outline_paints(const VxpeSprite565* sprite, int lx, int ly, int body,
                          int inside, const VxpeOutlineKernel* k) {
    if (body != inside) {
        return 0;
    }
    const int radius = k->radius;
    for (int r = 0; r < k->rows; ++r) {
        const int ny = ly + (r - radius);
        const int half = k->half[r];
        for (int j = -half; j <= half; ++j) {
            if (cover565_at(sprite, lx + j, ny) != inside) {
                return 1;
            }
        }
    }
    return 0;
}

static int outline_paints_pal(const VxpeSpritePal* sprite,
                              const VxpePalette2D* palette, int lx, int ly,
                              int body, int inside, const VxpeOutlineKernel* k) {
    if (body != inside) {
        return 0;
    }
    const int radius = k->radius;
    for (int r = 0; r < k->rows; ++r) {
        const int ny = ly + (r - radius);
        const int half = k->half[r];
        for (int j = -half; j <= half; ++j) {
            if (cover_pal_at(sprite, palette, lx + j, ny) != inside) {
                return 1;
            }
        }
    }
    return 0;
}

void vxpe2d_blit_outline565(uint16_t* fb, int fb_w, int fb_h,
                            const VxpeSprite565* sprite, const VxpeOutlineOp* op) {
    if (fb == nullptr || sprite == nullptr || op == nullptr ||
        sprite->pixels == nullptr || sprite->width == 0u ||
        sprite->height == 0u || fb_w <= 0 || fb_h <= 0) {
        return;
    }
    VxpeOutlineKernel k;
    if (!vxpe_outline_kernel_init(&k, op->width, op->brush)) {
        return;
    }
    const int inside = op->inside ? 1 : 0;
    /* An outside ring reaches width pixels past the sprite on every side; an
     * inside one is drawn on the sprite's own pixels, so the window does not
     * need the margin at all. */
    const int inflate = inside ? 0 : (int)k.width;
    const int sw = sprite->width;
    const int sh = sprite->height;

    int x0, y0, x1, y1;
    if (!fx_window(fb_w, fb_h, op->dst_x - inflate, op->dst_y - inflate,
                   sw + 2 * inflate, sh + 2 * inflate,
                   op->clip_x, op->clip_y, op->clip_w, op->clip_h,
                   &x0, &y0, &x1, &y1)) {
        return;
    }

    for (int py = y0; py < y1; ++py) {
        uint16_t* line = fb + (size_t)py * (size_t)fb_w;
        const int ly0 = py - op->dst_y;
        const int ly = op->flip_y ? (sh - 1 - ly0) : ly0;
        for (int px = x0; px < x1; ++px) {
            const int lx0 = px - op->dst_x;
            const int lx = op->flip_x ? (sw - 1 - lx0) : lx0;
            const int body = cover565_at(sprite, lx, ly);
            if (outline_paints(sprite, lx, ly, body, inside, &k)) {
                if (inside) {
                    /* mix(body_rgb, color.rgb, color.a), then the composite at the
                     * body's own alpha of 1 - a 1-bit-mask sprite is opaque where
                     * it is drawn, so the mixed colour lands outright. */
                    line[px] = vxpe_blend_cover565(color565_at(sprite, lx, ly),
                                                   op->color565, VXPE_BLEND_ALPHA,
                                                   op->alpha);
                } else {
                    line[px] = vxpe_blend_cover565(line[px], op->color565,
                                                   VXPE_BLEND_ALPHA, op->alpha);
                }
                continue;
            }
            if (body && !op->border_only) {
                line[px] = color565_at(sprite, lx, ly);
            }
        }
    }
}

void vxpe2d_blit_outline_pal(uint16_t* fb, int fb_w, int fb_h,
                             const VxpeSpritePal* sprite,
                             const VxpePalette2D* palette,
                             const VxpeOutlineOp* op) {
    if (fb == nullptr || sprite == nullptr || palette == nullptr ||
        op == nullptr || sprite->index == nullptr || sprite->width == 0u ||
        sprite->height == 0u || fb_w <= 0 || fb_h <= 0) {
        return;
    }
    VxpeOutlineKernel k;
    if (!vxpe_outline_kernel_init(&k, op->width, op->brush)) {
        return;
    }
    const int inside = op->inside ? 1 : 0;
    const int inflate = inside ? 0 : (int)k.width;
    const int sw = sprite->width;
    const int sh = sprite->height;

    int x0, y0, x1, y1;
    if (!fx_window(fb_w, fb_h, op->dst_x - inflate, op->dst_y - inflate,
                   sw + 2 * inflate, sh + 2 * inflate,
                   op->clip_x, op->clip_y, op->clip_w, op->clip_h,
                   &x0, &y0, &x1, &y1)) {
        return;
    }

    for (int py = y0; py < y1; ++py) {
        uint16_t* line = fb + (size_t)py * (size_t)fb_w;
        const int ly0 = py - op->dst_y;
        const int ly = op->flip_y ? (sh - 1 - ly0) : ly0;
        for (int px = x0; px < x1; ++px) {
            const int lx0 = px - op->dst_x;
            const int lx = op->flip_x ? (sw - 1 - lx0) : lx0;
            const int body = cover_pal_at(sprite, palette, lx, ly);
            if (outline_paints_pal(sprite, palette, lx, ly, body, inside, &k)) {
                if (inside) {
                    line[px] = vxpe_blend_cover565(
                        color_pal_at(sprite, palette, lx, ly), op->color565,
                        VXPE_BLEND_ALPHA, op->alpha);
                } else {
                    line[px] = vxpe_blend_cover565(line[px], op->color565,
                                                   VXPE_BLEND_ALPHA, op->alpha);
                }
                continue;
            }
            if (body && !op->border_only) {
                line[px] = color_pal_at(sprite, palette, lx, ly);
            }
        }
    }
}

void vxpe2d_blit_shadow565(uint16_t* fb, int fb_w, int fb_h,
                           const VxpeSprite565* sprite, const VxpeShadowOp* op) {
    if (fb == nullptr || sprite == nullptr || op == nullptr ||
        sprite->pixels == nullptr || sprite->width == 0u ||
        sprite->height == 0u || op->alpha == 0u || fb_w <= 0 || fb_h <= 0) {
        return;
    }
    const int sw = sprite->width;
    const int sh = sprite->height;
    int x0, y0, x1, y1;
    /* Only the shifted rectangle can hold a shadow pixel: anywhere else the
     * sample leaves the sprite and reads empty. That is the border term of
     * DropShadow.gdshaderinc:19-29 arriving by construction instead of by a
     * multiply. */
    if (!fx_window(fb_w, fb_h, op->dst_x + op->dx, op->dst_y + op->dy, sw, sh,
                   op->clip_x, op->clip_y, op->clip_w, op->clip_h,
                   &x0, &y0, &x1, &y1)) {
        return;
    }
    for (int py = y0; py < y1; ++py) {
        uint16_t* line = fb + (size_t)py * (size_t)fb_w;
        const int by0 = py - op->dst_y;
        const int sy0 = by0 - op->dy;
        const int bly = op->flip_y ? (sh - 1 - by0) : by0;
        const int Sly = op->flip_y ? (sh - 1 - sy0) : sy0;
        for (int px = x0; px < x1; ++px) {
            const int bx0 = px - op->dst_x;
            const int sx0 = bx0 - op->dx;
            const int blx = op->flip_x ? (sw - 1 - bx0) : bx0;
            const int Slx = op->flip_x ? (sw - 1 - sx0) : sx0;
            if (!cover565_at(sprite, Slx, Sly)) {
                continue;
            }
            if (cover565_at(sprite, blx, bly)) {
                continue; /* line 17: the shadow is erased under the body */
            }
            line[px] = vxpe_blend_cover565(line[px], op->color565,
                                           VXPE_BLEND_ALPHA, op->alpha);
        }
    }
}

void vxpe2d_blit_shadow_pal(uint16_t* fb, int fb_w, int fb_h,
                            const VxpeSpritePal* sprite,
                            const VxpePalette2D* palette, const VxpeShadowOp* op) {
    if (fb == nullptr || sprite == nullptr || palette == nullptr ||
        op == nullptr || sprite->index == nullptr || sprite->width == 0u ||
        sprite->height == 0u || op->alpha == 0u || fb_w <= 0 || fb_h <= 0) {
        return;
    }
    const int sw = sprite->width;
    const int sh = sprite->height;
    int x0, y0, x1, y1;
    if (!fx_window(fb_w, fb_h, op->dst_x + op->dx, op->dst_y + op->dy, sw, sh,
                   op->clip_x, op->clip_y, op->clip_w, op->clip_h,
                   &x0, &y0, &x1, &y1)) {
        return;
    }
    for (int py = y0; py < y1; ++py) {
        uint16_t* line = fb + (size_t)py * (size_t)fb_w;
        const int by0 = py - op->dst_y;
        const int sy0 = by0 - op->dy;
        const int bly = op->flip_y ? (sh - 1 - by0) : by0;
        const int Sly = op->flip_y ? (sh - 1 - sy0) : sy0;
        for (int px = x0; px < x1; ++px) {
            const int bx0 = px - op->dst_x;
            const int sx0 = bx0 - op->dx;
            const int blx = op->flip_x ? (sw - 1 - bx0) : bx0;
            const int Slx = op->flip_x ? (sw - 1 - sx0) : sx0;
            if (!cover_pal_at(sprite, palette, Slx, Sly)) {
                continue;
            }
            if (cover_pal_at(sprite, palette, blx, bly)) {
                continue;
            }
            line[px] = vxpe_blend_cover565(line[px], op->color565,
                                           VXPE_BLEND_ALPHA, op->alpha);
        }
    }
}
