/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * VxpPosterize2D: photo-to-pixel-art posterize pass for the RGB565 core.
 *
 * The target look is the "lost memories" class of scene: a real image flattened
 * into a handful of flat-colour regions (walls, sky, foliage masses) whose
 * gradients survive as Bayer texture instead of off-ramp blends. Three stages,
 * all integer, all caller-owned memory:
 *
 *   1. grade    - contrast around mid-luma plus a saturation multiplier, routed
 *                 through the core's single HLS model so no second colour space
 *                 enters the frame (two models drift, like two dither matrices).
 *   2. smooth   - range-weighted box filter: a window pixel contributes only
 *                 while it stays within a luma distance of the centre, so flat
 *                 regions merge and hard boundaries keep their position. This
 *                 is what turns photographic texture into the flat masses the
 *                 video look is made of.
 *   3. quantize - a median-cut palette (VXPE_PALETTE_MAX entries, luma-weighted
 *                 metric shared with vxpe_pal_index) plus a perturb-then-snap
 *                 Bayer lock: each pixel is offset by the shared 8x8 matrix
 *                 BEFORE nearest-palette lookup, so a sky gradient renders as
 *                 ordered texture inside the palette instead of banding.
 *
 * C-compatible, no floating point, no allocation: the caller owns every buffer
 * and the sample scratch. Intended as a load-time / editor pass; on a 240x320
 * frame the smooth stage is the expensive one (windowed, ~25 ops per pixel).
 */
#pragma once

#include <stdint.h>

#include "graphics/VxpPalette2D.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Grid samples used by the median cut. 4096 samples describe a 240x320 frame
 * well enough for palette selection (the community work the palette ceiling
 * comes from tops out at 32 colours) and keep the scratch under 8.5 KB. */
#define VXPE_PO_SAMPLES_MAX 4096

typedef struct VxpePosterScratch {
    uint16_t sample[VXPE_PO_SAMPLES_MAX];
    uint16_t count;
} VxpePosterScratch;

typedef struct VxpePosterizeOpts {
    uint8_t smooth_radius;      /* 0..3, 0 disables the smooth stage */
    uint8_t smooth_range;       /* luma distance a window pixel may differ before it drops out (0..255) */
    uint16_t sat_q8;            /* saturation multiplier, 256 = unchanged */
    uint16_t contrast_q8;       /* contrast around luma 128, 256 = unchanged */
    uint8_t dither_strength_q8; /* Bayer perturb amplitude before the snap, 0 = hard posterize */
    uint8_t palette_max;        /* median-cut ceiling, clamped to VXPE_PALETTE_MAX */
    uint8_t extract_palette;    /* 1 = rebuild *palette from this frame, 0 = reuse it */
    uint8_t grade;              /* 1 = apply sat/contrast, 0 = leave colours untouched */
} VxpePosterizeOpts;

/* Defaults tuned on synthetic photo-like scenes: r=2 range-24 smoothing, a mild
 * +15% saturation / +12% contrast grade, dither at 5/8 amplitude, 24 colours
 * (the measured community median is 20, ceiling 32). */
void vxpe_po_opts_default(VxpePosterizeOpts* opts);

/* Stage 1. Grade every pixel in place through vxpe_pal_hls / from_hls. */
void vxpe_po_grade(uint16_t* fb, int w, int h, const VxpePosterizeOpts* opts);

/* Stage 2. Range-weighted box smooth, src -> dst (dst may alias src only when
 * radius == 0; otherwise the caller supplies a w*h scratch). */
void vxpe_po_smooth(const uint16_t* src, uint16_t* dst, int w, int h,
                    int radius, uint8_t range);

/* Stage 3a. Median-cut palette from a grid sample of the frame. Writes at most
 * min(palette_max, VXPE_PALETTE_MAX) entries and returns the count. The scratch
 * is caller-owned working memory; nothing persists between calls. */
int vxpe_po_extract_palette(VxpePalette2D* out, const uint16_t* fb, int w, int h,
                            int palette_max, VxpePosterScratch* scratch);

/* Stage 3b. One-pixel palette lock with the perturb-then-snap trick: the shared
 * vxpe_bayer8 phase shifts the colour before vxpe_pal_index_cached picks the
 * entry, so an in-between colour lands on different palette entries across the
 * matrix instead of everywhere-nearest. strength_q8 = 0 degenerates to the
 * plain nearest lock. */
uint16_t vxpe_po_snap_dither(const VxpePalette2D* palette, VxpePalCache* cache,
                             uint16_t color565, int x, int y,
                             uint8_t strength_q8);

/* Whole-frame lock with the cached snap. */
void vxpe_po_lock_frame(const VxpePalette2D* palette, VxpePalCache* cache,
                        uint16_t* fb, int w, int h, uint8_t strength_q8);

/* Full pipeline: grade -> smooth (needs temp, w*h) -> extract -> lock. Pass
 * temp = NULL only when opts->smooth_radius == 0. palette_out receives the
 * extracted palette when extract_palette is set; cache must be reset by the
 * caller whenever the palette changes. */
void vxpe_po_frame(uint16_t* fb, uint16_t* temp, int w, int h,
                   const VxpePosterizeOpts* opts,
                   VxpePalette2D* palette_out, VxpePalCache* cache);

#ifdef __cplusplus
} /* extern "C" */
#endif
