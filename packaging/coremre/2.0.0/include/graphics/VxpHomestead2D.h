/*
 * VxpHomestead2D - living-scene readability helpers for MRE/VXP.
 *
 * Three families that village/life-sim scenes keep re-implementing in the game
 * layer: water with a readable surface and float, crop growth with a visible
 * stage and watering cue, and cooking-station heat with flame, steam and a
 * doneness arc. Integer math only, no allocation, C99-compatible.
 *
 * The routines draw straight into an RGB565 framebuffer. They do not own game
 * state: the caller passes time, planting elapsed, batch progress and colours.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------------- */
/* Water: pond surface, float bobbing, ripple rings, rod-to-float line.       */
/* ------------------------------------------------------------------------- */

typedef struct VxpeWaterStyle565 {
    uint16_t shallow_color;
    uint16_t mid_color;
    uint16_t deep_color;
    uint16_t glint_color;
    uint16_t wavelength_px;
    uint8_t amplitude_px;
    uint8_t depth_px;      /* vertical span of the colour gradient */
    uint8_t glint_alpha;   /* 0 disables surface glints */
} VxpeWaterStyle565;

/*
 * Vertical surface offset in pixels for one column, in [-amplitude, amplitude].
 * Two integer sine terms from VxpFixedQ14; deterministic for the same inputs.
 */
int vxpe2d_water_wave_y(
    int x,
    unsigned time_ms,
    int wavelength_px,
    int amplitude_px);

/* Height of a floating object at x, using the same wave as the water band. */
int vxpe2d_water_float_y(
    int base_y,
    int x,
    unsigned time_ms,
    int wavelength_px,
    int amplitude_px);

/*
 * Filled water rectangle x/y/w/h. The surface undulates around y; the bottom
 * is split into shallow/mid/deep bands, and crest pixels receive glints.
 */
void vxpe2d_water_band(
    uint16_t* fb,
    int fb_w,
    int fb_h,
    int x,
    int y,
    int w,
    int h,
    unsigned time_ms,
    const VxpeWaterStyle565* style);

/* Elliptical ripple ring, for a float seen slightly from above. */
void vxpe2d_water_ring(
    uint16_t* fb,
    int fb_w,
    int fb_h,
    int cx,
    int cy,
    int rx,
    int ry,
    int thickness,
    uint16_t color,
    uint8_t alpha);

/*
 * Rod tip to float line with a parabolic sag. sag_px = 0 draws the taut line
 * used on a bite; positive values relax it during the wait.
 */
void vxpe2d_water_rod_line(
    uint16_t* fb,
    int fb_w,
    int fb_h,
    int tip_x,
    int tip_y,
    int float_x,
    int float_y,
    int sag_px,
    uint16_t color,
    uint8_t alpha);

/* ------------------------------------------------------------------------- */
/* Growth: one clock for mesh, countdown and harvest button.                 */
/* ------------------------------------------------------------------------- */

typedef struct VxpeGrowClock {
    uint32_t elapsed_ms;      /* since sowing */
    uint16_t cycle_ms;        /* base duration; 0 treated as 1 */
    uint16_t watered_at_ms;   /* offset since sowing, valid when watered != 0 */
    uint8_t watered;          /* 0/1: one watering speeds the remaining work 25% */
} VxpeGrowClock;

/*
 * Growth progress 0..255. Watering multiplies only the time after
 * watered_at_ms by 5/4, so the visible size stays continuous at the watering
 * moment: 55 s cycle watered at 15 s is ripe at 47 s.
 */
uint8_t vxpe2d_grow_progress(const VxpeGrowClock* clock);

/* Map progress to a stage index in [0, stages-1]. */
uint8_t vxpe2d_grow_stage(uint8_t progress, uint8_t stages);

/*
 * RGB565 multiplier for a crop sprite: darker when young, warmer near ripe,
 * with a deterministic per-cell offset so a bed does not read as one flat
 * colour. Multiply the sprite pixel with vxpe2d_tint565().
 */
uint16_t vxpe2d_grow_tint(uint8_t progress, uint8_t cell_seed);

/* Water sheen that fades out over 1500 ms after watering. */
void vxpe2d_grow_wet_flash(
    uint16_t* fb,
    int fb_w,
    int fb_h,
    int x,
    int y,
    int w,
    int h,
    uint16_t age_ms,
    uint16_t color);

/* Pulsing inset border once progress is ripe (>= 240); no-op earlier. */
void vxpe2d_grow_ripe_pulse(
    uint16_t* fb,
    int fb_w,
    int fb_h,
    int x,
    int y,
    int w,
    int h,
    uint8_t progress,
    unsigned time_ms,
    uint16_t color);

/* ------------------------------------------------------------------------- */
/* Heat: campfire flame, rising steam, browning and a doneness arc.          */
/* ------------------------------------------------------------------------- */

typedef struct VxpeHeatStyle565 {
    uint16_t outer_color;
    uint16_t mid_color;
    uint16_t core_color;
} VxpeHeatStyle565;

/*
 * Flame drawn upward from base_y with the given height and base half-width.
 * intensity scales the coverage; 0 draws nothing. Sway and width flicker are
 * driven by time_ms only, so two machines render the same frame.
 */
void vxpe2d_heat_flame(
    uint16_t* fb,
    int fb_w,
    int fb_h,
    int cx,
    int base_y,
    int height,
    int half_width,
    unsigned time_ms,
    uint8_t intensity,
    const VxpeHeatStyle565* style);

/* Three wisps rising rise_px above (cx, y), fading as they climb. */
void vxpe2d_heat_steam(
    uint16_t* fb,
    int fb_w,
    int fb_h,
    int cx,
    int y,
    int rise_px,
    unsigned time_ms,
    uint8_t alpha,
    uint16_t color);

/* Integer blend raw -> cooked; doneness 0 = raw, 255 = fully browned. */
uint16_t vxpe2d_heat_brown(uint16_t raw, uint16_t cooked, uint8_t doneness);

/* Clockwise doneness arc from 12 o'clock; progress 0..255. */
void vxpe2d_heat_progress_arc(
    uint16_t* fb,
    int fb_w,
    int fb_h,
    int cx,
    int cy,
    int radius,
    int thickness,
    uint8_t progress,
    uint16_t color);

#ifdef __cplusplus
} /* extern "C" */
#endif
