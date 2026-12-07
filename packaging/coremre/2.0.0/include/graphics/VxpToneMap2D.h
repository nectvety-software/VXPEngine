/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * VxpToneMap2D: Pixelorama's Gradient Map and Posterize effects as integer
 * RGB565 tone operations.
 *
 * Both effects reshape colour by *value* rather than by compositing two layers,
 * which is why they sit apart from VxpBlend2D. The evidence is the two shader
 * includes the editor applies per pixel
 * (reports/pixelorama-survey/survey.json, upstream commit 4d1c3289):
 *
 *   src/Shaders/Effects/GradientMap.gdshaderinc:13 computes
 *   0.2126*r + 0.7152*g + 0.0722*b, line 14 samples the ramp at
 *   vec2(value, 0.5), and line 1 declares that sampler
 *   `filter_nearest, repeat_disable`. Point filtering with clamped edges means
 *   the picked texel is floor(value * count) held inside [0, count-1], so the
 *   core's index helper is a shift and a clamp rather than an interpolation - and
 *   a ramp of exact colours, which is what a QVGA sprite sheet needs anyway.
 *   The same Rec.709 weights are the Luma effect's
 *   (src/Shaders/Effects/Luma.gdshaderinc:10-12), so one luma function serves
 *   both here.
 *
 *   src/Shaders/Effects/Posterize.gdshaderinc:17-19 builds a 2x2 checkerboard
 *   from the two axis parities, and lines 21-27 round every channel twice: once
 *   with +dither_intensity and once with -it, and mix the two results by that
 *   parity. The uniforms are hint_range(1.0, 255.0) = 2.0 for the level count and
 *   hint_range(0.0, 0.5) = 0.0 for the offset (lines 3-4), so the offset never
 *   exceeds half a level - which is exactly what an ordered dither has to be, or
 *   a pixel would skip past its neighbour's band.
 *
 * Three facts about the upstream formula are worth naming: the first looks like an
 * off-by-one until the shader is read, and the second and third only show up once
 * the LUTs are measured over every setting the uniform allows
 * (tmp/tm_law.cpp with tmp/tm_law.py, diffed against the shader maths by
 * tmp/tonemap_oracle.py).
 *
 *   1. posterizing to n levels yields n+1 distinct values, not n. The shader
 *      rounds v*n and divides by n, so v = 1.0 lands on n/n and the bands are
 *      0/n, 1/n ... n/n. The port keeps all n+1 bands while colors stays under the
 *      channel's own code grid: measured, exactly colors 1..29 on red and blue
 *      (32 codes) and 1..51 on green (64 codes).
 *   2. Past that the double rounding - code to level, level back to code - aliases
 *      bands onto each other, so `colors` stops being monotone in the band count
 *      you can see. colors 30 already loses one (30 levels where the law says 31),
 *      and colors 35 leaves 28 red levels where colors 32 leaves 32: a "finer"
 *      posterise that is coarser than the one before it. The LUT is the identity -
 *      the whole effect a no-op - at 43 scattered settings at dither 0 (63, 64,
 *      96, 125..129, 160, 161, then on through 255), and 32 is not one of them:
 *      red and blue have folded away by then but green still maps its 64 codes
 *      onto 33 levels. So the honest range for authored art is the low one, 2..16,
 *      which is both what a QVGA ramp can show and what the n+1 law still
 *      describes.
 *   3. `colors` is a divisor, so copying the maths per pixel would need a
 *      variable divide, and ARMv5TE has no hardware one. The level mapping is
 *      therefore resolved once into channel LUTs - one set per parity - and the
 *      rectangle loop only indexes and shifts. The parity is an argument of
 *      vxpe_posterize_color and an internal term of vxpe_posterize_rect, not a
 *      field: it is a property of the pixel being drawn, not of the effect.
 *
 * The destination grid does not make the dither invisible at fine settings, which
 * is what the band aliasing above would have suggested. At the shader's maximum
 * offset the two parity halves agree on red and blue at only 19 of the 255
 * settings (64, 96, 128, 160, 161, 164, 192..197, 224..230) and on green at only
 * 3 (128, 192, 193): a level step narrower than the channel still alternates,
 * because the +/- offset moves the rounding tie rather than the band index. The
 * LUTs still fill both halves at every setting - a caller that changes `colors` at
 * runtime must not have to reason about that - and the alternation is normally on
 * screen, so the dithered path earns its cost.
 *
 * Unlike VxpeColorGrade565, whose LUTs hold the colour field already shifted
 * into its RGB565 position, these LUTs hold plain 5- and 6-bit channel codes.
 * That keeps both parity halves inside 256 bytes - one half would cost 128 -
 * and moves three barrel-shifter shifts to the draw loop, where on ARMv5TE they
 * are single-cycle against the loads that dominate the row.
 *
 * The gradient map reaches a frame three ways, because an indexed asset has three
 * different things to recolour: vxpe2d_gradient_map_rect rewrites an RGB565
 * surface, vxpe_pal_gradient_map_palette rewrites a palette and leaves its index
 * plane alone, and vxpe_pal_gradient_map_rect rewrites the plane of an indexed
 * sprite through a LUT resolved once against a ramp (VxpeRamp2D) - the form
 * Pixelorama's own Gradient Map has no equivalent of, since the editor always
 * works on composited pixels. The last two share the band law and the luma; only
 * the storage differs, and the comments below give the measured cost of each.
 *
 * Allocation-free, no floating point, usable from the default C game template.
 */
