/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * VxpSubpix2D: turning sub-pixel motion into whole pixels the way pixel art
 * needs it.
 *
 * The physics core already works in Q8.8 - a body at 92 px/s on a 30 fps tick
 * advances 785 units, which is 3.07 px, and the collision box deliberately
 * rounds that to whole tiles. Presentation has a different problem. Every
 * action2d draw site did `x_q8 >> 8`, which floors: a sprite sitting at
 * 0.99 px is drawn at 0, one at 1.01 px at 1, so the rendered position is
 * systematically half a pixel behind the true one, and a slow walk
 * (0.3 px/tick) advances in bursts - four ticks frozen, then a two-pixel jump -
 * because truncation throws the carry away instead of paying it out evenly.
 *
 * This module keeps the exact position and hands out only whole destination
 * pixels, so a sprite silhouette never lands between pixels. Pixel art cannot
 * blur a half-covered pixel; it has to choose one, and the choice has to be
 * consistent and non-drifting. That is all this does.
 *
 * C-compatible, allocation-free, integer-only.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * The three conversions are header-inline on purpose: every sample tree compiles
 * its own list of core sources, and a rounding helper that pulled in an extra
 * object file would break builds that only want the quantiser. The walker below
 * is the only symbol a game has to link.
 */

/* Q8.8 -> whole pixels, rounded. Half-up on both sides of zero, which is one
 * shift and one masked compare on ARMv5TE and keeps a symmetric walk symmetric. */
static inline int vxpe_spx_round_q8(int32_t v_q8) {
    /* v + 128 would overflow a large position, so the carry is added to the
     * quotient instead. On two's complement the low byte of a negative value is
     * still its distance from the floor, so this rounds half-up either way. */
    const int32_t frac = v_q8 & 0xFF;
    return (int)((v_q8 >> 8) + (frac >= 128 ? 1 : 0));
}

/* Q8.8 -> whole pixels, floored. Correct for a collision box, wrong for a blit:
 * it biases every sprite down and left by half a pixel. */
static inline int vxpe_spx_floor_q8(int32_t v_q8) {
    return (int)(v_q8 >> 8);
}

/*
 * Screen position of a fractional world point against a fractional view
 * origin, rounded once after the subtraction. Rounding the two operands
 * separately can be a whole pixel out - world and camera each carry their own
 * half-pixel bias and there is no reason for the two to cancel - so a smooth
 * camera plus a crisp sprite needs this, not round(a) - round(b).
 */
static inline int vxpe_spx_screen_q8(int32_t world_q8, int32_t origin_q8) {
    return vxpe_spx_round_q8(world_q8 - origin_q8);
}

/*
 * Sub-pixel walker: an exact fractional position advanced by a fractional
 * velocity, handing out the whole pixel to draw at. The position never loses
 * carry, so n ticks land within one pixel of n*vel; the rounding keeps the
 * steps as evenly spaced as a whole-pixel output can be, which is what makes
 * a 0.3 px/tick scroll read as motion rather than a stutter.
 */
typedef struct VxpeSpxWalker {
    int32_t pos_q8;  /* exact position; the truth the shown pixel approximates */
    int32_t vel_q8;  /* signed advance per tick, Q8.8 px/tick */
    int32_t shown;   /* last whole pixel handed out */
} VxpeSpxWalker;

void vxpe_spx_walk_init(VxpeSpxWalker* w, int start_px, int32_t vel_q8);

/* Change speed without disturbing the accumulated fraction: a body easing from
 * a run to a walk must not teleport by the leftover carry. */
void vxpe_spx_walk_set_vel(VxpeSpxWalker* w, int32_t vel_q8);

/* Advance one tick and return the whole pixel to draw at. */
int vxpe_spx_walk_tick(VxpeSpxWalker* w);

/* Add an instantaneous displacement (a jump apex, a knockback) and return the
 * whole pixel. Keeps the fraction, unlike vxpe_spx_walk_place. */
int vxpe_spx_walk_shift(VxpeSpxWalker* w, int32_t delta_q8);

/*
 * Freeze at a whole pixel: drop the fraction so pos_q8 becomes exactly the
 * pixel being drawn. Pixel art needs this on contact - a character standing on
 * a tile ledge should not hold 0.6 px of air beneath it, because the next
 * frame's rounding can pull it a pixel down and the idle animation bobs.
 */
int vxpe_spx_walk_settle(VxpeSpxWalker* w);

/* Teleport to a whole pixel, clearing the fraction. */
void vxpe_spx_walk_place(VxpeSpxWalker* w, int px);

/* The whole pixel the walker currently draws at, without advancing. */
int vxpe_spx_walk_shown(const VxpeSpxWalker* w);

#ifdef __cplusplus
} /* extern "C" */
#endif
