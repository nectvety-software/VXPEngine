/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * Regression gate for VxpReplace2D - Pixelorama's per-channel tolerance test as a
 * region recolour on an RGB565 plane, a palette, and an index plane.
 *
 * Evidence: reports/pixelorama-survey/survey.json (upstream commit 4d1c3289) for
 * src/Autoload/DrawingAlgos.gd:754-764 (the four abs() terms, tol == 0 meaning
 * exact) and :329 (scale_3x's 0.196078), src/Shaders/ColorSelect.gdshader:7-17,26
 * (the same test per pixel, tolerance a 0..1 uniform), and
 * src/Tools/SelectionTools/ColorSelect.gd:4,18,22 (the 0..1 float and the 0..255
 * slider are the same number times 255).
 *
 * The expectations come from four independent places:
 *
 *   - kWiden5 and kWiden6 below are the 565 -> 8-bit mapping transcribed as
 *     literals. The core recomputes them with (code * 255 + 15) / 31 and
 *     (code * 255 + 31) / 63, so a mutated divide or rounding half shows up as a
 *     disagreement with a table rather than as a shared mistake.
 *   - the band structure. The reference collects a channel's accepted codes by
 *     scanning every one of them; the core answers with a half-open [lo, lo+n)
 *     range. Requiring the two to agree for every target code at thirteen
 *     tolerances tests the contiguity claim in the header instead of arguing it.
 *   - hand-computed numbers. Black at tolerance 100 accepts 13 red, 25 green and
 *     13 blue codes, i.e. 4225 colours of 65536; the all-max target at 50 accepts
 *     7, 13 and 7, i.e. 637; the narrowest step between neighbouring codes is 8 on
 *     a 5-bit field and 4 on the green one, which is what makes every tolerance
 *     below 4 the exact-colour case.
 *   - the box, not the cone. One arm requires that a colour nearer in 3-D be
 *     rejected while a farther one is accepted, because the editor's replace route
 *     is a per-channel window and ImageExtended.gd:193's distance is another tool.
 *
 * Sections: struct surface and empty encoding, the band-vs-scan law, the golden
 * bands, the tiny-tolerance exactness law, a full 65536-colour predicate sweep,
 * init rejection, the rect differential against the reference, window clipping,
 * stride and in-place behaviour, the palette rewrite, the index plane's skip rules,
 * the two indexed forms as different questions, and the editor's tolerance units.
 */
#include "graphics/VxpReplace2D.h"

#include "graphics/VxpPalette2D.h"

#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace {

int g_failures = 0;

void fail(const char* fmt, ...) {
    ++g_failures;
    std::printf("FAIL: ");
    va_list ap;
    va_start(ap, fmt);
    std::vprintf(fmt, ap);
    va_end(ap);
    std::printf("\n");
    std::fflush(stdout);
}

void check(bool ok, const char* what) {
    if (!ok) {
        fail("%s", what);
    }
}

int g_checkpoint = 0;

void checkpoint(const char* what) {
    if (g_failures != g_checkpoint) {
        fail("%s (%d failure(s) above)", what, g_failures - g_checkpoint);
    }
    g_checkpoint = g_failures;
}

int iabs(int v) { return v < 0 ? -v : v; }

constexpr uint16_t pack565(int r, int g, int b) {
    return (uint16_t)(((r & 31) << 11) | ((g & 63) << 5) | (b & 31));
}

/* ------------------------------------------------------------------ reference */

/*
 * The 5- and 6-bit fields widened to 0..255, written out instead of recomputed:
 * emitted from the same rationales the core uses, which is the point - a table
 * cannot inherit a mutated integer expression. The narrowest step in each is 8 and
 * 4, measured again below rather than trusted here.
 */
const uint8_t kWiden5[32] = {
      0,   8,  16,  25,  33,  41,  49,  58,
     66,  74,  82,  90,  99, 107, 115, 123,
    132, 140, 148, 156, 165, 173, 181, 189,
    197, 206, 214, 222, 230, 239, 247, 255
};
const uint8_t kWiden6[64] = {
      0,   4,   8,  12,  16,  20,  24,  28,
     32,  36,  40,  45,  49,  53,  57,  61,
     65,  69,  73,  77,  81,  85,  89,  93,
     97, 101, 105, 109, 113, 117, 121, 125,
    130, 134, 138, 142, 146, 150, 154, 158,
    162, 166, 170, 174, 178, 182, 186, 190,
    194, 198, 202, 206, 210, 215, 219, 223,
    227, 231, 235, 239, 243, 247, 251, 255
};

/* The shader's four-term test with the alpha term dropped, because an RGB565
 * colour has no alpha, and every channel widened to the 0..255 the slider counts
 * in. */
int ref_accept(uint16_t color, uint16_t target, int tol) {
    const int dr = iabs((int)kWiden5[(color >> 11) & 31u]
                        - (int)kWiden5[(target >> 11) & 31u]);
    const int dg = iabs((int)kWiden6[(color >> 5) & 63u]
                        - (int)kWiden6[(target >> 5) & 63u]);
    const int db = iabs((int)kWiden5[color & 31u] - (int)kWiden5[target & 31u]);
    return (dr <= tol && dg <= tol && db <= tol) ? 1 : 0;
}

/* One channel's accepted codes, as a bitmap, by scanning every code. */
void ref_scan5(int target_code, int tol, bool* out) {
    for (int c = 0; c < 32; ++c) {
        out[c] = iabs((int)kWiden5[c] - (int)kWiden5[target_code]) <= tol;
    }
}
void ref_scan6(int target_code, int tol, bool* out) {
    for (int c = 0; c < 64; ++c) {
        out[c] = iabs((int)kWiden6[c] - (int)kWiden6[target_code]) <= tol;
    }
}

/* -------------------------------------------------------------- test surfaces */

/*
 * Two padded planes, each wrapped in a sentinel band: row 0 of the array is above
 * the plane, row PH below it, and columns PW..PITCH-1 are padding. A window that
 * drew one row too far is invisible to a cell-by-cell compare of the drawn area
 * and obvious here.
 *
 * The two bands carry DIFFERENT sentinels on purpose. This operation copies a
 * rejected pixel through, so a window that failed to clamp its far edge writes the
 * source's own bytes wherever it overruns - and with both planes wrapped in the same
 * value, the overrun copies the sentinel onto the sentinel and leaves nothing to see.
 * A destination band of its own turns an unclipped x1, an unclamped negative x0 or a
 * one-row-too-far loop into a visible smear, which is the only way to gate the
 * memory-safety half of the clip law and not just its picture half.
 */
constexpr int PW = 13;     /* plane width, deliberately not a power of two */
constexpr int PH = 9;      /* plane height */
constexpr int PITCH = 17;  /* row pitch in pixels: four columns of padding */
constexpr int PROWS = PH + 2;
constexpr int PCELLS = PITCH * PROWS;
constexpr uint16_t PSENT = 0xBEEFu;
constexpr uint16_t DSENT = 0xD00Du;

uint16_t g_src[PCELLS];
uint16_t g_dst[PCELLS];
uint16_t g_original_src[PCELLS]; /* the fixture, so an in-place pass has a before */
uint16_t* const srcp = g_src + PITCH; /* cell (0,0) */
uint16_t* const dstp = g_dst + PITCH;

uint16_t scell(int col, int row) { return g_src[(row + 1) * PITCH + col]; }
uint16_t dcell(int col, int row) { return g_dst[(row + 1) * PITCH + col]; }

/* Every band cell of `pad` still holds the sentinel that plane was wrapped in. */
bool pad_clean(const uint16_t* pad, uint16_t sentinel) {
    for (int i = 0; i < PCELLS; ++i) {
        const bool guard = (i < PITCH) || (i >= PITCH * (PH + 1))
                           || ((i % PITCH) >= PW);
        if (guard && pad[i] != sentinel) {
            return false;
        }
    }
    return true;
}

/* Cells the two planes disagree on, inside the plane only. */
int plane_diff() {
    int n = 0;
    for (int row = 0; row < PH; ++row) {
        for (int col = 0; col < PW; ++col) {
            n += scell(col, row) != dcell(col, row);
        }
    }
    return n;
}

void reset_planes() {
    for (int i = 0; i < PCELLS; ++i) {
        g_src[i] = PSENT;
        g_dst[i] = DSENT;
    }
    /* A slope that visits every field value several times over, so a tolerance band
     * always has accepted and rejected neighbours inside one window and a channel
     * comparison that reads the wrong field cannot hide. */
    for (int row = 0; row < PH; ++row) {
        for (int col = 0; col < PW; ++col) {
            g_src[(row + 1) * PITCH + col] = pack565((row * 3 + col * 5) % 32,
                                                     (row * 7 + col * 11) % 64,
                                                     (row * 13 + col * 17) % 32);
        }
    }
    std::memcpy(g_original_src, g_src, sizeof(g_original_src));
}

/* Zero the drawable part of the destination and nothing else, so the guard band
 * still reads as the guard band after a call that was refused. */
void clear_dst_plane() {
    for (int row = 0; row < PH; ++row) {
        for (int col = 0; col < PW; ++col) {
            g_dst[(row + 1) * PITCH + col] = 0u;
        }
    }
}

/* Copy the plane, not the band: the destination's sentinel is what makes an
 * overrun visible, so a helper that pasted the source's band over it would undo the
 * only test that can see one. */
void copy_src_to_dst() {
    for (int row = 0; row < PH; ++row) {
        for (int col = 0; col < PW; ++col) {
            g_dst[(row + 1) * PITCH + col] = g_src[(row + 1) * PITCH + col];
        }
    }
}

/* The fixture colour used as a target, so the bands land on real plane cells, at
 * the editor's own tool default: a mid-field target's band covers a visible
 * fraction of the slope, which is what makes both halves of the copy-through law
 * observable in one 117-cell plane. */
constexpr int TCOL = 4;
constexpr int TROW = 3;
constexpr int TOL9 = 9;                    /* the palette and plane fixture */
constexpr int TOL = VXPE_REPLACE_TOLERANCE_TOOL;

constexpr uint16_t REPL = 0x2965u; /* pack565(5, 11, 5): widened 41, 45, 41 */

VxpeReplaceColor565 make_fx(uint16_t target, uint16_t replacement, int tol) {
    VxpeReplaceColor565 fx;
    std::memset(&fx, 0, sizeof(fx));
    if (!vxpe_replace_color_init(&fx, target, replacement, tol)) {
        fail("make_fx: init rejected target %04X tolerance %d", target, tol);
    }
    return fx;
}

/* ------------------------------------------------------------- struct surface */

void test_struct_surface() {
    /* The twin initialises this struct positionally, so the field order and the
     * total size are part of the public contract, not an implementation detail. */
    check(sizeof(VxpeReplaceColor565) == 12u, "the recolour struct is 12 bytes");
    check(offsetof(VxpeReplaceColor565, lo_r) == 0u, "lo_r leads");
    check(offsetof(VxpeReplaceColor565, n_r) == 1u, "n_r follows");
    check(offsetof(VxpeReplaceColor565, lo_g) == 2u, "lo_g at 2");
    check(offsetof(VxpeReplaceColor565, n_g) == 3u, "n_g at 3");
    check(offsetof(VxpeReplaceColor565, lo_b) == 4u, "lo_b at 4");
    check(offsetof(VxpeReplaceColor565, n_b) == 5u, "n_b at 5");
    check(offsetof(VxpeReplaceColor565, tolerance) == 6u, "tolerance at 6");
    check(offsetof(VxpeReplaceColor565, spare) == 7u, "spare at 7");
    check(offsetof(VxpeReplaceColor565, target) == 8u, "target at 8");
    check(offsetof(VxpeReplaceColor565, replacement) == 10u, "replacement at 10");

    /* Half-open ranges make the all-zero struct mean "nothing accepted", so a
     * caller that never called init - or ignored a rejection - cannot recolour a
     * plane. A [lo, hi] encoding would have matched code 0 in every field here. */
    VxpeReplaceColor565 zero;
    std::memset(&zero, 0, sizeof(zero));
    int matched = 0;
    for (int i = 0; i <= 0xFFFF; ++i) {
        matched += vxpe_replace_color_match565(&zero, (uint16_t)i) != 0;
    }
    check(matched == 0, "an all-zero range struct matches no colour");
    check(vxpe_replace_color_match565(&zero, 0x0000u) == 0,
          "and specifically not the zero code a naive encoding would match");

    reset_planes();
    copy_src_to_dst();
    vxpe2d_replace_color_rect(srcp, dstp, PW, PH, PITCH, 0, 0, PW, PH, &zero);
    check(plane_diff() == 0, "and the rect of an unresolved struct is a plain copy");
    checkpoint("the struct's layout and its empty encoding");
}

/* ------------------------------------------------------------------ band laws */

void test_band_is_a_scan() {
    const int tols[] = {0, 1, 3, 4, 5, 8, 9, 16, 50, 100, 127, 200, 255};
    for (const int tol : tols) {
        for (int code = 0; code < 32; ++code) {
            bool want[64];
            ref_scan5(code, tol, want);
            int first = -1, last = -1, n = 0;
            for (int c = 0; c < 32; ++c) {
                if (!want[c]) {
                    continue;
                }
                if (first < 0) {
                    first = c;
                }
                last = c;
                ++n;
            }
            /* Red and blue in the same pass: both are 5-bit, but a core that read
             * the green table for one of them would be caught by the arm that uses
             * a target with only one field set. */
            const VxpeReplaceColor565 fr = make_fx(pack565(code, 0, 0), REPL, tol);
            const VxpeReplaceColor565 fb = make_fx(pack565(0, 0, code), REPL, tol);
            if (fr.lo_r != first || fr.n_r != n) {
                fail("tol %d red code %d: core [%d,%d), scan [%d,%d]", tol, code,
                     fr.lo_r, fr.lo_r + fr.n_r, first, last + 1);
            }
            if (fb.lo_b != first || fb.n_b != n) {
                fail("tol %d blue code %d: core [%d,%d), scan [%d,%d]", tol, code,
                     fb.lo_b, fb.lo_b + fb.n_b, first, last + 1);
            }
            /* Where the target leaves a field at code 0 and the tolerance still
             * sits under one least significant step of that field, the field's band
             * has to be the single code 0 - a range that bled from red into blue, or
             * a scan that indexed the wrong field, widens it. Above 3 the claim
             * stops being arithmetic, so it is not made there. */
            if (tol < 4 && (fr.lo_g != 0 || fr.n_g != 1 || fr.lo_b != 0
                            || fr.n_b != 1 || fb.lo_r != 0 || fb.n_r != 1
                            || fb.lo_g != 0 || fb.n_g != 1)) {
                fail("tol %d code %d: a field the target leaves at zero is not a "
                     "one-code band", tol, code);
            }
        }
        for (int code = 0; code < 64; ++code) {
            bool want[64];
            ref_scan6(code, tol, want);
            int first = -1, last = -1, n = 0;
            for (int c = 0; c < 64; ++c) {
                if (!want[c]) {
                    continue;
                }
                if (first < 0) {
                    first = c;
                }
                last = c;
                ++n;
            }
            const VxpeReplaceColor565 fx = make_fx(pack565(0, code, 0), REPL, tol);
            if (fx.lo_g != first || fx.n_g != n) {
                fail("tol %d green code %d: core [%d,%d), scan [%d,%d]", tol, code,
                     fx.lo_g, fx.lo_g + fx.n_g, first, last + 1);
            }
        }
    }
    checkpoint("every band is exactly the codes the widened test accepts");
}

void test_band_golden_numbers() {
    /* Hand-computed from kWiden5 / kWiden6, not sampled from the core.
     *
     * Top-of-field red or blue, tolerance 50: the widened target is 255, so a code
     * has to sit at 205 or above. kWiden5[24] is 197 (58 away, out) and
     * kWiden5[25] is 206 (49 away, in), and the run 25..31 is 7 codes.
     * Top-of-field green, tolerance 50: kWiden6[50] is 202 (53 away, out),
     * kWiden6[51] is 206 (49 away, in), so 51..63 is 13 codes. The box is then
     * 7 * 13 * 7 = 637 colours. */
    const VxpeReplaceColor565 top = make_fx(0xFFFFu, REPL, 50);
    check(top.lo_r == 25 && top.n_r == 7, "the top red code at 50 keeps seven codes");
    check(top.lo_g == 51 && top.n_g == 13, "the top green code at 50 keeps thirteen");
    check(top.lo_b == 25 && top.n_b == 7, "the top blue code at 50 keeps seven");
    check((int)top.n_r * top.n_g * top.n_b == 637, "which is a 637-colour box");

    /* Black at the tool default (0.392157 * 255 = 100): kWiden5[12] is 99, inside,
     * kWiden5[13] is 107, outside, so red runs 0..12 = 13 codes; kWiden6[24] is 97
     * and kWiden6[25] is 101, so green runs 0..24 = 25. 13 * 25 * 13 = 4225. */
    const VxpeReplaceColor565 black =
        make_fx(0x0000u, REPL, VXPE_REPLACE_TOLERANCE_TOOL);
    check(black.lo_r == 0 && black.n_r == 13, "black at 100 accepts thirteen red codes");
    check(black.lo_g == 0 && black.n_g == 25, "black at 100 accepts twenty-five green");
    check(black.lo_b == 0 && black.n_b == 13, "black at 100 accepts thirteen blue");
    check((int)black.n_r * black.n_g * black.n_b == 4225,
          "black at 100 is a 4225-colour box, of 65536");

    /* The same target at the scale default (0.196078 * 255 = 50): kWiden5[6] is 49
     * and kWiden5[7] is 58, so 7 codes; kWiden6[12] is 49 and kWiden6[13] is 53, so
     * 13; 7 * 13 * 7 = 637, the same count the top-of-field case gives - which is
     * the widening's own asymmetry, not a coincidence to lean on. */
    const VxpeReplaceColor565 half =
        make_fx(0x0000u, REPL, VXPE_REPLACE_TOLERANCE_SCALE);
    check(half.n_r == 7 && half.n_g == 13 && half.n_b == 7, "black at 50 is a 7x13x7 box");
    check((int)half.n_r * half.n_g * half.n_b == 637, "black at 50 accepts 637 colours");

    /* The selection tool's default, 0.003 * 255 = 0.765 rounded to 1: below the
     * narrowest step, so one colour - and pack565(16, 32, 16) is 0x8410, whose own
     * codes the bands have to name. */
    const VxpeReplaceColor565 sel =
        make_fx(0x8410u, REPL, VXPE_REPLACE_TOLERANCE_SELECT);
    check(sel.n_r == 1 && sel.n_g == 1 && sel.n_b == 1,
          "tolerance 1 selects exactly one colour");
    check(sel.lo_r == 16 && sel.lo_g == 32 && sel.lo_b == 16,
          "at the target's own three field codes");
    checkpoint("the hand-computed bands");
}

void test_small_tolerance_is_exact() {
    /* Measured rather than commented: the exactness law below is only true while
     * these minima stay above 4. */
    int min5 = 255, max5 = 0, min6 = 255, max6 = 0;
    for (int c = 0; c + 1 < 32; ++c) {
        const int gap = (int)kWiden5[c + 1] - (int)kWiden5[c];
        min5 = gap < min5 ? gap : min5;
        max5 = gap > max5 ? gap : max5;
    }
    for (int c = 0; c + 1 < 64; ++c) {
        const int gap = (int)kWiden6[c + 1] - (int)kWiden6[c];
        min6 = gap < min6 ? gap : min6;
        max6 = gap > max6 ? gap : max6;
    }
    check(min5 == 8 && max5 == 9, "5-bit neighbours sit 8 or 9 steps apart");
    check(min6 == 4 && max6 == 5, "6-bit neighbours sit 4 or 5 steps apart");

    for (int tol = 0; tol < min6; ++tol) {
        for (int code = 0; code < 32; ++code) {
            const VxpeReplaceColor565 fx =
                make_fx(pack565(code, code * 2 % 64, code), REPL, tol);
            if (fx.n_r != 1 || fx.lo_r != code) {
                fail("tolerance %d: red code %d gives [%d,%d), want one code at %d",
                     tol, code, fx.lo_r, fx.lo_r + fx.n_r, code);
            }
            if (fx.n_b != 1 || fx.lo_b != code) {
                fail("tolerance %d: blue code %d gives [%d,%d), want one code at %d",
                     tol, code, fx.lo_b, fx.lo_b + fx.n_b, code);
            }
        }
        for (int code = 0; code < 64; ++code) {
            const VxpeReplaceColor565 fx =
                make_fx(pack565(code % 32, code, code % 32), REPL, tol);
            if (fx.n_g != 1 || fx.lo_g != code) {
                fail("tolerance %d: green code %d gives [%d,%d), want one code at %d",
                     tol, code, fx.lo_g, fx.lo_g + fx.n_g, code);
            }
        }
        /* And the predicate agrees over the whole colour space: exactly one colour
         * matches, and it is the target. */
        const uint16_t target = pack565(tol + 5, 8 * tol + 3, 3 * tol + 1);
        const VxpeReplaceColor565 fx = make_fx(target, REPL, tol);
        int matched = 0, which = 0;
        for (int i = 0; i <= 0xFFFF; ++i) {
            if (vxpe_replace_color_match565(&fx, (uint16_t)i)) {
                ++matched;
                which = i;
            }
        }
        if (matched != 1 || which != (int)target) {
            fail("tolerance %d: %d of 65536 colours matched, want only %04X", tol,
                 matched, target);
        }
    }
    checkpoint("below the narrowest channel step the band is one colour");
}

void test_predicate_is_the_box() {
    reset_planes();
    /* Every 565 colour against the reference test at four settings, and the
     * aggregate against the box's volume: the factorised product is what makes the
     * three independent ranges observable rather than merely plausible. */
    const struct { uint16_t target; int tol; } cases[] = {
        {0x0000u, VXPE_REPLACE_TOLERANCE_TOOL},
        {0xFFFFu, VXPE_REPLACE_TOLERANCE_SCALE},
        {0x10A2u, 127},
        {0x8410u, VXPE_REPLACE_TOLERANCE_SELECT},
        {scell(TCOL, TROW), TOL9},
    };
    for (const auto& c : cases) {
        const VxpeReplaceColor565 fx = make_fx(c.target, REPL, c.tol);
        int matched = 0;
        for (int i = 0; i <= 0xFFFF; ++i) {
            const uint16_t color = (uint16_t)i;
            const int got = vxpe_replace_color_match565(&fx, color) != 0;
            const int want = ref_accept(color, c.target, c.tol) != 0;
            if (got != want) {
                fail("target %04X tol %d: colour %04X is %s, reference says %s",
                     c.target, c.tol, color, got ? "accepted" : "rejected",
                     want ? "accepted" : "rejected");
                return;
            }
            matched += got;
        }
        const int volume = (int)fx.n_r * fx.n_g * fx.n_b;
        if (matched != volume) {
            fail("target %04X tol %d: %d colours accepted, the ranges describe %d",
                 c.target, c.tol, matched, volume);
        }
    }
    checkpoint("the predicate is the reference test over all 65536 colours");

    /* The box, not the cone. Against black at 100, a red-only outlier sits at
     * kWiden5[13] = 107 on one channel and 0 on the other two, so it is outside the
     * window and rejected; the corner colour (12, 24, 12) sits at 99, 97 and 99,
     * inside every window, and is accepted - although it is much farther from black
     * in 3-D. Upstream has a distance test as well (ImageExtended.gd:193), and this
     * is the arm that keeps this module on the other one. */
    const VxpeReplaceColor565 black =
        make_fx(0x0000u, REPL, VXPE_REPLACE_TOLERANCE_TOOL);
    const uint16_t outside_one_field = pack565(13, 0, 0);
    const uint16_t inside_all_three = pack565(12, 24, 12);
    check(!vxpe_replace_color_match565(&black, outside_one_field),
          "a nearer colour outside one channel window is rejected");
    check(vxpe_replace_color_match565(&black, inside_all_three),
          "a farther colour inside every window is accepted");
    const long d_near = (long)kWiden5[13] * kWiden5[13];
    const long d_far = (long)kWiden5[12] * kWiden5[12]
                       + (long)kWiden6[24] * kWiden6[24]
                       + (long)kWiden5[12] * kWiden5[12];
    check(d_near < d_far, "and the rejected colour really is the nearer of the two");
    check(kWiden5[13] == 107 && kWiden6[24] == 97 && kWiden5[12] == 99,
          "and the two arms sit on the table entries the comment names");
}

/* ----------------------------------------------------------------- rejections */

void test_init_rejects() {
    VxpeReplaceColor565 fx;
    std::memset(&fx, 0x5A, sizeof(fx));
    check(vxpe_replace_color_init(&fx, 0x1234u, REPL, -1) == 0,
          "a negative tolerance is refused");
    check(vxpe_replace_color_init(&fx, 0x1234u, REPL, 256) == 0,
          "and one above the range");
    check(vxpe_replace_color_init(&fx, 0x1234u, REPL, 1 << 20) == 0,
          "and a wildly wrapped one");
    const uint8_t* bytes = (const uint8_t*)&fx;
    for (size_t i = 0; i < sizeof(fx); ++i) {
        if (bytes[i] != 0u) {
            fail("a rejected init left byte %d at %02X", (int)i, bytes[i]);
            break;
        }
    }
    check(vxpe_replace_color_init(nullptr, 0x1234u, REPL, 50) == 0,
          "a null struct is refused, not written");
    check(vxpe_replace_color_match565(nullptr, 0x1234u) == 0,
          "and the predicate says no to it");

    /* 0 and 255 are both legal. 255 is the whole space: every widened value is
     * within 255 of every other, so each range covers its field. */
    check(vxpe_replace_color_init(&fx, 0x1234u, REPL, 0) == 1,
          "zero tolerance is the exact case, not a rejection");
    const VxpeReplaceColor565 all = make_fx(0x4321u, REPL, 255);
    check(all.lo_r == 0 && all.n_r == 32, "tolerance 255 covers the red field");
    check(all.lo_g == 0 && all.n_g == 64, "tolerance 255 covers the green field");
    check(all.lo_b == 0 && all.n_b == 32, "tolerance 255 covers the blue field");
    check(all.tolerance == 255, "and stores the slider value at its own top");
    int accepted = 0;
    for (int i = 0; i <= 0xFFFF; ++i) {
        accepted += vxpe_replace_color_match565(&all, (uint16_t)i) != 0;
    }
    check(accepted == 65536, "and every colour in the space is accepted");

    /* The same struct handed to the rect and to the palette rewrite is a no-op,
     * which is the point of the empty encoding rather than a bonus. */
    reset_planes();
    clear_dst_plane();
    vxpe2d_replace_color_rect(srcp, dstp, PW, PH, PITCH, 0, 0, PW, PH, nullptr);
    int written = 0;
    for (int row = 0; row < PH; ++row) {
        for (int col = 0; col < PW; ++col) {
            written += dcell(col, row) != 0u;
        }
    }
    check(written == 0, "a null struct leaves the plane alone");

    VxpePalette2D pal;
    std::memset(&pal, 0, sizeof(pal));
    pal.count = 1;
    pal.color[0] = 0x0000u;
    check(vxpe_pal_replace_color(&pal, nullptr) == 0, "and no palette entry");
    check(pal.color[0] == 0x0000u, "which stays at its own colour");
    checkpoint("rejection zeroes the struct and 255 covers the space");
}

/* ------------------------------------------------------------------- the rect */

void test_rect_differential() {
    reset_planes();
    clear_dst_plane();
    const uint16_t target = scell(TCOL, TROW);
    const VxpeReplaceColor565 fx = make_fx(target, REPL, TOL);
    vxpe2d_replace_color_rect(srcp, dstp, PW, PH, PITCH, 0, 0, PW, PH, &fx);

    int accepted = 0;
    for (int row = 0; row < PH; ++row) {
        for (int col = 0; col < PW; ++col) {
            const uint16_t s = scell(col, row);
            const bool want = ref_accept(s, target, TOL) != 0;
            const uint16_t expect = want ? REPL : s;
            accepted += want;
            if (dcell(col, row) != expect) {
                fail("(%d,%d): source %04X became %04X, want %04X at tolerance %d",
                     col, row, s, dcell(col, row), expect, TOL);
                return;
            }
        }
    }
    check(accepted > 1 && accepted < PW * PH,
          "the window holds both accepted and rejected neighbours");
    /* Each plane carries its own sentinel: a shared one would let a write that ran
     * past the drawable region look clean, because a rejected source pixel copies
     * through as a value the guard band was never allowed to hold. */
    check(pad_clean(g_src, PSENT), "the source plane's guard band is intact");
    check(pad_clean(g_dst, DSENT), "and the destination's is intact too");
    /* The guard rows are only intact if the draw stayed inside PH rows; the write
     * count says the same thing from the other side. */
    int replacement_cells = 0;
    for (int row = 0; row < PH; ++row) {
        for (int col = 0; col < PW; ++col) {
            replacement_cells += dcell(col, row) == REPL;
        }
    }
    check(replacement_cells == accepted, "exactly the accepted cells hold the replacement");

    /* In-place, the same call: every cell is read once and written once and no cell
     * feeds another, so the picture must not shear. g_original_src still holds the
     * untouched fixture because reset_planes() wrote it. */
    reset_planes();
    vxpe2d_replace_color_rect(srcp, srcp, PW, PH, PITCH, 0, 0, PW, PH, &fx);
    int wrong = 0, stuck = 0, moved = 0;
    for (int row = 0; row < PH; ++row) {
        for (int col = 0; col < PW; ++col) {
            const uint16_t before = g_original_src[(row + 1) * PITCH + col];
            const uint16_t after = g_src[(row + 1) * PITCH + col];
            const bool want = ref_accept(before, target, TOL) != 0;
            wrong += after != (want ? REPL : before);
            stuck += want && after != REPL;
            moved += !want && after != before;
        }
    }
    check(wrong == 0, "an in-place pass matches the reference cell by cell");
    check(stuck == 0, "and leaves no accepted cell at its old colour");
    check(moved == 0, "and leaves every rejected cell at its own colour");
    check(pad_clean(g_src, PSENT), "the in-place pass keeps the guard band clean");

    /* Copying and in-place are the same picture, or the two call shapes diverge for
     * a caller that reuses a scratch plane. The in-place result is saved before the
     * fixture is rebuilt, because reset_planes() would otherwise compare a recoloured
     * plane against the recoloured plane's own source. */
    uint16_t inplace[PCELLS];
    std::memcpy(inplace, g_src, sizeof(inplace));
    reset_planes();
    copy_src_to_dst();
    vxpe2d_replace_color_rect(srcp, dstp, PW, PH, PITCH, 0, 0, PW, PH, &fx);
    int differs = 0;
    for (int row = 0; row < PH; ++row) {
        for (int col = 0; col < PW; ++col) {
            differs += dcell(col, row) != inplace[(row + 1) * PITCH + col];
        }
    }
    check(differs == 0, "an in-place pass and a copy pass agree");
    checkpoint("the rect is the reference recolour, copied and in place");
}

/* ------------------------------------------------------------------- windows */

void test_rect_window() {
    const uint16_t target = scell(TCOL, TROW);
    const VxpeReplaceColor565 fx = make_fx(target, REPL, TOL);

    /* The whole-plane pass is the reference every clipped window is measured
     * against, so a clip bug shows up as a disagreement with a pass that already
     * matched the cell-by-cell reference above. */
    reset_planes();
    copy_src_to_dst();
    vxpe2d_replace_color_rect(srcp, dstp, PW, PH, PITCH, 0, 0, PW, PH, &fx);
    uint16_t whole[PCELLS];
    std::memcpy(whole, g_dst, sizeof(whole));

    const struct { int x, y, w, h; } insides[] = {
        {2, 1, 5, 3}, {0, 0, 1, 1}, {PW - 3, PH - 2, 3, 2}, {5, 0, 8, 9},
        {1, 1, PW - 2, PH - 2},
    };
    for (size_t arm = 0; arm < sizeof(insides) / sizeof(insides[0]); ++arm) {
        const int wx = insides[arm].x, wy = insides[arm].y;
        const int ww = insides[arm].w, wh = insides[arm].h;
        reset_planes();
        copy_src_to_dst();
        vxpe2d_replace_color_rect(srcp, dstp, PW, PH, PITCH, wx, wy, ww, wh, &fx);
        int mismatch = 0, outside = 0;
        for (int row = 0; row < PH; ++row) {
            for (int col = 0; col < PW; ++col) {
                const bool in = col >= wx && col < wx + ww && row >= wy
                                && row < wy + wh;
                if (in) {
                    mismatch += dcell(col, row) != whole[(row + 1) * PITCH + col];
                } else {
                    outside += dcell(col, row) != scell(col, row);
                }
            }
        }
        if (mismatch != 0 || outside != 0) {
            fail("window %d [%d,%d %dx%d]: %d cells wrong inside, %d written outside",
                 (int)arm, wx, wy, ww, wh, mismatch, outside);
        }
        if (!pad_clean(g_dst, DSENT)) {
            fail("window %d left the destination's guard band", (int)arm);
        }
    }

    /* Clipping, missing, and degenerate windows. The first arm starts off both
     * axes and ends past both, so it must draw exactly the plane; the rest miss. */
    const struct { int x, y, w, h; const char* what; int expect; } arms[] = {
        {-4, -3, PW + 8, PH + 6, "off both origins, past both ends", 1},
        {-PW, -PH, PW + 1, PH + 1, "covering the plane from one pixel short", 1},
        {PW - 1, PH - 1, 4, 4, "one pixel inside the far corner", 1},
        {-1, -1, 2, 2, "one pixel inside the near corner", 1},
        {0, 0, PW + 9, PH + 9, "bigger than the plane from the origin", 1},
        {-PW, -PH, PW, PH, "a window ending exactly at the corner", 0},
        {PW, PH, 4, 4, "past the far corner", 0},
        {-PW - 4, 0, 4, PH, "past the near edge", 0},
        {0, PH, PW, 4, "past the bottom edge", 0},
        {PW, 0, 4, PH, "past the right edge", 0},
        {0, 0, 0, PH, "a zero-width window", 0},
        {0, 0, PW, 0, "a zero-height window", 0},
        {2, 2, -5, -5, "a negative-sized window", 0},
        {1 << 28, 1 << 28, 1 << 28, 1 << 28, "a window whose bounds overflow", 0},
        {-(1 << 28), -(1 << 28), 1 << 20, 1 << 20, "an origin and size that overflow", 0},
    };
    for (const auto& a : arms) {
        reset_planes();
        /* A window that is meant to draw starts from a copy so the cells outside it
         * have the source's values to be compared against; a window that must draw
         * nothing starts from zeros, so any write at all is visible. */
        if (a.expect) {
            copy_src_to_dst();
        } else {
            clear_dst_plane();
        }
        vxpe2d_replace_color_rect(srcp, dstp, PW, PH, PITCH, a.x, a.y, a.w, a.h,
                                  &fx);
        const int x0 = a.x < 0 ? 0 : a.x;
        const int y0 = a.y < 0 ? 0 : a.y;
        const int64_t right = (int64_t)a.x + a.w;
        const int64_t bottom = (int64_t)a.y + a.h;
        const int x1 = right > PW ? PW : (int)right;
        const int y1 = bottom > PH ? PH : (int)bottom;
        int written = 0, mismatch = 0, outside = 0;
        for (int row = 0; row < PH; ++row) {
            for (int col = 0; col < PW; ++col) {
                const bool in = a.expect && col >= x0 && col < x1 && row >= y0
                                && row < y1;
                if (in) {
                    mismatch += dcell(col, row) != whole[(row + 1) * PITCH + col];
                } else {
                    outside += dcell(col, row) != scell(col, row);
                    written += dcell(col, row) != 0u;
                }
            }
        }
        if (!a.expect && written != 0) {
            fail("%s: %d cells written by a window that misses the plane", a.what,
                 written);
        }
        if (a.expect && (mismatch != 0 || outside != 0)) {
            fail("%s: %d wrong inside the clip, %d written outside it", a.what,
                 mismatch, outside);
        }
        if (!pad_clean(g_dst, DSENT)) {
            fail("%s: the draw left the destination's guard band", a.what);
        }
    }
    checkpoint("every window clips, wraps nothing, writes nothing outside");
}

/* --------------------------------------------------- stride, aliases, repeats */

/* A plane laid out with pitch == width, for the "0 means the width" law. */
constexpr int TCELLS = PW * PH;
uint16_t g_tight_src[TCELLS];
uint16_t g_tight_dst[TCELLS];

void test_rect_stride_and_alias() {
    const uint16_t target = scell(TCOL, TROW);
    const VxpeReplaceColor565 fx = make_fx(target, REPL, TOL);

    for (int row = 0; row < PH; ++row) {
        for (int col = 0; col < PW; ++col) {
            g_tight_src[row * PW + col] = scell(col, row);
            g_tight_dst[row * PW + col] = 0u;
        }
    }
    vxpe2d_replace_color_rect(g_tight_src, g_tight_dst, PW, PH, 0, 0, 0, PW, PH, &fx);
    uint16_t first[TCELLS];
    std::memcpy(first, g_tight_dst, sizeof(first));

    std::memset(g_tight_dst, 0, sizeof(g_tight_dst));
    vxpe2d_replace_color_rect(g_tight_src, g_tight_dst, PW, PH, PW, 0, 0, PW, PH, &fx);
    int differs = 0;
    for (int i = 0; i < TCELLS; ++i) {
        differs += first[i] != g_tight_dst[i];
    }
    check(differs == 0, "a stride of 0 is the plane's width");

    /* The tight plane and the padded one hold the same colours, so their pictures
     * must match cell for cell - which is only true if the pitch was honoured on
     * both calls. */
    reset_planes();
    copy_src_to_dst();
    vxpe2d_replace_color_rect(srcp, dstp, PW, PH, PITCH, 0, 0, PW, PH, &fx);
    int sheared = 0;
    for (int row = 0; row < PH; ++row) {
        for (int col = 0; col < PW; ++col) {
            sheared += dcell(col, row) != first[row * PW + col];
        }
    }
    check(sheared == 0, "a padded pitch and a tight one draw the same picture");

    /* A stride narrower than the width aliases rows onto each other, so it is
     * refused rather than drawn. */
    std::memcpy(g_tight_dst, g_tight_src, sizeof(g_tight_dst));
    vxpe2d_replace_color_rect(g_tight_src, g_tight_dst, PW, PH, PW - 1, 0, 0, PW, PH,
                              &fx);
    differs = 0;
    for (int i = 0; i < TCELLS; ++i) {
        differs += g_tight_dst[i] != g_tight_src[i];
    }
    check(differs == 0, "a stride narrower than the plane is refused");

    /* A window inside a tight plane: the cells it covers get the whole-plane
     * picture and the rest keep their own values, because the rect never writes
     * outside its clip. */
    std::memcpy(g_tight_dst, g_tight_src, sizeof(g_tight_dst));
    vxpe2d_replace_color_rect(g_tight_src, g_tight_dst, PW, PH, PW, 3, 2, 5, 4, &fx);
    differs = 0;
    for (int row = 0; row < PH; ++row) {
        for (int col = 0; col < PW; ++col) {
            const bool in = col >= 3 && col < 8 && row >= 2 && row < 6;
            const uint16_t want = in ? first[row * PW + col]
                                    : g_tight_src[row * PW + col];
            differs += g_tight_dst[row * PW + col] != want;
        }
    }
    check(differs == 0, "a window inside a tight plane leaves the rest as the source");

    /* Bad arguments in every shape. */
    std::memcpy(g_tight_dst, g_tight_src, sizeof(g_tight_dst));
    vxpe2d_replace_color_rect(nullptr, g_tight_dst, PW, PH, PW, 0, 0, PW, PH, &fx);
    vxpe2d_replace_color_rect(g_tight_src, nullptr, PW, PH, PW, 0, 0, PW, PH, &fx);
    vxpe2d_replace_color_rect(g_tight_src, g_tight_dst, PW, PH, PW, 0, 0, PW, PH,
                              nullptr);
    vxpe2d_replace_color_rect(g_tight_src, g_tight_dst, 0, PH, PW, 0, 0, PW, PH, &fx);
    vxpe2d_replace_color_rect(g_tight_src, g_tight_dst, PW, 0, PW, 0, 0, PW, PH, &fx);
    vxpe2d_replace_color_rect(g_tight_src, g_tight_dst, -PW, PH, PW, 0, 0, PW, PH,
                              &fx);
    differs = 0;
    for (int i = 0; i < TCELLS; ++i) {
        differs += g_tight_dst[i] != g_tight_src[i];
    }
    check(differs == 0, "six bad argument forms all do nothing");

    /* Repeating the pass is a no-op: an accepted cell already holds the replacement
     * and is written with it again, and a rejected cell is written with its own
     * value. Chaining a second recolour whose band covers the first replacement is
     * not, which is why a swap needs a scratch colour and three passes. */
    std::memcpy(g_tight_dst, g_tight_src, sizeof(g_tight_dst));
    vxpe2d_replace_color_rect(g_tight_dst, g_tight_dst, PW, PH, 0, 0, 0, PW, PH, &fx);
    std::memcpy(first, g_tight_dst, sizeof(first));
    vxpe2d_replace_color_rect(g_tight_dst, g_tight_dst, PW, PH, 0, 0, 0, PW, PH, &fx);
    differs = 0;
    for (int i = 0; i < TCELLS; ++i) {
        differs += first[i] != g_tight_dst[i];
    }
    check(differs == 0, "a second identical pass changes nothing");

    const VxpeReplaceColor565 chain = make_fx(REPL, 0x0F1Fu, TOL);
    vxpe2d_replace_color_rect(g_tight_dst, g_tight_dst, PW, PH, 0, 0, 0, PW, PH,
                              &chain);
    int moved = 0, wrong = 0, replaced_once = 0;
    for (int i = 0; i < TCELLS; ++i) {
        const bool in = ref_accept(first[i], REPL, TOL) != 0;
        wrong += g_tight_dst[i] != (in ? (uint16_t)0x0F1Fu : first[i]);
        moved += first[i] != g_tight_dst[i];
        replaced_once += first[i] == REPL;
    }
    check(wrong == 0, "a chained recolour writes exactly the cells its band covers");
    check(moved > 0, "and moves the first replacement again");
    check(moved >= replaced_once, "every cell the first pass painted is in reach");
    checkpoint("stride, aliasing and repeated passes");
}

/* ------------------------------------------------------------------- palettes */

constexpr uint16_t kPalEntries[8] = {
    0x0000u,                 /* the hole's colour, and a palette entry */
    pack565(20, 40, 20),     /* the target: widened 165, 162, 165 */
    pack565(20, 40, 20),     /* the target twice: two indices, one colour */
    pack565(21, 41, 19),     /* 173, 166, 156: inside a band of 9 on all three, blue
                              * by exactly its 9 steps */
    pack565(2, 4, 2),        /* far outside */
    pack565(24, 40, 20),     /* outside on red only: 197 against 165 */
    REPL,                    /* the replacement, itself outside the band */
    pack565(16, 32, 16),     /* the exact-colour case's target for the arm below */
};
constexpr uint16_t kPalTarget = pack565(20, 40, 20);
constexpr int KPAL_N = (int)(sizeof(kPalEntries) / sizeof(kPalEntries[0]));

VxpePalette2D make_palette(int count) {
    VxpePalette2D pal;
    std::memset(&pal, 0, sizeof(pal));
    for (int i = 0; i < count; ++i) {
        /* Repeating the eight fixture entries is what lets a 32-entry palette be
         * built without running off the end of the table. */
        pal.color[i] = kPalEntries[i % KPAL_N];
    }
    pal.count = (uint8_t)count;
    return pal;
}

void test_palette_rewrite() {
    const VxpeReplaceColor565 fx = make_fx(kPalTarget, REPL, 9);
    VxpePalette2D pal = make_palette(8);

    uint16_t want[8];
    int want_written = 0;
    for (int i = 0; i < 8; ++i) {
        const bool accepted = ref_accept(kPalEntries[i], kPalTarget, 9) != 0;
        want[i] = accepted ? REPL : kPalEntries[i];
        want_written += accepted;
    }
    /* Three accepted entries - the target twice and the neighbour inside the band -
     * is arithmetic from kWiden5 and kWiden6 above, not a count the core gave us. */
    check(want_written == 3, "the fixture's band covers three of eight entries");
    check(ref_accept(kPalEntries[3], kPalTarget, 9) && !ref_accept(kPalEntries[3],
          kPalTarget, 8), "and the neighbour is inside the band by one step");
    const int written = vxpe_pal_replace_color(&pal, &fx);
    check(written == want_written, "the rewrite reports the entries it wrote");
    int mismatch = 0;
    for (int i = 0; i < 8; ++i) {
        mismatch += pal.color[i] != want[i];
    }
    check(mismatch == 0, "every entry is the reference answer");

    /* Past the count nothing is read and nothing is written: a stack palette keeps
     * stale colours and they must stay stale. */
    int tail = 0;
    for (int i = 8; i < VXPE_PALETTE_MAX; ++i) {
        tail += pal.color[i] != 0u;
    }
    check(tail == 0, "the entries past the count were not written");

    /* A one-entry palette, filled with garbage past its count, must keep that
     * garbage - the write is bounded by count, not by the table's end. */
    VxpePalette2D one;
    std::memset(&one, 0x5A, sizeof(one));
    one.count = 1;
    one.color[0] = kPalTarget;
    check(vxpe_pal_replace_color(&one, &fx) == 1, "a one-entry palette rewrites one");
    check(one.color[0] == REPL, "with the replacement");
    int kept = 0;
    for (int i = 1; i < VXPE_PALETTE_MAX; ++i) {
        kept += one.color[i] != 0x5A5Au;
    }
    check(kept == 0, "and leaves the stale entries past its count alone");

    /* A palette whose count is the table's full width still stops at the table:
     * four copies of the eight fixture entries is twelve accepted. */
    VxpePalette2D full = make_palette(VXPE_PALETTE_MAX);
    check(full.count == (uint8_t)VXPE_PALETTE_MAX, "the fixture fills the table");
    const int full_written = vxpe_pal_replace_color(&full, &fx);
    check(full_written == want_written * VXPE_PALETTE_MAX / KPAL_N,
          "a wider palette rewrites every repeat of the accepted entries");
    check(full.count == (uint8_t)VXPE_PALETTE_MAX, "and the count survives the rewrite");

    /* A count past the table is clamped twice over: it neither cancels the walk nor
     * lets it run past the entries the caller owns. The tail is filled with the same
     * colour as the table, so an unclamped walk finds matches out there and reports
     * them - a tail of only garbage would read as "nothing accepted" and hide the
     * overrun the clamp exists to stop. */
    {
        struct { VxpePalette2D pal; uint16_t tail[160]; } wrapped;
        std::memset(&wrapped, 0x5C, sizeof(wrapped));
        for (int i = 0; i < VXPE_PALETTE_MAX; ++i) {
            wrapped.pal.color[i] = kPalTarget;
        }
        for (int i = 0; i < 160; ++i) {
            wrapped.tail[i] = kPalTarget;
        }
        wrapped.pal.count = 0xA0;
        check(vxpe_pal_replace_color(&wrapped.pal, &fx) == VXPE_PALETTE_MAX,
              "a past-the-table count clamps to the table instead of cancelling it");
        int unreplaced = 0;
        for (int i = 0; i < VXPE_PALETTE_MAX; ++i) {
            unreplaced += wrapped.pal.color[i] != REPL;
        }
        check(unreplaced == 0, "and every entry of the table is rewritten");
        int spilled = 0;
        for (int i = 0; i < 160; ++i) {
            spilled += wrapped.tail[i] != kPalTarget;
        }
        check(spilled == 0, "with nothing written past the end of the table");
        check(wrapped.pal.count == 0xA0, "and the count itself left alone");
    }

    /* A count of zero resolves nothing. */
    VxpePalette2D none = make_palette(8);
    none.count = 0;
    check(vxpe_pal_replace_color(&none, &fx) == 0, "a zero-count palette writes nothing");

    /* Nulls, and the unresolved struct. */
    check(vxpe_pal_replace_color(&pal, nullptr) == 0, "a null recolour writes nothing");
    check(vxpe_pal_replace_color(nullptr, &fx) == 0, "and a null palette is refused");
    VxpeReplaceColor565 dead;
    std::memset(&dead, 0, sizeof(dead));
    VxpePalette2D again = make_palette(8);
    check(vxpe_pal_replace_color(&again, &dead) == 0,
          "an unresolved recolour rewrites no entry");
    int moved = 0;
    for (int i = 0; i < 8; ++i) {
        moved += again.color[i] != kPalEntries[i];
    }
    check(moved == 0, "and leaves every one of them alone");

    /* Replacing a colour with itself still counts the accepted entries: the
     * returned number is of writes, not of values that changed. Two of the three
     * already hold it, so only the neighbour's value moves. */
    const VxpeReplaceColor565 self = make_fx(kPalTarget, kPalTarget, 9);
    VxpePalette2D same = make_palette(8);
    check(vxpe_pal_replace_color(&same, &self) == want_written,
          "a self-replace reports the same number of writes");
    moved = 0;
    for (int i = 0; i < 8; ++i) {
        moved += same.color[i] != kPalEntries[i];
    }
    check(moved == 1, "and changes only the entry that was not already that colour");
    check(same.color[3] == kPalTarget, "which is the neighbour inside the band");
    check(same.color[1] == kPalTarget && same.color[2] == kPalTarget,
          "while the two duplicates of the target stay put");

    /* A tolerance of 1 fires only on the exact entry, which on this palette is the
     * two duplicated colours - the same O(count) question the tool asks when an
     * artist clicks one colour. */
    const VxpeReplaceColor565 exact = make_fx(kPalTarget, REPL,
                                             VXPE_REPLACE_TOLERANCE_SELECT);
    VxpePalette2D dup = make_palette(8);
    check(vxpe_pal_replace_color(&dup, &exact) == 2, "exact tolerance hits the two duplicates");
    check(dup.color[3] == kPalEntries[3], "and not the neighbour a band of 9 would take");
    checkpoint("the palette rewrite rewrites the entries the band accepts");
}

/* -------------------------------------------------------------- index planes */

constexpr int IW = 7;
constexpr int IH = 5;
constexpr int IPITCH = 11;
constexpr int IROWS = IH + 2;
constexpr int ICELLS = IPITCH * IROWS;
constexpr uint8_t ITRANSPARENT = 0;
constexpr uint8_t ISTALE = 200;
constexpr uint8_t IDST = 3;

uint8_t g_idx[ICELLS];
uint8_t* const idxp = g_idx + IPITCH;

uint8_t icell(int col, int row) { return g_idx[(row + 1) * IPITCH + col]; }

void build_index_plane() {
    std::memset(g_idx, 0x5A, sizeof(g_idx));
    for (int row = 0; row < IH; ++row) {
        for (int col = 0; col < IW; ++col) {
            uint8_t idx = (uint8_t)((row * IW + col) % 8);
            if ((col + row * 3) % 5 == 0) {
                idx = ITRANSPARENT;
            }
            if ((col * 2 + row) % 7 == 6) {
                idx = ISTALE;
            }
            g_idx[(row + 1) * IPITCH + col] = idx;
        }
    }
}

bool idx_guard_clean() {
    for (int i = 0; i < ICELLS; ++i) {
        const bool guard = (i < IPITCH) || (i >= IPITCH * (IH + 1))
                           || ((i % IPITCH) >= IW);
        if (guard && g_idx[i] != 0x5Au) {
            return false;
        }
    }
    return true;
}

int index_diff(const uint8_t* before) {
    int n = 0;
    for (int row = 0; row < IH; ++row) {
        for (int col = 0; col < IW; ++col) {
            n += g_idx[(row + 1) * IPITCH + col]
                 != before[(row + 1) * IPITCH + col];
        }
    }
    return n;
}

/* The reference remap of one byte: the palette decides the colour, the two skips
 * decide whether the byte is a colour at all, and nothing else moves. */
uint8_t ref_index_byte(uint8_t idx, const VxpePalette2D& pal, uint16_t target,
                       int tol, uint8_t dst) {
    if (idx == ITRANSPARENT || idx >= pal.count) {
        return idx;
    }
    return ref_accept(pal.color[idx], target, tol) ? dst : idx;
}

void test_index_rect() {
    const VxpeReplaceColor565 fx = make_fx(kPalTarget, REPL, 9);
    VxpePalette2D pal = make_palette(8);

    /* Which of the eight entries the band accepts, stated as indices rather than as
     * a count the core produced: entries 1 and 2 are the target and entry 3 is the
     * neighbour inside it. */
    int accepted_entry[8];
    for (int i = 0; i < 8; ++i) {
        accepted_entry[i] = ref_accept(kPalEntries[i], kPalTarget, 9) != 0;
    }
    check(accepted_entry[1] && accepted_entry[2] && accepted_entry[3],
          "the band covers the target and its duplicate and the neighbour");
    check(!accepted_entry[0] && !accepted_entry[4] && !accepted_entry[5]
              && !accepted_entry[6] && !accepted_entry[7],
          "and covers nothing else on this palette");

    build_index_plane();
    uint8_t before[ICELLS];
    std::memcpy(before, g_idx, sizeof(before));
    /* Two counts, both from the fixture's own bytes: the accepted cells, and the
     * subset of them that is not already the destination. A cell at index 3 is
     * accepted and recoloured to 3, so it is written and unchanged, and the two
     * numbers below are what separate those statements. */
    int expect_accepted = 0, expect_changed = 0;
    for (int row = 0; row < IH; ++row) {
        for (int col = 0; col < IW; ++col) {
            const uint8_t idx = icell(col, row);
            const bool acc = idx != ITRANSPARENT && idx < pal.count
                             && accepted_entry[idx] != 0;
            expect_accepted += acc;
            expect_changed += acc && idx != IDST;
        }
    }
    check(expect_changed > 1 && expect_accepted > expect_changed,
          "the fixture has accepted bytes, some of them already the destination");

    build_index_plane();
    std::memcpy(before, g_idx, sizeof(before));
    vxpe_pal_replace_index_rect(idxp, IW, IH, IPITCH, 0, 0, IW, IH, &pal, &fx,
                                ITRANSPARENT, IDST);
    int wrong = 0;
    for (int row = 0; row < IH; ++row) {
        for (int col = 0; col < IW; ++col) {
            const uint8_t b = before[(row + 1) * IPITCH + col];
            wrong += icell(col, row) != ref_index_byte(b, pal, kPalTarget, 9, IDST);
        }
    }
    check(wrong == 0, "the index plane is the reference remap, byte by byte");
    check(index_diff(before) == expect_changed, "and moved exactly the accepted bytes");
    check(idx_guard_clean(), "the index plane's guard band is intact");

    /* The hole rule on its own, by aiming the recolour at the transparent slot's
     * own colour: entry 0 is 0x0000 and so is the target, at zero tolerance, so a
     * core that skipped only the palette test and not the hole test would repaint
     * every hole in the plane. */
    build_index_plane();
    std::memcpy(before, g_idx, sizeof(before));
    const VxpeReplaceColor565 hole = make_fx(0x0000u, REPL, 0);
    vxpe_pal_replace_index_rect(idxp, IW, IH, IPITCH, 0, 0, IW, IH, &pal, &hole,
                                ITRANSPARENT, IDST);
    int holes_moved = 0, holes = 0, stale_moved = 0, stale = 0;
    for (int row = 0; row < IH; ++row) {
        for (int col = 0; col < IW; ++col) {
            const uint8_t b = before[(row + 1) * IPITCH + col];
            const uint8_t a = icell(col, row);
            if (b == ITRANSPARENT) {
                ++holes;
                holes_moved += a != ITRANSPARENT;
            }
            if (b == ISTALE) {
                ++stale;
                stale_moved += a != ISTALE;
            }
        }
    }
    check(holes > 0 && stale > 0, "the fixture holds both a hole and a stale byte");
    check(holes_moved == 0, "a transparent index never moves, even onto its own colour");
    check(stale_moved == 0, "and a stale index is never read as a colour");

    /* Both undrawable ends are refused whole: a destination the palette cannot
     * resolve, and the transparent slot as a destination, would turn the recolour
     * into holes wherever it fired. */
    for (int arm = 0; arm < 3; ++arm) {
        build_index_plane();
        std::memcpy(before, g_idx, sizeof(before));
        const uint8_t dst = arm == 0 ? (uint8_t)pal.count
                           : arm == 1 ? (uint8_t)(VXPE_PALETTE_MAX - 1)
                                      : ITRANSPARENT;
        vxpe_pal_replace_index_rect(idxp, IW, IH, IPITCH, 0, 0, IW, IH, &pal, &fx,
                                    ITRANSPARENT, dst);
        char label[64];
        std::snprintf(label, sizeof(label), "refused destination index arm %d draws nothing",
                      arm);
        check(index_diff(before) == 0, label);
    }

    /* Every window, against the whole-plane reference, so a clipped call that drew
     * one byte too far or one byte short disagrees with a pass that already matched
     * the reference above. */
    build_index_plane();
    std::memcpy(before, g_idx, sizeof(before));
    uint8_t whole[ICELLS];
    std::memcpy(whole, before, sizeof(whole));
    for (int row = 0; row < IH; ++row) {
        for (int col = 0; col < IW; ++col) {
            whole[(row + 1) * IPITCH + col] =
                ref_index_byte(before[(row + 1) * IPITCH + col], pal, kPalTarget, 9,
                               IDST);
        }
    }
    const struct { int x, y, w, h; const char* what; } wins[] = {
        {0, 0, IW, IH, "the whole plane"},
        {2, 1, 3, 2, "an inside window"},
        {0, 0, 1, 1, "the near corner pixel"},
        {IW - 2, IH - 1, 2, 1, "the far edge"},
        {-2, -1, 5, 3, "a window off both origins"},
        {IW - 3, IH - 2, 8, 6, "a window past both ends"},
        {-IW, -IH, IW, IH, "a window that stops at the corner"},
        {IW, IH, 3, 3, "a window past the plane"},
        {0, 0, 0, 0, "a zero-sized window"},
        {1, 1, -4, -4, "a negative-sized window"},
    };
    for (const auto& a : wins) {
        build_index_plane();
        const int x0 = a.x < 0 ? 0 : a.x;
        const int y0 = a.y < 0 ? 0 : a.y;
        const int64_t right = (int64_t)a.x + a.w;
        const int64_t bottom = (int64_t)a.y + a.h;
        const int x1 = right > IW ? IW : (int)right;
        const int y1 = bottom > IH ? IH : (int)bottom;
        const bool draws = a.w > 0 && a.h > 0 && x1 > x0 && y1 > y0;
        vxpe_pal_replace_index_rect(idxp, IW, IH, IPITCH, a.x, a.y, a.w, a.h, &pal,
                                    &fx, ITRANSPARENT, IDST);
        int mismatch = 0, outside = 0;
        for (int row = 0; row < IH; ++row) {
            for (int col = 0; col < IW; ++col) {
                const bool in = draws && col >= x0 && col < x1 && row >= y0
                                && row < y1;
                if (in) {
                    mismatch += icell(col, row) != whole[(row + 1) * IPITCH + col];
                } else {
                    outside += icell(col, row) != before[(row + 1) * IPITCH + col];
                }
            }
        }
        if (mismatch != 0 || outside != 0) {
            fail("%s: %d bytes wrong inside the clip, %d moved outside it", a.what,
                 mismatch, outside);
        }
        if (!idx_guard_clean()) {
            fail("%s: the draw left the index guard band", a.what);
        }
    }

    /* Stride and argument rules, mirrored from the 565 form. */
    build_index_plane();
    std::memcpy(before, g_idx, sizeof(before));
    vxpe_pal_replace_index_rect(idxp, IW, IH, IW - 2, 0, 0, IW, IH, &pal, &fx,
                                ITRANSPARENT, IDST);
    check(index_diff(before) == 0, "a stride narrower than the index plane is refused");

    build_index_plane();
    std::memcpy(before, g_idx, sizeof(before));
    vxpe_pal_replace_index_rect(nullptr, IW, IH, IPITCH, 0, 0, IW, IH, &pal, &fx,
                                ITRANSPARENT, IDST);
    vxpe_pal_replace_index_rect(idxp, IW, IH, IPITCH, 0, 0, IW, IH, nullptr, &fx,
                                ITRANSPARENT, IDST);
    vxpe_pal_replace_index_rect(idxp, IW, IH, IPITCH, 0, 0, IW, IH, &pal, nullptr,
                                ITRANSPARENT, IDST);
    vxpe_pal_replace_index_rect(idxp, 0, IH, IPITCH, 0, 0, IW, IH, &pal, &fx,
                                ITRANSPARENT, IDST);
    vxpe_pal_replace_index_rect(idxp, IW, 0, IPITCH, 0, 0, IW, IH, &pal, &fx,
                                ITRANSPARENT, IDST);
    check(index_diff(before) == 0, "the index form refuses its bad arguments too");

    /* An empty palette resolves no index, including the destination. */
    build_index_plane();
    std::memcpy(before, g_idx, sizeof(before));
    VxpePalette2D empty;
    std::memset(&empty, 0, sizeof(empty));
    vxpe_pal_replace_index_rect(idxp, IW, IH, IPITCH, 0, 0, IW, IH, &empty, &fx,
                                ITRANSPARENT, 0);
    check(index_diff(before) == 0, "an empty palette recolours no index byte");

    /* A stride wider than the width is legal, and the same colours at the same
     * pitch must give the same picture as the padded fixture. */
    uint8_t tight[IW * IH];
    for (int row = 0; row < IH; ++row) {
        for (int col = 0; col < IW; ++col) {
            tight[row * IW + col] = icell(col, row);
        }
    }
    build_index_plane();
    std::memcpy(before, g_idx, sizeof(before));
    vxpe_pal_replace_index_rect(idxp, IW, IH, IPITCH, 0, 0, IW, IH, &pal, &fx,
                                ITRANSPARENT, IDST);
    int sheared = 0;
    for (int row = 0; row < IH; ++row) {
        for (int col = 0; col < IW; ++col) {
            sheared += icell(col, row)
                       != ref_index_byte(tight[row * IW + col], pal, kPalTarget, 9,
                                         IDST);
        }
    }
    check(sheared == 0, "a padded index pitch and a tight one remap the same bytes");
    checkpoint("the index plane skips holes, stale bytes and undrawable ends");
}

void test_the_two_indexed_forms_differ() {
    /* The palette rewrite answers "what colour is this?": plane bytes stay put and
     * every pixel that shares the index changes, on any sprite and anywhere in the
     * asset. The index rect answers "which pixels are these?": the palette stays
     * put and only the window's bytes move. */
    const VxpeReplaceColor565 fx = make_fx(kPalTarget, REPL, 9);
    VxpePalette2D pal = make_palette(8);
    uint16_t palette_before[VXPE_PALETTE_MAX];
    std::memcpy(palette_before, pal.color, sizeof(palette_before));

    build_index_plane();
    uint8_t plane_before[ICELLS];
    std::memcpy(plane_before, g_idx, sizeof(plane_before));
    vxpe_pal_replace_index_rect(idxp, IW, IH, IPITCH, 0, 0, IW, IH, &pal, &fx,
                                ITRANSPARENT, IDST);
    int palette_moved = 0;
    for (int i = 0; i < VXPE_PALETTE_MAX; ++i) {
        palette_moved += pal.color[i] != palette_before[i];
    }
    check(palette_moved == 0, "the index rect never touches the palette");
    check(index_diff(plane_before) > 0, "and moves plane bytes");

    pal = make_palette(8);
    build_index_plane();
    std::memcpy(plane_before, g_idx, sizeof(plane_before));
    const int written = vxpe_pal_replace_color(&pal, &fx);
    check(written > 0, "the palette rewrite reports entries written");
    check(index_diff(plane_before) == 0, "and does not move a single index byte");
    int entries = 0;
    for (int i = 0; i < VXPE_PALETTE_MAX; ++i) {
        entries += pal.color[i] != palette_before[i];
    }
    check(entries == written, "and its count is the entries that actually moved");

    /* Composing them: after the palette rewrite the replacement is in the palette,
     * so a zero-tolerance pass onto it fires and reports it. */
    const VxpeReplaceColor565 again = make_fx(REPL, REPL, 0);
    check(vxpe_pal_replace_color(&pal, &again) > 0,
          "a second pass onto the replacement still finds entries");

    /* And the plane form would now find them too: the same question on the palette
     * after a rewrite is a different answer than before it, which is why the two
     * forms are not interchangeable. */
    build_index_plane();
    std::memcpy(plane_before, g_idx, sizeof(plane_before));
    VxpePalette2D rewritten = make_palette(8);
    vxpe_pal_replace_color(&rewritten, &fx);
    int before_moves = 0;
    for (int row = 0; row < IH; ++row) {
        for (int col = 0; col < IW; ++col) {
            before_moves += ref_index_byte(plane_before[(row + 1) * IPITCH + col],
                                          rewritten, kPalTarget, 9, IDST)
                            != plane_before[(row + 1) * IPITCH + col];
        }
    }
    check(before_moves == 0,
          "a plane pass with the old target finds nothing once the palette moved");
    checkpoint("the palette and the plane answer different questions");
}

/* ------------------------------------------------------------- editor's units */

void test_editor_units() {
    /* The three macros are the editor's floats times 255. Restating that here keeps
     * a typo in a macro from agreeing with itself. */
    check(VXPE_REPLACE_TOLERANCE_TOOL == (int)(0.392157 * 255.0 + 0.5),
          "the tool default is 100 steps");
    check(VXPE_REPLACE_TOLERANCE_SCALE == (int)(0.196078 * 255.0 + 0.5),
          "the scale default is 50 steps");
    check(VXPE_REPLACE_TOLERANCE_SELECT == (int)(0.003 * 255.0 + 0.5),
          "the selection default is 1 step");

    const VxpeReplaceColor565 fx =
        make_fx(0x1234u, REPL, VXPE_REPLACE_TOLERANCE_TOOL);
    check(fx.tolerance == VXPE_REPLACE_TOLERANCE_TOOL,
          "the struct stores the slider value itself");
    check(fx.target == 0x1234u, "and the colour it was given");
    check(fx.replacement == REPL, "and the colour it will write");
    check(fx.spare == 0, "with the padding byte defined");

    /* The slider is a width, so a larger one can only ever accept more: every
     * channel's band grows outward and never inward, over all 256 settings and for
     * a target in the middle of every field where both edges have room to move.
     * This is the law that lets the init scan stop at the first and last accepted
     * code rather than collect a set. */
    int prev_lo_r = 32, prev_hi_r = -1, prev_lo_g = 64, prev_hi_g = -1;
    int prev_lo_b = 32, prev_hi_b = -1, prev_volume = 0;
    for (int tol = 0; tol <= 255; ++tol) {
        const VxpeReplaceColor565 t = make_fx(0x6B2Au, REPL, tol);
        const int lo_r = t.lo_r, hi_r = t.lo_r + t.n_r;
        const int lo_g = t.lo_g, hi_g = t.lo_g + t.n_g;
        const int lo_b = t.lo_b, hi_b = t.lo_b + t.n_b;
        const int volume = t.n_r * t.n_g * t.n_b;
        if (lo_r > prev_lo_r || hi_r < prev_hi_r || lo_g > prev_lo_g
            || hi_g < prev_hi_g || lo_b > prev_lo_b || hi_b < prev_hi_b
            || volume < prev_volume) {
            fail("tolerance %d: bands [%d,%d) [%d,%d) [%d,%d) are narrower than at "
                 "%d", tol, lo_r, hi_r, lo_g, hi_g, lo_b, hi_b, tol - 1);
            break;
        }
        prev_lo_r = lo_r;
        prev_hi_r = hi_r;
        prev_lo_g = lo_g;
        prev_hi_g = hi_g;
        prev_lo_b = lo_b;
        prev_hi_b = hi_b;
        prev_volume = volume;
    }
    check(prev_lo_r == 0 && prev_hi_r == 32 && prev_lo_g == 0 && prev_hi_g == 64
              && prev_lo_b == 0 && prev_hi_b == 32,
          "and the top of the slider reaches every code of every field");
    check(prev_volume == 32 * 64 * 32, "which is the whole 65536-colour space");

    /* Mid-field target: every band has to include the target's own three codes at
     * every tolerance, and start wider than one code once the slider passes the
     * field's least significant step. */
    const VxpeReplaceColor565 one = make_fx(0x6B2Au, REPL, 1);
    check(one.n_r == 1 && one.n_g == 1 && one.n_b == 1,
          "the mid-field target is exact at tolerance 1");
    const VxpeReplaceColor565 five = make_fx(0x6B2Au, REPL, 5);
    check(five.n_r == 1 && five.lo_r == 13, "five steps still cannot reach a red neighbour");
    check(five.n_g == 3 && five.lo_g == 24, "and reaches both green ones");
    checkpoint("the tolerance is the slider value");
}

} /* namespace */

int main() {
    test_struct_surface();
    test_band_is_a_scan();
    test_band_golden_numbers();
    test_small_tolerance_is_exact();
    test_predicate_is_the_box();
    test_init_rejects();
    test_rect_differential();
    test_rect_window();
    test_rect_stride_and_alias();
    test_palette_rewrite();
    test_index_rect();
    test_the_two_indexed_forms_differ();
    test_editor_units();
    if (g_failures == 0) {
        std::printf("PASS_ALL vxpe_replace2d_regression\n");
        return 0;
    }
    std::printf("FAILURES %d\n", g_failures);
    return 1;
}