#pragma once

#include <stdint.h>

#include "graphics/VxpPalette2D.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Rec.709 luma of an RGB565 colour, in 0..255. The channels are widened to
 * 0..255 first, exactly as the shader's 0..1 floats do, then weighted by
 * (55, 183, 18)/256. Those are the nearest integers to 0.2126, 0.7152 and
 * 0.0722 scaled by 256 (54.43, 183.09, 18.48) that still sum to 256, which is
 * what makes the shift exact: white maps to 255 and black to 0 with no second
 * clamp. The alternative reading of the shader - sum 255, then >>8 - lands on
 * 254 for white, because 255*255/256 is not an integer, and a gradient map built
 * from that luma silently drops its brightest ramp entry.
 *
 * Q8 rather than the usual Q16 luma triple keeps every product inside 16 bits
 * (183*255 = 46665, sum 65280), so the accumulator stays a register pair instead
 * of forcing 32-bit multiplies on a Thumb core.
 *
 * This is not the (max + min) / 2 lightness VxpPalette2D's HLS model uses; the
 * editor uses that for hue rotation and this for gradient maps, and unifying the
 * two would move one of them off the reference.
 */
uint8_t vxpe_luma709_565(uint16_t color565);

/*
 * A gradient map: an artist-authored ramp of exact colours, dark luma first.
 * `ramp` is read-only for the life of the call, so it normally points at rodata
 * and costs nothing to pass.
 */
typedef struct VxpeGradientMap2D {
    const uint16_t* ramp; /* count colours, RGB565, darkest at index 0 */
    uint8_t count;        /* 1..255; 0 makes every operation a no-op */
} VxpeGradientMap2D;

/* The texel GradientMap.gdshaderinc:14 picks for this luma: floor of
 * (luma/255) * count, clamped to the ramp's last entry the way repeat_disable
 * clamps the coordinate. count 0 yields 0 so a caller cannot index nothing. */
uint8_t vxpe_gradient_map_index(uint8_t luma, uint8_t count);

/*
 * Replace every pixel of a clipped rectangle with the ramp colour at its luma.
 * The rectangle is clipped, never wrapped. Alpha has no destination on an opaque
 * RGB565 framebuffer, so the shader's `output.a *= gradient_color.a` (line 16)
 * is the one part of the effect that cannot be ported; a ramp entry's colour is
 * used at full strength.
 *
 * The name follows the core's framebuffer prefix (vxpe2d_blend_rect,
 * vxpe2d_fill_rect_dithered) rather than VxpColorGrade's, because this operation
 * writes a surface; the palette form below keeps vxpe_pal_.
 */
void vxpe2d_gradient_map_rect(uint16_t* fb, int fb_w, int fb_h,
                              int x, int y, int w, int h,
                              const VxpeGradientMap2D* map);

/*
 * The same remap applied to a palette instead of a surface: a gradient map is a
 * function of luma alone, so an indexed asset only needs one lookup per entry
 * rather than one per pixel, and the index plane is left untouched. Entries past
 * the source count are not written. Returns the number of colours remapped, or 0
 * for an empty palette or map.
 */
int vxpe_pal_gradient_map_palette(VxpePalette2D* out, const VxpePalette2D* src,
                                  const VxpeGradientMap2D* map);

/*
 * Build a ramp of `n` colours by interpolating between `keys`, which is the
 * engine-side form of the editor's GradientTexture resource. The split mirrors
 * src/Shaders/Effects/Gradient.gdshaderinc: that file samples an interpolated
 * `gradient_texture` at line 154, while its dithered branch samples
 * `gradient_texture_no_interpolation` at lines 134-135 and mixes only between the
 * two bracketing entries. Interpolating in RGB565 is per channel, so a key pair
 * can pass through a desaturated midpoint the way a screen-space gradient does.
 * Returns n, or 0 for invalid arguments.
 */
