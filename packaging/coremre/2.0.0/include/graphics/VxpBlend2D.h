/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * VxpBlend2D: Pixelorama's layer blend modes as integer RGB565 operations.
 *
 * The editor this core takes its technique from composites 22 layer blend modes
 * on the GPU in float (reports/pixelorama-survey/survey.json, upstream commit
 * 4d1c3289, src/Shaders/BlendLayers.gdshader:75-107, enum in
 * src/Classes/Layers/BaseLayer.gd:16-41). A MRE framebuffer is one opaque
 * RGB565 layer, so each of those formulas has to become integer math at 5/6-bit
 * channel depth before a game can use it. The four HSL modes reuse the single
 * HLS model already in VxpPalette2D rather than inventing a second one.
 *
 * Three of Pixelorama's cases are deliberately absent: ERASE, INTERSECTION and
 * MATCH_COLORS act on a per-pixel destination alpha that an opaque RGB565
 * framebuffer does not carry, and PASS_THROUGH is group-layer bookkeeping, not a
 * pixel operation. They stay listed in the mode table so the gap is documented
 * instead of silently narrowed.
 *
 * C-compatible, allocation-free, no floating point and no per-pixel variable
 * divide: the burn/dodge/divide ratios come from q8 reciprocal tables and soft
 * light's sqrt from a q8 table, both indexed by the channel value itself.
 * ARMv5TE has no hardware divide.
 */
#pragma once

#include <stdint.h>

#include "graphics/VxpDitherPattern.h"
#include "graphics/VxpPalette2D.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * VxpeBlendMode values (declared in VxpRender2D.h, appended there so the four
 * original ids keep their ABI) and the upstream shader case each one comes
 * from. prev = backdrop = lower layer, cur = blend = upper layer.
 *
 *   VXPE_BLEND_COPY        <- default case: current_color          (NORMAL, 0)
 *   VXPE_BLEND_ALPHA       <- source-over                          (:172)
 *   VXPE_BLEND_ADD         <- case 9  ADD (linear dodge)
 *   VXPE_BLEND_MULTIPLY    <- case 3  prev * cur
 *   VXPE_BLEND_DARKEN      <- case 2  min(prev, cur)
 *   VXPE_BLEND_COLOR_BURN  <- case 4  1 - (1 - prev) / cur
 *   VXPE_BLEND_LINEAR_BURN <- case 5  prev + cur - 1
 *   VXPE_BLEND_LIGHTEN     <- case 6  max(prev, cur)
 *   VXPE_BLEND_SCREEN      <- case 7  1 - (1 - prev) * (1 - cur)
 *   VXPE_BLEND_COLOR_DODGE <- case 8  prev / (1 - cur)
 *   VXPE_BLEND_OVERLAY     <- case 10 mix(multiply, screen, round(prev))
 *   VXPE_BLEND_SOFT_LIGHT  <- case 11 mix(..., sqrt(prev) * (2 * cur - 1) + ..., round(prev))
 *   VXPE_BLEND_HARD_LIGHT  <- case 12 mix(multiply, screen, round(cur))
 *   VXPE_BLEND_DIFFERENCE  <- case 13 abs(prev - cur)
 *   VXPE_BLEND_EXCLUSION   <- case 14 prev + cur - 2 * prev * cur
 *   VXPE_BLEND_SUBTRACT    <- case 15 prev - cur
 *   VXPE_BLEND_DIVIDE      <- case 16 prev / cur
 *   VXPE_BLEND_HUE         <- case 17 hsl(cur.h, prev.s, prev.l)
 *   VXPE_BLEND_SATURATION  <- case 18 hsl(prev.h, cur.s, prev.l)
 *   VXPE_BLEND_COLOR       <- case 19 hsl(cur.h, cur.s, prev.l)
 *   VXPE_BLEND_LUMINOSITY  <- case 20 hsl(prev.h, prev.s, cur.l)
 *
 * Not representable on an opaque RGB565 target: case 1 ERASE, case 21
 * INTERSECTION, case 22 MATCH_COLORS (all three need destination alpha) and
 * PASS_THROUGH.
 */

