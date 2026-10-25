/*
 * VxpSubpix2D regression: the module promises one thing - a whole pixel out,
 * every frame, with no carry lost and no drift - so the assertions are exact
 * sequences, not tolerances. Where a property is about spacing (step cadence)
 * the bound is stated and measured, because "looks smooth" is the requirement.
 */
#include "graphics/VxpSubpix2D.h"

#include <cstdio>

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

int abs_i(int v) { return v < 0 ? -v : v; }

void test_round_vs_floor() {
    /* The draw path must not sit half a pixel behind the physics. This is the
     * whole reason the pair exists: floor is right for a collision box and
     * wrong for a blit. */
    check(vxpe_spx_floor_q8(253) == 0, "floor of 0.99 px is pixel 0");
    check(vxpe_spx_round_q8(253) == 1, "round of 0.99 px is pixel 1");
    check(vxpe_spx_round_q8(127) == 0, "just under half rounds down");
    check(vxpe_spx_round_q8(128) == 1, "exactly half rounds up");
    check(vxpe_spx_round_q8(255) == 1, "0.996 px rounds to 1");
    check(vxpe_spx_round_q8(256) == 1, "a whole pixel is unchanged");
    check(vxpe_spx_round_q8(-1) == 0, "minus one unit is still pixel 0");
    check(vxpe_spx_floor_q8(-1) == -1, "floor of a negative goes down, not in");
    check(vxpe_spx_round_q8(-128) == 0, "negative half rounds up toward zero");
    check(vxpe_spx_round_q8(-129) == -1, "past negative half it goes to -1");
    check(vxpe_spx_round_q8(-253) == -1, "-0.99 px is pixel -1 when rounded");
    check(vxpe_spx_floor_q8(-253) == -1, "-0.99 px floors to -1 too, it is still above -1");
    check(vxpe_spx_round_q8(-259) == -1, "-1.01 px is pixel -1 when rounded");
    check(vxpe_spx_floor_q8(-259) == -2, "-1.01 px is pixel -2 when floored");

    /* Half-up on both sides, so a sprite oscillating about a point does not
     * creep: the positive and negative halves of the sweep cancel almost
     * exactly, leaving only the single boundary pixel. */
    int creep = 0;
    for (int i = 1; i <= 256; ++i) creep += vxpe_spx_round_q8(i) + vxpe_spx_round_q8(-i);
    check(creep == 1, "a symmetric sweep creeps by at most the half-up boundary");

    /* Positions large enough that (v + 128) would overflow still round, which is
     * why the conversion adds to the quotient instead of to the value. */
    check(vxpe_spx_round_q8(0x7FFFFF00) == 0x7FFFFF, "rounding does not overflow");
    check(vxpe_spx_round_q8(0x7FFFFFFF) == 0x800000, "the top of the range carries up once");
}

void test_screen_rounds_after_subtracting() {
    /* world 1.5 px, camera 0.496 px: the truth is 1.004 px, so pixel 1.
     * Rounding each side first gives 2 - 0 = 2, a full pixel out. */
    check(vxpe_spx_screen_q8(384, 127) == 1, "the screen position rounds once");
    check(vxpe_spx_round_q8(384) - vxpe_spx_round_q8(127) == 2,
          "rounding the two operands separately really is one px out");
    check(vxpe_spx_screen_q8(512, 256) == 1, "exactly one pixel apart is one pixel");
    check(vxpe_spx_screen_q8(0, 256) == -1, "world behind the camera is negative");
    check(vxpe_spx_screen_q8(-100, 500) == -2, "negative minus positive rounds nearest");
}