int vxpe_gradient_ramp_from_keys(uint16_t* out, int n, const uint16_t* keys,
                                 int key_count);

/*
 * The indexed form of the gradient map: the ramp is an existing VxpeRamp2D and
 * the output is an index, not a colour.
 *
 * The two forms answer two different questions and both are things an artist
 * does with this effect:
 *
 *   - vxpe_pal_gradient_map_palette() rewrites the palette and leaves the plane
 *     alone. The result keeps every index it had, so the ramp can be any colour
 *     at all - it is not constrained to the destination palette, because the
 *     palette *is* the output. Good for re-skinning one asset.
 *   - vxpe_pal_gradient_map_rect() rewrites the plane. The ramp colour a pixel
 *     lands on has to exist in the destination palette, so it is snapped with
 *     vxpe_pal_index() - the same luma-weighted nearest search the palette lock
 *     runs. Good for folding an asset onto a shared sheet palette, which is where
 *     an off-ramp colour would cost an entry.
 *
 * Because the effect is a function of the index alone - at
 * VXPE_PALETTE_MAX distinct inputs - the whole mapping resolves once at init into
 * a 32-entry byte LUT, and the plane loop is a load, a table read and a store.
 * That is the same reason VxpePosterize2D pre-computes its channel rows: Pixelorama
 * evaluates this per pixel in a shader, on a GPU, with a float divide; a Thumb core
 * has neither, and does not need them once the answer is 32 bytes wide.
 *
 * `ramp` is the VxpeRamp2D interpolated by vxpe_pal_ramp() from `base565`, kept in
 * the struct so a caller can see what the map actually sampled instead of
 * re-deriving it. Sampled by *position*, exactly as the editor's sampler does:
 * index 0 is the val_start end whatever its brightness works out to, so an
 * inverted ramp (val_start > val_end) is a duotone negative rather than an error.
 *
 * Position order is only *approximately* luma order, and the size of the error is
 * measured rather than assumed (tmp/pg_probe2.cpp over all 65536 base colours with
 * vxpe_pal_ramp_default()'s preset): the ramp's own Rec.709 luma steps backwards
 * somewhere for 722 bases at 8 steps (worst 2 adjacent pairs), 2270 at 16 and
 * 10096 at 32 (worst 6). That is the saturation drift, not a bug in the luma:
 * VxpeRamp2D interpolates HLS lightness while GradientMap.gdshaderinc:13 weighs
 * RGB, and the two disagree on chromatic colours. It costs a gradient map one
 * neighbour swap on about 1% of bases at 8 steps, which is why the effect is
 * exposed as a ramp sample rather than as a promise that ramp[k] is darker than
 * ramp[k+1]. At 32 steps 2868 bases also hold two adjacent ramp entries that are
 * the same RGB565 colour, which is the ramp running out of code space, not this
 * map.
 *
 * `transparent` names the index the plane uses for its hole and pins that LUT
 * entry to itself, because a transparent pixel has no colour to take a luma from;
 * Pixelorama's indexed format makes 0 the hole (indexed_format R8,
 * index_zero_transparent) but the core's VxpeSpritePal carries the choice per
 * sprite, so it stays a parameter. Pass VXPE_PAL_GRADIENT_NO_TRANSPARENT to map
 * every entry, including the hole.
 *
 * Entries at or past src->count, and any index byte at or past
 * VXPE_PALETTE_MAX, are unresolved and pass through unchanged: a plane with stale
 * or out-of-palette bytes comes back recognisable instead of silently recoloured.
 * init pre-seeds the whole LUT with identity for that reason, so a zeroed struct
 * is never what the plane loop reads.
 *
 * The LUT is 256 wide, not 32, because the plane is. Upstream's indexed format is
 * R8 with max index 255 (indexed_format, indexed_max_index), so a byte read off a
 * sprite is legal at 200 even though no palette has that many entries - and a
 * 32-entry table indexed by such a byte is an out-of-bounds read on the pixel that
 * happens first, not on the setting that is wrong. A full table costs 224 bytes
 * and takes the range test out of the inner loop, which is the only reason the
 * plane loop is three instructions.
 */
#define VXPE_PAL_GRADIENT_NO_TRANSPARENT 0xFFu

