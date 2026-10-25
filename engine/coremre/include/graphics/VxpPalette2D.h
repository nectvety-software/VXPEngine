/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * VxpPalette2D: indexed-colour pixel-art layer for the RGB565 core.
 *
 * Pixel Joint practice is a measured constraint, not a style preference. Over
 * the ten newest full-size front-page pieces sampled on 2026-10-22 the median
 * palette is 20 colours, all ten stay at or under 32, and the ten most frequent
 * colours already cover 92.8% of the pixels
 * (reports/pixeljoint-survey/survey.json, re-run with
 * reports/harness_pixeljoint_survey.py). RGB565 direct blitting throws that
 * control away - one additive light pass invents off-ramp colours the artist
 * never picked. This module keeps the art in its palette at runtime: 1 byte per
 * pixel indexed sprites, a palette-lock post-pass, Bayer-thresholded palette
 * dithering and hue-shifted ramps built with integer math only.
 *
 * C-compatible, allocation-free, no floating point in the hot paths.
 */
#pragma once

#include <stdint.h>

#include "graphics/VxpRender2D.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 32 entries: the ceiling the sampled community work respects, and the size of
 * a 5-bit index plane. */
#define VXPE_PALETTE_MAX 32

/* Direct-mapped nearest-colour cache. A locked 240x320 rectangle touches far
 * fewer than 65536 distinct colours - real sprites repeat a couple of dozen -
 * so one probe per pixel beats a 32-entry scan once the art is on screen.
 * 256 slots keeps it inside one page of the MRE data segment. */
#define VXPE_PALCACHE_SLOTS 256

typedef struct VxpePalette2D {
    uint16_t color[VXPE_PALETTE_MAX];
    uint8_t count;
} VxpePalette2D;

typedef struct VxpePalCache {
    uint16_t tag[VXPE_PALCACHE_SLOTS];
    uint8_t index[VXPE_PALCACHE_SLOTS];
    /* Second-nearest entry, needed by the dithered lock: the pair it alternates
     * between is the whole trick, so it has to survive the cache hit. */
    uint8_t alt[VXPE_PALCACHE_SLOTS];
    uint8_t valid[VXPE_PALCACHE_SLOTS];
} VxpePalCache;

/* Cluster-ordered Bayer matrices, values normalised to 0..15. Defined in
 * VxpRender2D.cpp and shared with the RGB565 blitter and the gradient, so every
 * dithered path in the core agrees on one screen phase - two different matrices
 * on the same frame read as noise. */
extern const uint8_t vxpe_bayer4[16];
extern const uint8_t vxpe_bayer8[64];

/*
 * Indexed sprite: one palette index per pixel, so a 16x16 frame costs 256 bytes
 * instead of 512 and one frame can be re-skinned by swapping the palette.
 * mask is an optional 1-bit MSB-first visibility mask, exactly like
 * VxpeSprite565; transparent is a second hole test applied to the index and may
 * be 0xFF to disable it.
 */
typedef struct VxpeSpritePal {
    const uint8_t* index;
    const uint8_t* mask;
    uint16_t width;
    uint16_t height;
    uint16_t stride;   /* in pixels; 0 means width */
    uint8_t transparent;
} VxpeSpritePal;

typedef struct VxpeBlitPal {
    VxpeRectI src;      /* empty rectangle means the whole sprite */
    int16_t dst_x;
    int16_t dst_y;
    uint16_t tint565;   /* 0xFFFF = neutral, applied after the palette lookup */
    uint8_t alpha;      /* 0..255; 0 draws nothing, so an opaque blit passes 255 */
    uint8_t blend;      /* VxpeBlendMode */
    uint8_t flip_x;
    uint8_t flip_y;
    uint8_t dither;     /* 1 = Bayer-threshold alpha into hard pixels */
    int16_t clip_x;     /* clip_w/clip_h == 0 means full framebuffer */
    int16_t clip_y;
    uint16_t clip_w;
    uint16_t clip_h;
} VxpeBlitPal;

/*
 * Hue-drifting ramp. In the same front-page sample the chromatic colours sit at
 * mean saturation 0.48 at their darkest and 0.65 at their lightest, and the hue
 * travelled inside one colour cluster - a shaded object rather than two
 * unrelated ones - averages 42 degrees and reaches 88 in the widest piece. A
 * plain value-only ramp reads as "grey shading" next to that. Values are Q10
 * degrees (1024 = 360) and Q8 multipliers (256 = 1.0).
 */
