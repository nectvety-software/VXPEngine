/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * VxpReplace2D: Pixelorama's "find this colour, within a tolerance, and write
 * another one" - the acceptance law of the editor's colour selection, applied to
 * a clipped rectangle of an RGB565 plane, to a palette, or to an index plane.
 *
 * The evidence is one four-term test, written twice upstream
 * (reports/pixelorama-survey/survey.json, upstream commit 4d1c3289):
 *
 *   src/Autoload/DrawingAlgos.gd:754-764 defines similar_colors(c1, c2, tol) as
 *   abs() on each of r, g, b and a separately, each compared against the *same*
 *   tol, with the uniforms' own defaults being floats in 0..1. Line 757 then makes
 *   tol == 0 mean "nothing but an exact match", because a float band of width zero
 *   is not a test the editor trusts. Line 754's default is 0.392157 and the
 *   same-file scale_3x at line 329 passes 0.196078, which is what the tolerance is
 *   set to in the two shipped call sites.
 *   src/Shaders/ColorSelect.gdshader:10-17 restates that test per pixel for the
 *   selection mask - the same four abs() terms, tolerance declared
 *   hint_range(0.0, 1.0) at line 7 and used at line 26 - so the rule is not an
 *   artefact of one tool.
 *
 * The slider is what fixes the port's units: src/Tools/SelectionTools/ColorSelect.gd
 * stores _tolerance as a 0..1 float but reads and writes the slider as
 * _tolerance * 255.0 (lines 4, 18, 22), so the number an artist actually sets is
 * already a count of 8-bit channel steps. Multiply the shader's inequality by 255
 * and the channels become 0..255 values and the tolerance becomes that slider
 * value - an integer, which is why this module takes a uint8_t and never a float.
 *
 * Two things change on the way down, both of them forced by the destination
 * format rather than chosen:
 *
 *   - The fourth term. RGB565 carries no alpha, so the shader's
 *     abs(c1.a - c2.a) <= tol cannot be ported on a colour plane. The hole test is
 *     where that term goes instead: on an index plane the transparent index is not
 *     a colour at all, so it is never accepted and never rewritten here, which is
 *     the closest integer analogue of "alpha differs".
 *   - Granularity. Both colours are 565 codes, so the comparison runs on widened
 *     0..255 channel values (VxpColorGrade.cpp:20-25's mapping, the one
 *     VxpToneMap2D.cpp:11-16 reuses). Consecutive 5-bit codes are 8 or 9 apart
 *     there and consecutive 6-bit codes 4 or 5, so any tolerance below 4 accepts
 *     exactly one code per channel - an exact-colour replace. The editor's own
 *     default of 0.003 (ColorSelect.gd:4) is 0.765 steps, i.e. below one least
 *     significant bit of even the green field: a selection tool at that setting
 *     cannot reach a neighbouring code once the image is 565. That is a fact about
 *     the depth, not a case this port skipped.
 *
 * The shape of the accepted set is what lets the pixel loop stay integer and
 * table-free. Widening is monotone in the source code, so the codes inside a
 * tolerance band of one target code are a contiguous run of codes;
 * vxpe_replace_color_init() finds that run once by scanning the 32/64/32 codes -
 * which is where the divides live, ninety-six of them per init - and the per-pixel
 * test is then three shifts, three subtracts and three compares. The alternative,
 * widening three channels per pixel, would put a division by 31 and one by 63 in
 * the inner loop of a blit on a core that has no divider.
 *
 * This is deliberately not the other law upstream, ImageExtended.gd:193-196's
 * color_distance(): a 4-D Euclidean radius accepts a different set - the corner of
 * the box is outside the sphere - and the replace/selection route uses the box.
 */
#pragma once

#include "graphics/VxpPalette2D.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The three defaults the editor ships, already converted to this module's units:
 * 255 * the 0..1 float, i.e. the slider value itself. */
#define VXPE_REPLACE_TOLERANCE_TOOL 100  /* 0.392157, DrawingAlgos.gd:754 */
#define VXPE_REPLACE_TOLERANCE_SCALE 50  /* 0.196078, DrawingAlgos.gd:329 */
#define VXPE_REPLACE_TOLERANCE_SELECT 1  /* 0.003 * 255 = 0.765, ColorSelect.gd:4 */

/*
 * One resolved recolour. Each channel carries the run of its codes the tolerance
 * band accepts, as a half-open [lo, lo + n) range rather than two bounds: the
 * zero byte then means "nothing accepted", so a struct that was never initialised,
 * or one init rejected, matches no colour at all instead of quietly matching the
 * zero code. That is the same "ignore the return value and change nothing"
 * contract VxpOutline2D's kernel keeps by writing rows 0, and it is why a rejected
 * init is a plain memset here.
 *
 * The fields are in this order so the struct is 12 bytes with no padding: six
 * bytes of ranges, one tolerance byte, one spare, then the two colours.
 */