typedef struct VxpePalGradientMap {
    uint8_t index_of[256];     /* source index byte -> destination index byte */
    uint16_t ramp[VXPE_PALETTE_MAX]; /* the built ramp; entries past ramp_count
                                        * hold 0 */
    uint8_t src_count;    /* entries of index_of that were mapped */
    uint8_t ramp_count;   /* ramp entries actually built */
    uint8_t dst_count;    /* destination palette entries used */
    uint8_t transparent;  /* pinned entry, or the 0xFF sentinel */
} VxpePalGradientMap;

/* Builds the ramp, then the LUT. `ramp_count` is clamped to
 * VXPE_PALETTE_MAX the way vxpe_pal_ramp() clamps it. Returns 1 on success and
 * zeroes *fx first either way, so a rejected call leaves a defined identity LUT
 * rather than the caller's stack bytes. */
int vxpe_pal_gradient_map_init(VxpePalGradientMap* fx, const VxpePalette2D* src,
                               const VxpePalette2D* dst, uint16_t base565,
                               const VxpeRamp2D* ramp_cfg, int ramp_count,
                               int transparent);

/* One index byte through the map. Every byte 0..255 is a defined input; the ones
 * init could not resolve answer with themselves. */
uint8_t vxpe_pal_gradient_map_index(const VxpePalGradientMap* fx, uint8_t index);

/*
 * Maps a clipped [x, y, w, h] window of an index plane through the LUT. src and
 * dst may be the same pointer and the same stride - in-place is the common call,
 * since every byte is read once and written once and no byte feeds another.
 * `stride` is in bytes and 0 means the plane's width, as in VxpeSpritePal.
 * Nothing is drawn where the window misses the plane, and a negative origin
 * clips rather than wrapping.
 */
void vxpe_pal_gradient_map_rect(const uint8_t* src, uint8_t* dst, int width,
                                int height, int stride, int x, int y, int w,
                                int h, const VxpePalGradientMap* fx);

/*
 * Posterize with the shader's 2x2 ordered offset. The two LUT halves are the
 * `+dither_intensity` and `-dither_intensity` rows of Posterize.gdshaderinc:21-27
 * resolved for every channel value, so the draw loop indexes one of them by
 * (x + y) & 1 and divides nothing. `dither_q8` is 2 * dither_intensity in Q8:
 * 0 is plain posterising and 256 is the shader's maximum of 0.5.
 *
 * [0] is the minus-offset half, used on even parity, [1] the plus-offset half
 * used on odd parity - the same assignment the shader's `c` and `1.0 - c`
 * multipliers make. 256 bytes of LUT, so build once per level change and reuse
 * it, the same way VxpeColorGrade565 is used.
 *
 * Both ends clamp. At the top, v = 1.0 with the plus offset rounds
 * `colors` + 0.5 up to `colors` + 1, which the shader divides by `colors` to get
 * above white; at the bottom, v = 0.0 with the minus offset reaches -0.5. Neither
 * survives the round trip here, because the output is a 5- or 6-bit channel code:
 * the clamp is what a float-to-byte store does on the editor side.
 *
 * A `colors` outside 1..255 is a misuse, not a runtime error worth a device-side
 * branch, so init reports it and leaves the struct zeroed.
 */
typedef struct VxpePosterize2D {
    uint8_t r[2][32];  /* [parity][source 5-bit red code] -> destination code */
    uint8_t g[2][64];
    uint8_t b[2][32];
    uint8_t colors;    /* the uniform, i.e. levels - 1 as a divisor */
    /* 0..256, so the field is uint16_t for the same reason VxpeRamp2D's
     * saturation multipliers are: 256 is the shader's maximum offset, and a byte
     * would silently wrap it to 0 and turn a dithered posterise into a plain one. */
    uint16_t dither_q8;
} VxpePosterize2D;

/* Fills both LUT halves. Returns 1 on success, 0 with *fx zeroed otherwise. */
int vxpe_posterize_init(VxpePosterize2D* fx, int colors, int dither_q8);

/* One colour through the posteriser. `parity` is (x + y) & 1 in absolute screen
 * coordinates, matching a + (floor(mod(x,2)) + floor(mod(y,2))) mod 2; any odd
 * value selects the plus-offset half, the same as the shader's `c`. */
uint16_t vxpe_posterize_color(const VxpePosterize2D* fx, uint16_t color,
                              int parity);

/* Clipped in-place rectangle. The phase keys on screen coordinates, so a
 * posterised sprite stays on the same 2x2 lattice as a posterised background
 * drawn under it. */
void vxpe_posterize_rect(uint16_t* fb, int fb_w, int fb_h,
                         int x, int y, int w, int h, const VxpePosterize2D* fx);

#ifdef __cplusplus
} /* extern "C" */
#endif