typedef struct VxpeRamp2D {
    int16_t hue_start_q10;
    int16_t hue_end_q10;
    /* Q8 multipliers applied to the base colour's saturation, so 256 leaves it
     * unchanged and 128 halves it. The range needs 9 bits, which is why these
     * are not uint8_t: the default preset asks for 256 at the light end and a
     * truncated byte silently turns that into a grey ramp. */
    uint16_t sat_start;
    uint16_t sat_end;
    uint8_t val_start;   /* absolute luminance at the dark end, 0..255 */
    uint8_t val_end;
} VxpeRamp2D;

/* Palette construction. Adding past VXPE_PALETTE_MAX returns -1 and changes
 * nothing; duplicates are kept because an atlas index plane may rely on them. */
void vxpe_pal_reset(VxpePalette2D* palette);
int vxpe_pal_add(VxpePalette2D* palette, uint16_t color565);
int vxpe_pal_from565(VxpePalette2D* palette, const uint16_t* colors, int count);
void vxpe_pal_cache_reset(VxpePalCache* cache);

/* Nearest palette index using the same luma-weighted metric as the editor's
 * quantizer (2*dR^2 + 4*dG^2 + dB^2). Returns 0 for an empty palette. */
uint8_t vxpe_pal_index(const VxpePalette2D* palette, uint16_t color565);
uint8_t vxpe_pal_index_cached(const VxpePalette2D* palette, VxpePalCache* cache,
                              uint16_t color565);

/* Snap a clipped framebuffer rectangle onto the palette. Pass cache = NULL for
 * a one-shot lock; reuse the cache across frames when the palette is stable. */
void vxpe_pal_lock_rect(const VxpePalette2D* palette, VxpePalCache* cache,
                        uint16_t* fb, int fb_w, int fb_h,
                        int x, int y, int w, int h);

/*
 * Palette dither: instead of an off-ramp blend, a pixel that falls between two
 * palette entries alternates between them on a 4x4 Bayer threshold. This is how
 * pixel art buys a gradient back after posterizing without leaving the palette.
 */
void vxpe_pal_lock_rect_dither(const VxpePalette2D* palette, VxpePalCache* cache,
                               uint16_t* fb, int fb_w, int fb_h,
                               int x, int y, int w, int h);

/* Indexed sprite blit with clipping, flips, tint, blend and optional dither. */
void vxpe_pal_blit(uint16_t* fb, int fb_w, int fb_h,
                   const VxpeSpritePal* sprite, const VxpePalette2D* palette,
                   const VxpeBlitPal* op);

/* Re-skin helper: draw the same indexed sprite through a second palette. The
 * index plane never changes, so a hit flash, a poison tint or a team colour is
 * one palette write. */
void vxpe_pal_remap(VxpePalette2D* out, const VxpePalette2D* src,
                    const uint8_t* index_of, int count);

/* Rotate one RGB565 colour through hue/saturation/luma in integer Q10 space.
 * hue_q10 adds to the hue (1024 = full turn), sat_q8 and val_q8 scale
 * saturation and luminance (256 = unchanged). */
uint16_t vxpe_pal_shift565(uint16_t color565, int16_t hue_q10,
                           uint16_t sat_q8, uint16_t val_q8);

/*
 * The core's one HLS model, exposed so the blend module's hue/saturation/
 * colour/luminosity modes split and re-join components on exactly the same
 * definition the ramp and shift paths use. Two HLS models in one frame read as
 * colour drift, the same way two dither matrices read as noise.
 * Hue is Q10 turns (1024 = 360 degrees); saturation and luminance are 0..255
 * with luminance = (max + min) / 2.
 */
typedef struct VxpeHls {
    int16_t h_q10;
    uint8_t s;
    uint8_t l;
} VxpeHls;

void vxpe_pal_hls(uint16_t color565, VxpeHls* out);
uint16_t vxpe_pal_from_hls(const VxpeHls* hls);

/* Build an n-step ramp (n <= VXPE_PALETTE_MAX) from one base colour. Returns the
 * number of steps written, or 0 for invalid arguments. */
int vxpe_pal_ramp(uint16_t* out, int n, uint16_t base565, const VxpeRamp2D* cfg);

/* Ramp preset matching the measured front-page drift. */
void vxpe_pal_ramp_default(VxpeRamp2D* cfg);

#ifdef __cplusplus
} /* extern "C" */
#endif
