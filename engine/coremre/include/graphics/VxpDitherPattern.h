/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * VxpDitherPattern: Pixelorama's dither-matrix library as byte thresholds.
 *
 * The editor ships four ordered matrices and lets an artist add their own.
 * reports/pixelorama-survey/survey.json (upstream commit 4d1c3289) records both
 * halves of that: src/Classes/ShaderLoader.gd:16-21 preloads
 * assets/dither-matrices/bayer{2,4,8,16}.png into ShaderLoader.dither_matrices,
 * and src/Classes/ShaderLoader.gd:35-43 plus src/Main.gd:205-208 append any file
 * found in user://dither_matrices, so the library is open-ended and the engine
 * must not assume "it's always Bayer". The four shipped assets are not raw Bayer
 * indices; they are byte thresholds - the N x N family covers 0..255 as
 * rank * (256 / N^2), verified cell by cell by the survey harness.
 *
 * Two rules the library has to keep to stay in phase with the editor:
 *
 *   1. the cell comes from screen coordinates modulo the matrix size. The
 *      gradient shader samples `texture(dither_texture, uv * image_size)` with
 *      the texture declared `filter_nearest, repeat_enable`
 *      (src/Shaders/Effects/Gradient.gdshaderinc:15,78-87), so tiling is a mask,
 *      not a divide - which is also the only way it stays cheap on ARMv5TE.
 *   2. the comparison is `modified_uv < threshold ? 0.0 : 1.0`, i.e. a value
 *      exactly equal to the threshold takes the *upper* level. That is why
 *      vxpe_dither_pattern_owned() uses >= and not >; the two differ on 1/256 of
 *      the input range at every cell, which is visible as a shifted dither edge.
 *
 * One deliberate deviation: the editor's 0-threshold cell owns even an entirely
 * empty source pixel, which on a framebuffer would punch a hole where nothing was
 * asked for. Coverage 0 therefore paints nothing, and coverage 255 always paints
 * everything - the same two corners VxpRender2D's legacy bayer_owned() guards, so
 * an existing game's fully transparent and fully opaque draws are unchanged.
 *
 * The pattern is a plain value struct holding a pointer to rodata: allocation-
 * free, usable from C, and cheap enough to build on the stack per draw call.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The four shipped matrices, byte thresholds in the editor's own cell order,
 * transcribed from the PNGs hashed in survey.json -> facts.bayer_assets
 * (bayer2 437e8596, bayer4 29505e17, bayer8 1ce86566, bayer16 a68ffa4e).
 * vxpe_dither_bayer4 is vxpe_bayer4 scaled by 16 and vxpe_dither_bayer8 is
 * vxpe_bayer8 scaled by 4 - the core's historic tables hold 0..N^2-1 levels,
 * these hold the 0..255 thresholds the library compares against. */
extern const uint8_t vxpe_dither_bayer2[4];
extern const uint8_t vxpe_dither_bayer4[16];
extern const uint8_t vxpe_dither_bayer8[64];
extern const uint8_t vxpe_dither_bayer16[256];

/* A threshold grid tiled over the screen. Cells are byte thresholds; the value
 * being dithered is also a byte (layer coverage, ramp position, tint strength),
 * so no unit conversion happens inside the hot loop. */
typedef struct VxpeDitherPattern {
    const uint8_t* cells; /* size*size thresholds, row-major */
    uint8_t size;         /* 2, 4, 8 or 16; powers of two keep the tile a mask */
    uint8_t mask;         /* size - 1 */
    uint8_t level_shift;  /* log2(256 / (size*size)): byte == level << level_shift */
    const char* name;     /* the editor's label, for legends and contact sheets */
} VxpeDitherPattern;

/* Ready-made patterns for the four shipped matrices. */
extern const VxpeDitherPattern vxpe_dither_pattern_bayer2;
extern const VxpeDitherPattern vxpe_dither_pattern_bayer4;
extern const VxpeDitherPattern vxpe_dither_pattern_bayer8;
extern const VxpeDitherPattern vxpe_dither_pattern_bayer16;

/*
 * Fill a caller's pattern from an authored table. Returns 0, and leaves *out
 * zeroed, unless size is 2, 4, 8 or 16 and cells is non-NULL - a matrix that is
 * not a power of two would need a divide to tile, and a 32x32 table would need
 * 16-bit thresholds, so both are refused rather than approximated.
 */
int vxpe_dither_pattern_init(VxpeDitherPattern* out, const uint8_t* cells,
                             uint8_t size, const char* name);

/* 1 when the pattern can be sampled. NULL is valid and means "the built-in
 * 4x4", which keeps every existing dithered call site on its old phase. */
int vxpe_dither_pattern_ok(const VxpeDitherPattern* pattern);

/* The threshold byte at screen position (x, y). Negative coordinates tile the
 * same way positive ones do - the mask is applied to the low bits, so -1 and
 * size-1 land in the same cell. NULL or an unusable pattern yields 0. */
uint8_t vxpe_dither_pattern_cell(const VxpeDitherPattern* pattern, int x, int y);

/* The same cell expressed as the editor's 0..N^2-1 level, for call sites that
 * already scale a threshold by hand. */
uint8_t vxpe_dither_pattern_level(const VxpeDitherPattern* pattern, int x, int y);

/*
 * True when an incoming pixel at this screen cell owns the destination.
 * value 255 always owns, value 0 never owns, otherwise owned when
 * value >= the cell threshold - the shader's `< threshold ? 0 : 1` step.
 * A NULL or unusable pattern falls back to the built-in 4x4 matrix.
 *
 * Note the asymmetry with VxpeBlendOp.dither and VxRender2D's dithered blits:
 * those keep the core's historic `value > level * 17` rule, unchanged, so no
 * shipped game's dither moves. This function is the editor-faithful rule. The
 * two share one phase - the same cell at the same screen coordinate - and differ
 * only on the values that land between the two scalings of the same rank.
 */
int vxpe_dither_pattern_owned(const VxpeDitherPattern* pattern, int x, int y,
                              uint8_t value);

/*
 * Paint a clipped rectangle where the pattern owns the pixel, and leave the
 * target untouched elsewhere. x/y may be negative; the rectangle is clipped,
 * never wrapped. The phase keys on screen coordinates, so a dithered fill stays
 * in phase with dithered blits, gradients and blend layers on the same frame.
 */
void vxpe2d_fill_rect_dithered(uint16_t* fb, int fb_w, int fb_h,
                               int x, int y, int w, int h, uint16_t color,
                               uint8_t coverage, const VxpeDitherPattern* pattern);

#ifdef __cplusplus
} /* extern "C" */
#endif
