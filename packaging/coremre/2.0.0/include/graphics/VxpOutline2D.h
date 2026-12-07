/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * VxpOutline2D: Pixelorama's Outline and Drop Shadow as blits over the core's
 * two pixel-art sprite forms - RGB565 with a 1-bit mask, and an indexed plane.
 *
 * Both effects read a sprite's *shape* and ignore its colour: the outline grows
 * or eats that shape, the shadow displaces it. That is why they live here rather
 * than in VxpSpriteFx, which is the A8/VXA8 pipeline's compositing stack with a
 * 0..3 px box ring, or in VxpBlend2D, which composites two layers. The shared
 * primitive is a coverage predicate over a sprite rectangle, and both entry
 * points below use the same one their own blit uses, so a ring can never disagree
 * with the body it surrounds.
 *
 * Evidence is the two shader includes the editor applies per pixel
 * (reports/pixelorama-survey/survey.json, upstream commit 4d1c3289):
 *
 *   src/Shaders/Effects/OutlineInline.gdshaderinc, 69 lines, sha256
 *   193d5683a4542e4e70e17b6893d93ac337fe3206735a2f984f4a8e3b093ba2fb. Its five
 *   uniforms are color, width hint_range(0, 10, 1) = 1.0, brush
 *   hint_enum("Diamond", "Circle", "Square") = 0, inside = false and
 *   keep_border_only = false, and lines 19-24 pick one half-extent per kernel row
 *   by brush: width - abs(i) for the diamond, floor(sqrt(pow(width + 0.5, 2) -
 *   i * i)) for the circle, width for the square.
 *
 *   src/Shaders/Effects/DropShadow.gdshaderinc, 36 lines, sha256
 *   f0f76db04b6b7061d0a3bbc6e93918c235e50e66e951147558dafdabab570a97. Line 1
 *   takes @uniform vec2 offset = vec2(5.0, 5.0) in whole pixels, line 14 reads
 *   the source's *alpha only*, line 15 scales it by shadow_color.a (0.63 of
 *   vec4(0.08, 0.08, 0.08, 0.63)), line 17 erases that mask wherever the sprite
 *   body already is, and line 32 mixes the shadow colour in by the product.
 *
 * Four facts about the outline only show up once the shader is read as a
 * membership test rather than as a picture of one.
 *
 *   1. Two tests have to hold before a pixel paints, and line 30's is not the
 *      usual one. The kernel fires when `neighbour_empty == inside`, so with
 *      inside false a neighbour counts when it is OPAQUE and with inside true it
 *      counts when it is empty; line 54 then requires `(alpha > 0) == inside`, so
 *      the ring is grown on EMPTY pixels in the first mode and eaten into OPAQUE
 *      ones in the second. Drop the second half and both modes break at once:
 *      every body pixel paints in the inside-false mode, because the kernel
 *      always includes the pixel's own position and that position is covered, and
 *      in the inside-true mode an empty pixel past the sprite's edge paints and
 *      then its colour is looked up at that out-of-bounds coordinate. Keep the
 *      kernel test without the body half and the guard band catches it; keep the
 *      body half and drop the kernel and the ring counts catch it.
 *   2. Out of bounds is empty in both modes, and that is asymmetric. The sampled
 *      neighbour beyond the sprite can never satisfy the inside-false test, which
 *      needs an in-bounds opaque one, so the void on its own starts no ring and an
 *      all-empty sprite draws nothing into the inflated window. The inside-true
 *      test is satisfied by that same void, so an inside ring does eat in along
 *      the sprite's own border even where the art is flush against it. The editor
 *      leaves what a repeat mode would have handed back to the sampler; on a
 *      framebuffer there is no repeat, so reading outside as empty is the only
 *      rule that gives the same answer whether or not the sprite is on screen.
 *   3. width 0 draws no ring in either mode, because the kernel degenerates to the
 *      pixel's own position and the paint test then contradicts the neighbour
 *      test. It is not a no-op: the keep_border_only branch at line 63 runs on
 *      every pixel the paint branch skipped, which is all of them, so a width-0
 *      border-only outline is an invisible sprite. Nothing special-cases that in
 *      the port either: the paint test fails on every pixel and the body is
 *      skipped, so the rectangle is walked and left as the screen had it.
 *   4. The circle's floor(sqrt((width + 0.5)^2 - i^2)) needs no float and no
 *      hardware square root. With an integer width - the uniform's step is 1, so
 *      every value the slider can hold is one - the argument is n + 0.25 where
 *      n = width^2 + width - i^2, and for integer n >= 0 the floor of sqrt(n +
 *      0.25) is exactly the integer square root of n: n < (k+1)^2 leaves n + 0.25
 *      below (k+1)^2 as well. The test checks that identity against the float
 *      formula for every width and row the uniform allows. n never goes negative
 *      either, because the outer loop stops at i = width and width^2 + width -
 *      width^2 = width.
 *
 * keep_border_only is the one term the framebuffer can express exactly: the
 * shader zeroes the layer's alpha, which under an opaque RGB565 target means
 * "leave what was already on screen alone". So border-only draws the ring and
 * skips the body, and a game can put a sprite behind itself for a glow outline
 * without an offscreen layer.
 *
 * Two parts of the upstream effects are named here because they cannot be
 * ported, not silently dropped. The colour-selection mask (outline line 67 and
 * shadow line 16, both `texture(selection, uv).a`) restricts the effect to the
 * editor's current colour selection, which has no engine-side equivalent - the
 * closest real use is an indexed asset, and there the transparent index already
 * is the selection. The outline's `is_zero_approx(color.a)` branch at line 56
 * turns the ring into a hole when the outline colour is fully transparent; on an
 * opaque target a transparent ring is simply nothing, which is what coverage 0
 * does here.
 *
 * The scan is the shader's own: one kernel window per pixel, with the early exit
 * line 31 has. A square brush at the maximum width touches 441 samples for an
 * empty pixel, so this is not a per-frame path for a hundred sprites - it is the
 * path you bake into an atlas or use for a hero - and reports/graphics-benchmark
 * carries the measured cost per brush and width.
 *
 * Allocation-free, no floating point, no variable divide, usable from the default
 * C game template.
 */