void test_walk_keeps_every_unit_of_carry() {
    /* 37 units per tick is 0.1445 px: a walker that drops the remainder never
     * moves at all, and one that floors lands a pixel short. Both are checked
     * against the exact arithmetic so neither survives by luck. */
    VxpeSpxWalker w;
    vxpe_spx_walk_init(&w, 0, 37);
    bool exact = true;
    for (int i = 1; i <= 1000; ++i) {
        const int got = vxpe_spx_walk_tick(&w);
        if (got != vxpe_spx_round_q8(i * 37)) exact = false;
    }
    check(exact, "1000 ticks of 37 units match the exact rounded position");
    check(vxpe_spx_walk_shown(&w) == 145, "0.1445 px/tick covers 145 px in 1000 ticks");

    int naive = 0;
    for (int i = 0; i < 1000; ++i) naive += 37 >> 8;   /* the carry-dropping bug */
    check(naive == 0 && vxpe_spx_walk_shown(&w) == 145,
          "a walker that discards the sub-pixel remainder never leaves the origin");

    const int floored = 37000 >> 8;
    check(vxpe_spx_walk_shown(&w) - floored == 1,
          "rounding recovers the pixel a floor would have lost");

    /* Negative velocities mirror the positive ones. */
    vxpe_spx_walk_init(&w, 0, -37);
    bool mirror = true;
    for (int i = 1; i <= 1000; ++i) {
        const int got = vxpe_spx_walk_tick(&w);
        if (got != vxpe_spx_round_q8(-i * 37)) mirror = false;
    }
    check(mirror, "a reverse walk matches the exact rounded position");
    check(vxpe_spx_walk_shown(&w) == -145, "the reverse walk covers the same ground");
}

/* Run a walk and characterise when it moves: number of moves, the tick of the
 * first one and the spread of the gaps between them. */
void cadence(int32_t vel, int ticks, int* moves, int* first, int* min_gap, int* max_gap,
             int* shown, bool* over_one) {
    VxpeSpxWalker w;
    vxpe_spx_walk_init(&w, 0, vel);
    *moves = 0;
    *first = -1;
    *min_gap = ticks + 1;
    *max_gap = 0;
    *over_one = false;
    int prev = 0, prev_move = -1;
    for (int i = 1; i <= ticks; ++i) {
        const int now = vxpe_spx_walk_tick(&w);
        if (abs_i(now - prev) > 1) *over_one = true;
        if (now != prev) {
            ++*moves;
            if (*first < 0) *first = i;
            if (prev_move >= 0) {
                const int gap = i - prev_move;
                if (gap < *min_gap) *min_gap = gap;
                if (gap > *max_gap) *max_gap = gap;
            }
            prev_move = i;
        }
        prev = now;
    }
    *shown = prev;
}

void test_walk_step_cadence_is_even() {
    int moves, first, min_gap, max_gap, shown;
    bool over_one;

    /* Exactly half a pixel per tick: the sprite must step every other tick, on
     * the nose. A floor-based draw does this too, but it starts a tick late and
     * ends a whole pixel short - see the 37-unit walk above. */
    cadence(128, 300, &moves, &first, &min_gap, &max_gap, &shown, &over_one);
    check(!over_one, "a half-pixel walk never jumps more than one pixel per tick");
    check(moves == 150 && shown == 150, "0.5 px/tick moves exactly half the ticks");
    check(min_gap == 2 && max_gap == 2, "the half-pixel cadence is exactly every second tick");

    /* 85 units (0.332 px) is the awkward one: three ticks is 255 units, one
     * unit short of a pixel, so the shortfall accumulates and a step is
     * occasionally four ticks apart. Evenness means the gap never varies by
     * more than one tick - that is what reads as motion instead of stutter. */
    cadence(85, 300, &moves, &first, &min_gap, &max_gap, &shown, &over_one);
    check(!over_one, "a third-pixel walk never jumps more than one pixel per tick");
    check(first == 2, "the first step lands on the tick that crosses half a pixel");
    check(moves == 100 && shown == 100, "0.332 px/tick moves 100 times in 300 ticks");
    check(max_gap - min_gap <= 1 && min_gap == 3 && max_gap == 4,
          "the slow walk spaces its steps three or four ticks apart, never clustered");
}

