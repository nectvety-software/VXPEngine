/*
 * C99 gate for the sub-pixel draw quantiser: the walker is the type a game
 * template holds per entity, so it has to work with plain C struct usage, and
 * the rounding has to agree with the C++ regression to the unit.
 */
#include "graphics/VxpSubpix2D.h"

#include <stddef.h>

int main(void) {
    VxpeSpxWalker w;

    if (vxpe_spx_round_q8(253) != 1) return 1;
    if (vxpe_spx_floor_q8(253) != 0) return 2;
    if (vxpe_spx_round_q8(128) != 1) return 3;
    if (vxpe_spx_round_q8(-129) != -1) return 4;
    if (vxpe_spx_screen_q8(384, 127) != 1) return 5;
    if (vxpe_spx_screen_q8(512, 256) != 1) return 6;

    vxpe_spx_walk_init(&w, 0, 37);
    {
        int i;
        for (i = 0; i < 1000; ++i) {
            if (vxpe_spx_walk_tick(&w) != vxpe_spx_round_q8((i + 1) * 37)) return 7;
        }
    }
    if (vxpe_spx_walk_shown(&w) != 145) return 8;

    vxpe_spx_walk_set_vel(&w, 0);
    if (vxpe_spx_walk_tick(&w) != 145) return 9;
    if (vxpe_spx_walk_shift(&w, 300) != 146) return 10;
    if (vxpe_spx_walk_settle(&w) != 146) return 11;
    if (w.pos_q8 != (146 << 8)) return 12;
    vxpe_spx_walk_place(&w, -3);
    if (vxpe_spx_walk_shown(&w) != -3) return 13;
    if (w.pos_q8 != -768) return 14;

    /* Argument guards must not fault from C either. */
    vxpe_spx_walk_init(NULL, 0, 0);
    vxpe_spx_walk_set_vel(NULL, 0);
    if (vxpe_spx_walk_tick(NULL) != 0) return 15;
    if (vxpe_spx_walk_shift(NULL, 10) != 0) return 16;
    if (vxpe_spx_walk_settle(NULL) != 0) return 17;
    if (vxpe_spx_walk_shown(NULL) != 0) return 18;

    return 0;
}