#pragma once

#include <stdint.h>

#include "graphics/VxpPalette2D.h"
#include "graphics/VxpRender2D.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The uniform's hint_range(0, 10, 1) upper end. */
#define VXPE_OUTLINE_MAX_WIDTH 10

/* hint_enum("Diamond", "Circle", "Square"), in the editor's order. */
#define VXPE_OUTLINE_DIAMOND 0
#define VXPE_OUTLINE_CIRCLE 1
#define VXPE_OUTLINE_SQUARE 2

/* The shadow's own defaults. vec4(0.08, 0.08, 0.08, 0.63) becomes 0.08 * 255 =
 * 20.4 -> 20 per channel, packed by vxpe2d_rgb565's truncating form (VxpRender2D
 * .cpp:178-180) to (16 << 8) | (20 << 3) | 2, and 0.63 * 255 = 160.65 -> 161
 * coverage. Read the two together: 20 is what the editor asks for, 0x10A2 is what
 * RGB565 can hold, and a widened back to 8-bit is 16, not 20. */
#define VXPE_SHADOW_DEFAULT_COLOR565 0x10A2u
#define VXPE_SHADOW_DEFAULT_ALPHA 161u
#define VXPE_SHADOW_DEFAULT_DX 5
#define VXPE_SHADOW_DEFAULT_DY 5

/*
 * One kernel row's half-extent, for i = -radius .. +radius in order. Filled by
 * vxpe_outline_kernel_init so a caller baking outlines into an atlas offline does
 * not re-derive the square root per pixel, and so the blits and the tools agree on
 * one shape. rows is 0 when the style was rejected.
 */
typedef struct VxpeOutlineKernel {
    int8_t half[2 * VXPE_OUTLINE_MAX_WIDTH + 1];
    int8_t radius; /* ceil(width), the outer row extent */
    uint8_t width;
    uint8_t brush;
    uint8_t rows;  /* 2 * radius + 1 */
} VxpeOutlineKernel;

/*
 * Fills the table with the shader's three brush laws. Returns 1 on success, 0
 * with *k zeroed when width is outside 0..VXPE_OUTLINE_MAX_WIDTH or brush is not
 * one of the three ids. Zeroing is not decoration: a caller that ignores the
 * return value then reads rows 0 and draws no ring instead of walking an
 * uninitialised table.
 */
int vxpe_outline_kernel_init(VxpeOutlineKernel* k, int width, int brush);

/*
 * Sprite outline. dst_x/dst_y is where the sprite's own rectangle lands; the ring
 * reaches width pixels past it on every side, and the clip is the framebuffer
 * default when clip_w/clip_h are 0, exactly as in VxpeBlitPal.
 *
 * There is no source crop on purpose. The effect is defined on the whole sprite
 * because a crop would make every crop edge an outline edge: the pixels just
 * inside it would read their neighbours as empty and grow a ring in the middle of
 * the art.
 *
 * alpha is the shader's color.a, i.e. the outline's coverage - 255 paints the
 * colour outright, and a low value is what makes the ring read as translucent
 * glass rather than as a second shape. The compositing is VxpBlend2D's source-over
 * step (vxpe_blend_cover565 with VXPE_BLEND_ALPHA), so an outline laid over a
 * dithered background mixes with the same rounding as every other layer in the
 * core.
 */