typedef struct VxpeBlendOp {
    uint8_t mode;         /* VxpeBlendMode */
    uint8_t coverage;     /* 0..255 layer opacity; 0 leaves the target untouched */
    uint8_t dither;       /* 1 = Bayer-threshold the coverage instead of blending
                           * it, so a tinted layer keeps only colours already on
                           * screen. Same rule and same matrix as
                           * VxpeBlit565.dither. */
    uint8_t opaque;       /* 1 = ignore mask even when mask is non-NULL */
    const uint8_t* mask;  /* optional 1-bit MSB-first source visibility mask */
} VxpeBlendOp;

/*
 * One opaque blend of two RGB565 colours: the mode formula only, no coverage.
 * A mode id past VXPE_BLEND_LUMINOSITY behaves like the editor's switch default,
 * which is NORMAL - the upper colour lands on the target.
 */
uint16_t vxpe_blend565(uint16_t backdrop, uint16_t blend, uint8_t mode);

/*
 * The mode result composited over the backdrop with source-over coverage - the
 * shader's `result.rgb = mix(prev.rgb, result.rgb, cur.a)` step. Coverage 255
 * returns vxpe_blend565 unchanged, 0 returns the backdrop unchanged.
 */
uint16_t vxpe_blend_cover565(uint16_t backdrop, uint16_t source,
                             uint8_t mode, uint8_t coverage);

/*
 * Composite a source buffer over a clipped framebuffer rectangle: the layer
 * workflow, where the effect layer is a buffer rather than an atlas frame.
 * src_stride is in pixels (0 = src_w). x/y may be negative; the rectangle is
 * clipped, never wrapped. The dither phase keys on screen coordinates, so a
 * dithered layer stays in phase with blits and gradients already drawn.
 */
void vxpe2d_blend_rect(uint16_t* fb, int fb_w, int fb_h,
                       const uint16_t* src, int src_w, int src_h, int src_stride,
                       int x, int y, const VxpeBlendOp* op);

/*
 * Same rectangle from an indexed plane drawn through a palette, so a blend
 * layer can be re-skinned without expanding it to RGB565 first. transparent is
 * the index that leaves the target untouched; pass 0xFF to disable the hole test.
 */
void vxpe2d_blend_rect_pal(uint16_t* fb, int fb_w, int fb_h,
                           const uint8_t* index, int src_w, int src_h, int stride,
                           const VxpePalette2D* palette, uint8_t transparent,
                           int x, int y, const VxpeBlendOp* op);

/*
 * The two rectangles above with an explicit dither matrix. When op.dither is 1
 * the coverage is thresholded against `pattern` with Pixelorama's
 * `value >= threshold` step instead of the core's historic
 * `coverage > level * 17` test against vxpe_bayer4; with dither 0, or a pattern
 * that fails vxpe_dither_pattern_ok(), both forms are bit-identical to the
 * versions without the argument.
 *
 * The matrix is an argument rather than a VxpeBlendOp field on purpose: a game
 * that declares the struct and fills in four of its members would otherwise hand
 * the renderer an uninitialised pointer, which is a device-side crash, not a
 * compile error.
 */
void vxpe2d_blend_rect_pattern(uint16_t* fb, int fb_w, int fb_h,
                               const uint16_t* src, int src_w, int src_h,
                               int src_stride, int x, int y,
                               const VxpeBlendOp* op,
                               const VxpeDitherPattern* pattern);

void vxpe2d_blend_rect_pal_pattern(uint16_t* fb, int fb_w, int fb_h,
                                   const uint8_t* index, int src_w, int src_h,
                                   int stride, const VxpePalette2D* palette,
                                   uint8_t transparent, int x, int y,
                                   const VxpeBlendOp* op,
                                   const VxpeDitherPattern* pattern);

#ifdef __cplusplus
} /* extern "C" */
#endif
