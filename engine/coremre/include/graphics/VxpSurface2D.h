/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * VxpSurface2D: clipped RGB565 drawing surface with integer vector primitives.
 *
 * The surface/clip model and the span-based rasterizers are inspired by HAGL
 * (https://github.com/tuupola/hagl), adapted to VXPEngine's RGB565 framebuffer
 * and its alpha/ADD/MULTIPLY blend modes. The implementation is C-compatible,
 * allocation-free and integer-only so it can be used from generated C scenes as
 * well as C++ game code.
 *
 * Semantics:
 *   - The clip rectangle is half-open: [x, x + w) x [y, y + h).
 *   - Endpoints of lines, rectangle outlines and polygon edges are inclusive.
 *   - Filled primitives write each covered pixel exactly once. Drawing a shape
 *     with alpha therefore does not double-blend shared edges or scanline nodes.
 *   - Radii must be non-negative; r == 0 draws the centre pixel (circle/ellipse)
 *     or a plain rectangle. Negative sizes/radii are ignored.
 *   - Every primitive honours the surface alpha and blend mode. COPY with
 *     alpha == 255 uses a direct span write; lower alpha is a coverage blend,
 *     matching VxpeBlit565.
 */
#pragma once

#include <stdint.h>

#include "graphics/VxpRender2D.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Maximum supported polygon vertices. The fill scanline uses a fixed node
 * array of this size, so no heap allocation is required. */
#ifndef VXPE2D_POLYGON_MAX_VERTICES
#define VXPE2D_POLYGON_MAX_VERTICES 64
#endif

/* Half-open clip window in surface pixels. */
typedef struct VxpeClipRect {
    int32_t x0;
    int32_t y0;
    int32_t x1;
    int32_t y1;
} VxpeClipRect;

/*
 * A writable RGB565 surface. stride is measured in pixels and may be larger
 * than width (for a sub-rectangle of a larger framebuffer); 0 means width.
 * clip starts as the whole surface and may be replaced or intersected.
 */
typedef struct VxpeSurface565 {
    uint16_t* pixels;
    int32_t width;
    int32_t height;
    int32_t stride;
    VxpeClipRect clip;
    uint8_t alpha;
    uint8_t blend;
} VxpeSurface565;

/* Initialise a surface over pixels, with a full-surface clip and COPY/opaque
 * state. invalid arguments leave a zeroed, non-drawable surface. */
void vxpe2d_surface_init(
    VxpeSurface565* surface,
    uint16_t* pixels,
    int width,
    int height,
    int stride);

/* Replace the clip with x/y/w/h clamped to the surface. w/h <= 0 clears it. */
void vxpe2d_surface_set_clip(
    VxpeSurface565* surface,
    int x,
    int y,
    int w,
    int h);

/* Intersect the current clip with x/y/w/h. Copy the surface first to nest
 * clips cheaply without a clip stack. */
void vxpe2d_surface_intersect_clip(
    VxpeSurface565* surface,
    int x,
    int y,
    int w,
    int h);

/* Restore the clip to the whole surface. */
void vxpe2d_surface_reset_clip(VxpeSurface565* surface);

/* Per-surface coverage (0..255) and VxpeBlendMode. */
void vxpe2d_surface_set_alpha(VxpeSurface565* surface, uint8_t alpha);
void vxpe2d_surface_set_blend(VxpeSurface565* surface, uint8_t blend_mode);

/* Single pixel and fast horizontal/vertical spans. */
void vxpe2d_surface_pixel(
    VxpeSurface565* surface,
    int x,
    int y,
    uint16_t color);
void vxpe2d_surface_hline(
    VxpeSurface565* surface,
    int x,
    int y,
    int w,
    uint16_t color);
void vxpe2d_surface_vline(
    VxpeSurface565* surface,
    int x,
    int y,
    int h,
    uint16_t color);

/* Clipped Bresenham line (Cohen-Sutherland pre-clip). */
void vxpe2d_surface_line(
    VxpeSurface565* surface,
    int x0,
    int y0,
    int x1,
    int y1,
    uint16_t color);

/* Rectangle outline / fill in x/y/w/h form. */
void vxpe2d_surface_rect(
    VxpeSurface565* surface,
    int x,
    int y,
    int w,
    int h,
    uint16_t color);
void vxpe2d_surface_fill_rect(
    VxpeSurface565* surface,
    int x,
    int y,
    int w,
    int h,
    uint16_t color);

/* Rounded rectangle. radius is clamped to half of the shorter side. */
void vxpe2d_surface_round_rect(
    VxpeSurface565* surface,
    int x,
    int y,
    int w,
    int h,
    int radius,
    uint16_t color);
void vxpe2d_surface_fill_round_rect(
    VxpeSurface565* surface,
    int x,
    int y,
    int w,
    int h,
    int radius,
    uint16_t color);

/* Midpoint circle outline and row-span fill. r == 0 draws one pixel. */
void vxpe2d_surface_circle(
    VxpeSurface565* surface,
    int cx,
    int cy,
    int radius,
    uint16_t color);
void vxpe2d_surface_fill_circle(
    VxpeSurface565* surface,
    int cx,
    int cy,
    int radius,
    uint16_t color);

/* Axis-aligned ellipse. rx is the horizontal radius, ry the vertical one. */
void vxpe2d_surface_ellipse(
    VxpeSurface565* surface,
    int cx,
    int cy,
    int rx,
    int ry,
    uint16_t color);
void vxpe2d_surface_fill_ellipse(
    VxpeSurface565* surface,
    int cx,
    int cy,
    int rx,
    int ry,
    uint16_t color);

/* Triangle outline / fill. Filled triangles use the polygon scanline. */
void vxpe2d_surface_triangle(
    VxpeSurface565* surface,
    int x0,
    int y0,
    int x1,
    int y1,
    int x2,
    int y2,
    uint16_t color);
void vxpe2d_surface_fill_triangle(
    VxpeSurface565* surface,
    int x0,
    int y0,
    int x1,
    int y1,
    int x2,
    int y2,
    uint16_t color);

/*
 * Polygon in interleaved vertex form: {x0, y0, x1, y1, ...}. At most
 * VXPE2D_POLYGON_MAX_VERTICES vertices. The filled version uses the even-odd
 * rule, handles concave polygons, and emits one horizontal span per row pair.
 */
void vxpe2d_surface_polygon(
    VxpeSurface565* surface,
    const int16_t* vertices,
    int count,
    uint16_t color);
void vxpe2d_surface_fill_polygon(
    VxpeSurface565* surface,
    const int16_t* vertices,
    int count,
    uint16_t color);

#ifdef __cplusplus
} /* extern "C" */
#endif