typedef struct VxpeOutlineOp {
    int16_t dst_x;
    int16_t dst_y;
    uint16_t color565;
    uint8_t width;       /* 0..VXPE_OUTLINE_MAX_WIDTH */
    uint8_t brush;       /* VXPE_OUTLINE_DIAMOND / _CIRCLE / _SQUARE */
    uint8_t inside;      /* 0 = grow out of the shape, 1 = eat into it */
    uint8_t border_only; /* keep_border_only: the body is left as the screen has it */
    uint8_t alpha;       /* 0..255, the shader's color.a */
    uint8_t flip_x;
    uint8_t flip_y;
    int16_t clip_x;
    int16_t clip_y;
    uint16_t clip_w;
    uint16_t clip_h;
} VxpeOutlineOp;

/*
 * RGB565 sprite with a 1-bit MSB-first mask, the same hole test VxpRender2D's
 * blit applies: opaque when the mask bit is set, or everywhere when the sprite
 * carries no mask and is flagged opaque.
 *
 * The inside case writes the body pixel's own colour mixed toward the outline
 * colour, so it needs the pixel value; the outside case never touches a body
 * pixel and composites the ring over the framebuffer instead. Both are one pass
 * over the inflated rectangle.
 */
void vxpe2d_blit_outline565(uint16_t* fb, int fb_w, int fb_h,
                            const VxpeSprite565* sprite, const VxpeOutlineOp* op);

/*
 * Indexed sprite: the palette and index plane stay untouched, and the ring is a
 * colour, so an outline on a re-skinnable sprite is drawn from the palette entry
 * the caller names in op->color565.
 *
 * A pixel is empty when its index is the sprite's transparent value, when it is
 * outside the plane, or when its index is not in the palette. The third case is
 * deliberate and one place where this path is stricter than vxpe_pal_blit: that
 * blitter takes the R8 byte as it finds it, so a stale index reads outside the
 * 32-entry colour table it indexes, while an outline has no reason to grow a ring
 * around a pixel that cannot be drawn at all. A byte above the palette count is
 * therefore empty here, and the test pins it.
 */
void vxpe2d_blit_outline_pal(uint16_t* fb, int fb_w, int fb_h,
                             const VxpeSpritePal* sprite,
                             const VxpePalette2D* palette, const VxpeOutlineOp* op);

/*
 * Offset drop shadow: the sprite's silhouette moved by (dx, dy), painted in
 * color565 at alpha coverage.
 *
 * Faithful to DropShadow.gdshaderinc in the two ways that change the picture:
 * only the shape is read, never the colour (line 14), and the mask is erased
 * wherever the body already is (line 17), so a shadow does not show through a
 * semi-transparent body and a shadow-only blit leaves the sprite's own pixels on
 * screen untouched. The destination is therefore the sprite rectangle shifted by
 * the offset, minus the sprite's own coverage.
 *
 * Lines 19-29 multiply the mask by a border term that zeroes any shadow pixel
 * whose source sample leaves the texture, which is the shader's way of avoiding
 * the clamp-to-edge stretch it would otherwise get at its own rim. The port keeps
 * that rule - an out-of-bounds sample has no coverage, so it paints nothing - and
 * changes one thing around it: the shader can only write inside the texture it
 * reads, so its output domain is the sprite rectangle, while a framebuffer blit is
 * not confined to its source and writes the shifted one. That is the difference
 * that lets a shadow fall past the sprite's own edge, which is the whole reason to
 * call this instead of blitting the silhouette at an offset.
 */
typedef struct VxpeShadowOp {
    int16_t dst_x;
    int16_t dst_y;
    int16_t dx;
    int16_t dy;
    uint16_t color565;
    uint8_t alpha; /* 0..255 coverage, the shader's shadow_color.a */
    uint8_t flip_x;
    uint8_t flip_y;
    int16_t clip_x;
    int16_t clip_y;
    uint16_t clip_w;
    uint16_t clip_h;
} VxpeShadowOp;

void vxpe2d_blit_shadow565(uint16_t* fb, int fb_w, int fb_h,
                           const VxpeSprite565* sprite, const VxpeShadowOp* op);
void vxpe2d_blit_shadow_pal(uint16_t* fb, int fb_w, int fb_h,
                            const VxpeSpritePal* sprite,
                            const VxpePalette2D* palette, const VxpeShadowOp* op);

#ifdef __cplusplus
} /* extern "C" */
#endif
