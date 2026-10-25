/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * VxpSubpix2D implementation. Only the walker is compiled: the three Q8.8
 * conversions live in the header as static inline, so a game that wants the
 * rounding does not have to add another object file to its source list. No heap,
 * no floating point, no division - the rounding is a shift plus a masked
 * compare, which keeps the draw path off __aeabi_uidivmod on ARMv5TE.
 */
#include "graphics/VxpSubpix2D.h"

#include <stddef.h>

extern "C" {

void vxpe_spx_walk_init(VxpeSpxWalker* w, int start_px, int32_t vel_q8) {
    if (w == nullptr) return;
    w->pos_q8 = static_cast<int32_t>(start_px) << 8;
    w->vel_q8 = vel_q8;
    w->shown = start_px;
}

void vxpe_spx_walk_set_vel(VxpeSpxWalker* w, int32_t vel_q8) {
    if (w == nullptr) return;
    w->vel_q8 = vel_q8;
}

int vxpe_spx_walk_tick(VxpeSpxWalker* w) {
    if (w == nullptr) return 0;
    w->pos_q8 += w->vel_q8;
    w->shown = vxpe_spx_round_q8(w->pos_q8);
    return w->shown;
}

int vxpe_spx_walk_shift(VxpeSpxWalker* w, int32_t delta_q8) {
    if (w == nullptr) return 0;
    w->pos_q8 += delta_q8;
    w->shown = vxpe_spx_round_q8(w->pos_q8);
    return w->shown;
}

int vxpe_spx_walk_settle(VxpeSpxWalker* w) {
    if (w == nullptr) return 0;
    /* Re-quantise the exact position to the pixel already on screen: the drawn
     * result does not change this frame, so settling is free of the one-pixel
     * hop a naive truncation would cause. */
    w->shown = vxpe_spx_round_q8(w->pos_q8);
    w->pos_q8 = static_cast<int32_t>(w->shown) << 8;
    return w->shown;
}

void vxpe_spx_walk_place(VxpeSpxWalker* w, int px) {
    if (w == nullptr) return;
    w->pos_q8 = static_cast<int32_t>(px) << 8;
    w->shown = px;
}

int vxpe_spx_walk_shown(const VxpeSpxWalker* w) {
    return w == nullptr ? 0 : w->shown;
}

}  /* extern "C" */