typedef struct VxpeReplaceColor565 {
    uint8_t lo_r, n_r; /* accepted 5-bit red codes   (0..31): [lo, lo + n) */
    uint8_t lo_g, n_g; /* accepted 6-bit green codes (0..63) */
    uint8_t lo_b, n_b; /* accepted 5-bit blue codes  (0..31) */
    uint8_t tolerance; /* the slider value, 0..255 channel steps */
    uint8_t spare;     /* keeps sizeof at 12 with no padding holes */
    uint16_t target;   /* the colour being matched, RGB565 */
    uint16_t replacement; /* what an accepted pixel becomes */
} VxpeReplaceColor565;

/*
 * Resolves the three accepted ranges for `target` at `tolerance`. Returns 1 on
 * success, or 0 with the whole struct zeroed - which, per the encoding above, is a
 * recolour that matches nothing - when fx is null or tolerance is outside 0..255.
 * tolerance is an int here rather than a uint8_t so an out-of-range value is a
 * caller error the core can see instead of wrapping into a legal band: 256 would
 * otherwise arrive as 0, i.e. exact match, which is the one setting that silently
 * changes what a whole region recolours.
 */
int vxpe_replace_color_init(VxpeReplaceColor565* fx, uint16_t target,
                            uint16_t replacement, int tolerance);

/* The per-channel box test, restated from the three ranges. Any 565 colour is a
 * defined input, and a null fx answers 0 rather than reading nobody's ranges. */
int vxpe_replace_color_match565(const VxpeReplaceColor565* fx, uint16_t color);

/*
 * Recolour a clipped [x, y, w, h] window of a 565 plane: accepted pixels become
 * fx->replacement, everything else is copied through unchanged, so src and dst
 * may be the same pointer (in-place is the common call - each pixel is read once
 * and written once and no pixel feeds another). `stride` is in pixels, shared by
 * src and dst, and 0 means the plane's width, as in VxpeSprite565. A stride
 * narrower than the width is refused the way VxpToneMap2D refuses it: the tail of
 * each row would alias onto the head of the next and corrupt art the caller never
 * named.
 *
 * The window clips; it does not wrap, and a negative origin clips rather than
 * drawing on the far side. Nothing about this operation reads the framebuffer's
 * neighbours, so unlike the outline there is no inflate and no guard band to
 * overflow into.
 *
 * Running the same call twice is always a no-op, because the replacement it writes
 * is written again as itself. What is not safe is chaining two calls whose bands
 * overlap: an A->B recolour followed by B->C also moves the pixels the first call
 * just painted. Swapping two colours that fall inside each other's bands therefore
 * needs a scratch colour and three passes, exactly as it does in the editor.
 */
void vxpe2d_replace_color_rect(const uint16_t* src, uint16_t* dst, int width,
                               int height, int stride, int x, int y, int w,
                               int h, const VxpeReplaceColor565* fx);

/*
 * The indexed form of the same question, answered on the palette instead of the
 * plane: every entry whose colour fx accepts is rewritten in place to
 * fx->replacement. Entries past count are not read and not written. Returns the
 * number of entries rewritten, 0 when nothing matched or fx matches nothing.
 *
 * This is why an indexed asset recolours in O(count), not O(pixels): the plane's
 * bytes index a colour, so changing the colour changes every pixel that uses it
 * without touching the plane at all - the same trick the palette lock and the
 * hue-shifted ramps of VxpPalette2D are built on.
 */
int vxpe_pal_replace_color(VxpePalette2D* pal, const VxpeReplaceColor565* fx);

/*
 * The other indexed question: keep the palette and move the *bytes*. Every
 * accepted index in the clipped window is rewritten to dst_index, which is how a
 * region whose colour has several entries - a dithered pair, an anti-aliased ramp
 * the tolerance band covers - collapses onto one.
 *
 * Three bytes are never accepted, whatever their palette entry looks like:
 * `transparent`, because rewriting a hole is what the editor's alpha term forbids;
 * and any byte at or above pal->count, because it has no colour to compare - the
 * stale-index rule VxpOutline2D applies to the same plane form. dst_index itself
 * is checked once outside the loop: the call does nothing unless it is an entry the
 * palette resolves and not the transparent slot, because either way the pixels this
 * recolour touched would stop drawing anything at all. Erasing is a different
 * operation and a caller that wants it has the plane's own bytes.
 */
void vxpe_pal_replace_index_rect(uint8_t* plane, int width, int height, int stride,
                                 int x, int y, int w, int h,
                                 const VxpePalette2D* pal,
                                 const VxpeReplaceColor565* fx,
                                 uint8_t transparent, uint8_t dst_index);

#ifdef __cplusplus
} /* extern "C" */
#endif