void test_walk_velocity_changes_keep_the_fraction() {
    /* Easing from a run to a walk must not throw away the 2.34 px of carry, or
     * every acceleration change teleports the sprite back a fraction. */
    VxpeSpxWalker w;
    vxpe_spx_walk_init(&w, 0, 200);
    check(vxpe_spx_walk_tick(&w) == 1, "0.78 px is drawn one pixel over");
    vxpe_spx_walk_tick(&w);
    vxpe_spx_walk_tick(&w);          /* pos 600 = 2.34 px */
    check(vxpe_spx_walk_shown(&w) == 2, "three ticks of 0.78 px sit at pixel 2");
    vxpe_spx_walk_set_vel(&w, 56);
    check(vxpe_spx_walk_tick(&w) == 3, "the leftover carry still pays out after a speed change");
    check(w.pos_q8 == 656, "set_vel leaves the position alone");

    /* A shift impulse keeps the fraction too; place and settle clear it. */
    vxpe_spx_walk_init(&w, 0, 0);
    check(vxpe_spx_walk_shift(&w, 200) == 1, "a 0.78 px knockback is drawn a pixel over");
    check(vxpe_spx_walk_shift(&w, 56) == 1, "the knockback keeps its carry");
    check(w.pos_q8 == 256, "two shifts add exactly");
    check(vxpe_spx_walk_shift(&w, -256) == 0, "and undo exactly");

    vxpe_spx_walk_init(&w, 4, 100);
    vxpe_spx_walk_tick(&w);          /* pos 1124 = 4.39 px, drawn at 4 */
    const int settled = vxpe_spx_walk_settle(&w);
    check(settled == 4, "settling does not hop the sprite a pixel");
    check(w.pos_q8 == 1024, "settling drops the fraction at the pixel already drawn");
    check(abs_i(w.pos_q8 - 1124) < 256, "settling moves by less than a pixel");
    vxpe_spx_walk_set_vel(&w, 0);
    bool still = true;
    for (int i = 0; i < 8; ++i)
        if (vxpe_spx_walk_tick(&w) != settled) still = false;
    check(still, "a settled walker at rest does not bob");

    vxpe_spx_walk_place(&w, -7);
    check(vxpe_spx_walk_shown(&w) == -7, "place is instant");
    check(w.pos_q8 == -1792, "place clears the fraction");
    check(vxpe_spx_walk_tick(&w) == -7, "and the walker stays put after it");
}

void test_smooth_camera_still_draws_whole_pixels() {
    /* The pixel-art scroll: a camera gliding at 11 units/tick (0.043 px) past a
     * lamppost fixed at world x = 400. The post must stay a whole pixel, slide
     * only leftwards, never more than one pixel per tick, and end where the
     * exact arithmetic says. An integer camera would show it frozen, then
     * jumping a pixel every 24 ticks. */
    VxpeSpxWalker cam;
    vxpe_spx_walk_init(&cam, 0, 11);
    const int32_t world_q8 = 400 << 8;
    int prev = vxpe_spx_screen_q8(world_q8, cam.pos_q8);
    bool forward = true, bounded = true, consistent = true;
    for (int i = 0; i < 4000; ++i) {
        vxpe_spx_walk_tick(&cam);
        const int s = vxpe_spx_screen_q8(world_q8, cam.pos_q8);
        if (s > prev) forward = false;
        if (prev - s > 1) bounded = false;
        if (s != vxpe_spx_round_q8(world_q8 - cam.pos_q8)) consistent = false;
        prev = s;
    }
    check(forward, "a rightward camera never slides the post backwards");
    check(bounded, "the post moves at most one pixel per tick");
    check(consistent, "the post is always the rounded difference, not a rounded pair");
    check(prev == 228, "4000 ticks of 11 units scrolls exactly 172 px");
    check(cam.shown == 172, "the camera itself lands on the rounded position");
}

void test_null_arguments() {
    VxpeSpxWalker w;
    vxpe_spx_walk_init(&w, 3, 256);
    vxpe_spx_walk_init(nullptr, 0, 0);
    vxpe_spx_walk_set_vel(nullptr, 10);
    check(vxpe_spx_walk_tick(nullptr) == 0, "tick on a null walker returns 0");
    check(vxpe_spx_walk_shift(nullptr, 10) == 0, "shift on a null walker returns 0");
    check(vxpe_spx_walk_settle(nullptr) == 0, "settle on a null walker returns 0");
    check(vxpe_spx_walk_shown(nullptr) == 0, "shown on a null walker returns 0");
    check(vxpe_spx_walk_shown(&w) == 3, "the live walker is untouched");
}

}  // namespace

int main() {
    test_round_vs_floor();
    test_screen_rounds_after_subtracting();
    test_walk_keeps_every_unit_of_carry();
    test_walk_step_cadence_is_even();
    test_walk_velocity_changes_keep_the_fraction();
    test_smooth_camera_still_draws_whole_pixels();
    test_null_arguments();
    if (failures) {
        std::printf("vxpe_subpix2d_regression: %d FAILURES\n", failures);
        return 1;
    }
    std::printf("vxpe_subpix2d_regression: OK\n");
    return 0;
}
