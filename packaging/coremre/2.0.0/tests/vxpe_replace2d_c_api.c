/*
 * C99 gate for VxpReplace2D.
 *
 * Compiled as C99, not C++: the default C game template includes
 * graphics/VxpReplace2D.h, puts a VxpeReplaceColor565 on the stack and fills it
 * field by field before a recolour. rx_struct_surface() initialises one all ten
 * fields in declaration order and then reads the struct back as bytes, so a header
 * that stops parsing as C, a struct that only assembles under a C++ initialiser, or
 * a field inserted in the middle and silently turning the count into the tolerance
 * fails here rather than in someone's release build. sizeof is 12 and target sits at
 * 8.
 *
 * The expectations are a second transcription, written as different arithmetic from
 * the C++ regression on purpose:
 *
 *   - the widening is restated as 8*c + (7*c + 15)/31 and 4*c + (3*c + 31)/63, the
 *     quotient-split of the core's (c*255 + 15)/31 and (c*255 + 31)/63 - 255 is
 *     8*31 + 7 and 4*63 + 3, so the two forms are the same integer and neither one
 *     inherits the other's divide;
 *   - the band edges are SOLVED, not scanned. widen(c) >= L is 255c >= 31L - 15 and
 *     widen(c) <= U is 255c <= 31(U+1) - 16 for a 5-bit field (63L - 31 and
 *     63(U+1) - 32 for a 6-bit one), so the first and last accepted code come out of
 *     two ceiling/floor divisions. The core loops over the 32 or 64 candidates and
 *     takes the first and last that pass; agreeing with a closed form is a real
 *     cross-check of the contiguity the header claims;
 *   - the predicate is checked against those solved ranges AND against the
 *     per-channel absolute-difference law from ColorSelect.gdshader:10-17, computed
 *     here with the split widening above;
 *   - five bands are hand literals: the all-max target at 50 is [25,7) [51,13)
 *     [25,7), black at 100 is [0,13) [0,25) [0,13), the mid-field target
 *     pack565(15, 31, 15) at 50 is [9,13) [19,25) [9,13), tolerance 1 on 0x8410 is
 *     [16,1) [32,1) [16,1), and tolerance 255 covers 32, 64 and 32 codes. Their
 *     volumes - 637, 4225, 4225, 1 and 65536 - come from multiplying those literals,
 *     not from counting the core's own answer.
 *
 * Failure codes stay under 256 and identify the LAW, not the arm: a git-bash `$?`
 * masks the exit status to eight bits. The sweeping loops write their setting into
 * g_ctx and rx_finish() prints "FAIL code=NN ctx=MM" on stdout, which
 * reports/harness_mutation_gate.py reads. The map:
 *
 *   10..13  the struct surface (10 layout, 11 positional init, 12 the zero struct
 *           matches nothing, 13 a null struct)
 *   20      the band sweep against the solved edges, ctx = field * 16 + tolerance
 *           index (field 0 red, 1 green, 2 blue, 3 the split-widening cross-check)
 *   30..35  the hand-literal bands (30 top at 50, 31 black at 100, 32 exact colour,
 *           33 mid-field at 50, 34 the whole field at 255, 35 the volumes)
 *   40      init's rejections, ctx = the index into the bad-tolerance table
 *   50..53  the rect differential (51 reference cell by cell, 52 the guard band,
 *           53 the copy and the in-place pass, plus the write count in ctx)
 *   60      window clipping, ctx = the arm index
 *   70      stride and bad arguments, ctx = the arm index
 *   80..82  the palette rewrite (80 reference, 81 the count is writes not changes,
 *           82 the bound is count not table size, plus nulls)
 *   90..94  the index rect (90 reference, 91 the hole and stale skips, 92 the
 *           undrawable destinations, 93 its windows, 94 its bad arguments)
 *   110..112 the editor's units (110 the three macros, 111 the nested-band law and
 *           the solved band at all 256 settings, 112 what the stored tolerance does
 *           to a band)
 *   120..121 the widening restated as data and as arithmetic, and the step minima
 *           that make every tolerance under four the exact-colour case
 *
 * The rect writes only inside its clip, so the arms that must draw nothing start
 * from a plane of zeros: a single write anywhere is then visible without having to
 * guess which colours the fixture would have kept.
 */
#include "graphics/VxpReplace2D.h"

#include "graphics/VxpPalette2D.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_ctx;

static int rx_finish(int code) {
    if (code != 0) {
        /* stdout, because reports/harness_mutation_gate.py reads the first FAIL line
         * out of the run's stdout and records it in mutation.json; the code names the
         * law and this line names the arm that broke. */
        printf("FAIL code=%d ctx=%d\n", code, g_ctx);
        fflush(stdout);
    }
    return code;
}

/* ------------------------------------------------------- the second arithmetic */

/* 255 = 8*31 + 7 and 255 = 4*63 + 3, so these are the core's widening restated with
 * the whole-part pulled out of the divide. */
static int rx_w5(int code) { return 8 * code + (7 * code + 15) / 31; }
static int rx_w6(int code) { return 4 * code + (3 * code + 31) / 63; }

static int rx_floor_div(int a, int b) {
    int q = a / b;
    const int r = a % b;
    if (r != 0 && ((r < 0) != (b < 0))) {
        --q;
    }
    return q;
}

static int rx_ceil_div(int a, int b) { return -rx_floor_div(-a, b); }

/* The closed-form band: solve widen(c) >= tv - tol and widen(c) <= tv + tol for the
 * code, then clamp to the field. Returns the count and writes *lo. */
static int rx_band(int target_code, int tol, int six_bit, int* lo) {
    const int step = six_bit ? 63 : 31;
    const int bias = six_bit ? 31 : 15;
    const int max_code = six_bit ? 63 : 31;
    const int tv = six_bit ? rx_w6(target_code) : rx_w5(target_code);
    int first = rx_ceil_div(step * (tv - tol) - bias, 255);
    int last = rx_floor_div(step * (tv + tol + 1) - bias - 1, 255);
    if (first < 0) {
        first = 0;
    }
    if (last > max_code) {
        last = max_code;
    }
    *lo = first;
    return last >= first ? last - first + 1 : 0;
}

static uint16_t rx_pack(int r, int g, int b) {
    return (uint16_t)(((r & 31) << 11) | ((g & 63) << 5) | (b & 31));
}

/* The shader's law, per channel, on the split-widened 0..255 values. */
static int rx_accepts(uint16_t color, uint16_t target, int tol) {
    const int dr = abs(rx_w5((color >> 11) & 31u) - rx_w5((target >> 11) & 31u));
    const int dg = abs(rx_w6((color >> 5) & 63u) - rx_w6((target >> 5) & 63u));
    const int db = abs(rx_w5(color & 31u) - rx_w5(target & 31u));
    return dr <= tol && dg <= tol && db <= tol;
}

/* ------------------------------------------------------------------- the plane */

#define RW 11
#define RH 7
#define RPITCH 13
#define RROWS (RH + 2)
#define RCELLS (RPITCH * RROWS)
#define RSENT 0x5AA5u
#define RREPL 0x325Fu /* pack565(6, 18, 31): widened 49, 73, 255 */

static uint16_t g_src[RCELLS];
static uint16_t g_dst[RCELLS];
static uint16_t g_orig[RCELLS];

static uint16_t rx_s(int col, int row) { return g_src[(row + 1) * RPITCH + col]; }
static uint16_t rx_d(int col, int row) { return g_dst[(row + 1) * RPITCH + col]; }

static void rx_fill(void) {
    int i, col, row;
    for (i = 0; i < RCELLS; ++i) {
        g_src[i] = RSENT;
        g_dst[i] = RSENT;
    }
    /* A different slope from the C++ gate's, and a plane of 77 cells so a
     * mid-band's worth of hits is a handful rather than everything. */
    for (row = 0; row < RH; ++row) {
        for (col = 0; col < RW; ++col) {
            g_src[(row + 1) * RPITCH + col] = rx_pack((col * 7 + row * 11) % 32,
                                                     (col * 3 + row * 13) % 64,
                                                     (col * 5 + row * 17) % 32);
        }
    }
    memcpy(g_orig, g_src, sizeof(g_orig));
}

static void rx_clear_dst(void) {
    int col, row;
    for (row = 0; row < RH; ++row) {
        for (col = 0; col < RW; ++col) {
            g_dst[(row + 1) * RPITCH + col] = 0u;
        }
    }
}

static int rx_guard_ok(const uint16_t* plane) {
    int i;
    for (i = 0; i < RCELLS; ++i) {
        const int guard = (i < RPITCH) || (i >= RPITCH * (RH + 1))
                          || ((i % RPITCH) >= RW);
        if (guard && plane[i] != RSENT) {
            return 0;
        }
    }
    return 1;
}

/* Cells of the destination that differ from the untouched fixture, plane only. */
static int rx_changed_from_orig(void) {
    int n = 0, col, row;
    for (row = 0; row < RH; ++row) {
        for (col = 0; col < RW; ++col) {
            n += g_dst[(row + 1) * RPITCH + col]
                 != g_orig[(row + 1) * RPITCH + col];
        }
    }
    return n;
}

static VxpeReplaceColor565 rx_fx(uint16_t target, uint16_t replacement, int tol) {
    VxpeReplaceColor565 fx;
    memset(&fx, 0, sizeof(fx));
    if (!vxpe_replace_color_init(&fx, target, replacement, tol)) {
        printf("FAIL rx_fx init rejected target=%04X tol=%d ctx=%d\n", target, tol,
               g_ctx);
        exit(1);
    }
    return fx;
}

/* ------------------------------------------------------------- struct surface */

static int rx_struct_surface(void) {
    /* The declaration order, as numbers. */
    if (sizeof(VxpeReplaceColor565) != 12u) return 10;
    if (offsetof(VxpeReplaceColor565, lo_r) != 0u) return 10;
    if (offsetof(VxpeReplaceColor565, n_r) != 1u) return 10;
    if (offsetof(VxpeReplaceColor565, lo_g) != 2u) return 10;
    if (offsetof(VxpeReplaceColor565, n_g) != 3u) return 10;
    if (offsetof(VxpeReplaceColor565, lo_b) != 4u) return 10;
    if (offsetof(VxpeReplaceColor565, n_b) != 5u) return 10;
    if (offsetof(VxpeReplaceColor565, tolerance) != 6u) return 10;
    if (offsetof(VxpeReplaceColor565, spare) != 7u) return 10;
    if (offsetof(VxpeReplaceColor565, target) != 8u) return 10;
    if (offsetof(VxpeReplaceColor565, replacement) != 10u) return 10;

    /* A positional initialiser - what a C caller writes - naming the black-at-100
     * band. Read back as bytes, the two 16-bit fields must land little-endian at 8
     * and 10; a struct that padded itself differently would still sizeof 12. */
    {
        const VxpeReplaceColor565 literal = { 0, 13, 0, 25, 0, 13, 100, 0, 0x0000,
                                              RREPL };
        const uint8_t* bytes = (const uint8_t*)&literal;
        static const uint8_t want[12] = { 0, 13, 0, 25, 0, 13, 100, 0, 0x00, 0x00,
                                          0x5F, 0x32 };
        int i;
        for (i = 0; i < 12; ++i) {
            g_ctx = i;
            if (bytes[i] != want[i]) return 11;
        }
        if (literal.n_r != 13 || literal.n_g != 25 || literal.n_b != 13) return 11;
        if (literal.tolerance != 100 || literal.replacement != RREPL) return 11;
        /* And the core has to produce that same struct from the same request. */
        {
            const VxpeReplaceColor565 built = rx_fx(0x0000u, RREPL, 100);
            if (memcmp(&built, &literal, sizeof(built)) != 0) return 11;
        }
    }

    /* The empty encoding: every field zero is a half-open range of length zero, so
     * nothing is accepted - the contract that makes ignoring init's return value
     * draw nothing instead of recolouring the black pixels. */
    {
        VxpeReplaceColor565 zero;
        int i, matched = 0;
        memset(&zero, 0, sizeof(zero));
        for (i = 0; i <= 0xFFFF; ++i) {
            if (vxpe_replace_color_match565(&zero, (uint16_t)i)) {
                ++matched;
            }
        }
        if (matched != 0) return 12;
        rx_fill();
        memcpy(g_dst, g_src, sizeof(g_dst));
        vxpe2d_replace_color_rect(g_src + RPITCH, g_dst + RPITCH, RW, RH, RPITCH, 0,
                                  0, RW, RH, &zero);
        if (rx_changed_from_orig() != 0) return 12;
        {
            VxpePalette2D pal;
            memset(&pal, 0, sizeof(pal));
            pal.count = 4;
            pal.color[0] = 0x0000u;
            pal.color[1] = 0x0000u;
            if (vxpe_pal_replace_color(&pal, &zero) != 0) return 12;
            if (pal.color[0] != 0x0000u) return 12;
        }
    }

    /* A null struct is a defined input to every entry point. */
    if (vxpe_replace_color_match565(NULL, 0x1234u) != 0) return 13;
    return 0;
}

/* ------------------------------------------------------------------ band sweep */

static int rx_band_sweep(void) {
    /* Eleven settings spanning the exactness law, one least significant step of
     * each field, the editor's three defaults, half the slider and its top. */
    static const int tols[] = { 0, 1, 3, 4, 5, 8, 9, 50, 100, 127, 255 };
    static const int NTOL = (int)(sizeof(tols) / sizeof(tols[0]));
    int field, ti, code;
    for (field = 0; field < 4; ++field) {
        const int six_bit = field == 1;
        const int max_code = six_bit ? 63 : 31;
        for (ti = 0; ti < NTOL; ++ti) {
            const int tol = tols[ti];
            for (code = 0; code <= max_code; ++code) {
                uint16_t target;
                int lo = -1;
                int lo6 = -1;
                const int want_n = rx_band(code, tol, six_bit, &lo);
                const int want_n6 = rx_band(2 * code, tol, 1, &lo6);
                VxpeReplaceColor565 fx;
                g_ctx = field * 16 + ti;
                if (field == 0) {
                    target = rx_pack(code, 0, 0);
                } else if (field == 1) {
                    target = rx_pack(0, code, 0);
                } else if (field == 2) {
                    target = rx_pack(0, 0, code);
                } else {
                    /* Every field at once: red and blue carry the code under test,
                     * green carries twice it, so one struct has to answer three
                     * different band widths correctly. */
                    target = rx_pack(code, 2 * code, code);
                }
                fx = rx_fx(target, RREPL, tol);
                if (field == 0 && (fx.lo_r != lo || fx.n_r != want_n)) return 20;
                if (field == 1 && (fx.lo_g != lo || fx.n_g != want_n)) return 20;
                if (field == 2 && (fx.lo_b != lo || fx.n_b != want_n)) return 20;
                if (field == 3
                    && (fx.lo_r != lo || fx.n_r != want_n
                        || fx.lo_b != lo || fx.n_b != want_n
                        || fx.lo_g != lo6 || fx.n_g != want_n6)) {
                    return 20;
                }
                /* The solved range and the absolute-difference law are two
                 * derivations of the same set; every code in the field has to agree
                 * with both. */
                {
                    int c, hits = 0;
                    for (c = 0; c <= max_code; ++c) {
                        const int w = six_bit ? rx_w6(c) : rx_w5(c);
                        const int t = six_bit ? rx_w6(code) : rx_w5(code);
                        const int in_law = abs(w - t) <= tol;
                        const int in_range = c >= lo && c < lo + want_n;
                        if (in_law != in_range) return 20;
                        hits += in_law;
                    }
                    if (hits != want_n) return 20;
                }
            }
        }
    }
    return 0;
}

/* ------------------------------------------------------------- hand-literal bands */

static int rx_golden_bands(void) {
    /* [25,7) [51,13) [25,7): the all-max target at 50. */
    {
        const VxpeReplaceColor565 top = rx_fx(0xFFFFu, RREPL, 50);
        g_ctx = 0;
        if (top.lo_r != 25 || top.n_r != 7) return 30;
        if (top.lo_g != 51 || top.n_g != 13) return 30;
        if (top.lo_b != 25 || top.n_b != 7) return 30;
    }
    /* [0,13) [0,25) [0,13): black at the tool default. */
    {
        const VxpeReplaceColor565 black = rx_fx(0x0000u, RREPL,
                                               VXPE_REPLACE_TOLERANCE_TOOL);
        g_ctx = 1;
        if (black.lo_r != 0 || black.n_r != 13) return 31;
        if (black.lo_g != 0 || black.n_g != 25) return 31;
        if (black.lo_b != 0 || black.n_b != 13) return 31;
    }
    /* One colour, and the codes that name it: pack565(16, 32, 16) is 0x8410. */
    {
        const VxpeReplaceColor565 exact = rx_fx(0x8410u, RREPL,
                                               VXPE_REPLACE_TOLERANCE_SELECT);
        g_ctx = 2;
        if (exact.lo_r != 16 || exact.n_r != 1) return 32;
        if (exact.lo_g != 32 || exact.n_g != 1) return 32;
        if (exact.lo_b != 16 || exact.n_b != 1) return 32;
        if (rx_pack(16, 32, 16) != 0x8410u) return 32;
    }
    /* [9,13) [19,25) [9,13): pack565(15, 31, 15) at 50, i.e. widened 123, 125, 123.
     * The same 13 * 25 * 13 volume black gets at 100, which is the widening being
     * near-linear around the middle of each field. */
    {
        const VxpeReplaceColor565 mid = rx_fx(rx_pack(15, 31, 15), RREPL, 50);
        g_ctx = 3;
        if (mid.lo_r != 9 || mid.n_r != 13) return 33;
        if (mid.lo_g != 19 || mid.n_g != 25) return 33;
        if (mid.lo_b != 9 || mid.n_b != 13) return 33;
        if (rx_w5(15) != 123 || rx_w6(31) != 125) return 33;
    }
    /* The top of the slider covers every code of every field. */
    {
        const VxpeReplaceColor565 all = rx_fx(rx_pack(7, 44, 21), RREPL, 255);
        g_ctx = 4;
        if (all.lo_r != 0 || all.n_r != 32) return 34;
        if (all.lo_g != 0 || all.n_g != 64) return 34;
        if (all.lo_b != 0 || all.n_b != 32) return 34;
    }
    /* The three volumes, from the literals above and nothing else. */
    {
        const VxpeReplaceColor565 top = rx_fx(0xFFFFu, RREPL, 50);
        const VxpeReplaceColor565 black = rx_fx(0x0000u, RREPL, 100);
        const VxpeReplaceColor565 mid = rx_fx(rx_pack(15, 31, 15), RREPL, 50);
        g_ctx = 5;
        if ((int)top.n_r * top.n_g * top.n_b != 637) return 35;
        if ((int)black.n_r * black.n_g * black.n_b != 4225) return 35;
        if ((int)mid.n_r * mid.n_g * mid.n_b != 4225) return 35;
    }
    return 0;
}

/* ------------------------------------------------------------------ rejections */

static int rx_rejects(void) {
    static const int bad[] = { -1, -1000000, 256, 1 << 20, 1 << 30, 2147483647 };
    static const int NBAD = (int)(sizeof(bad) / sizeof(bad[0]));
    int i;
    for (i = 0; i < NBAD; ++i) {
        VxpeReplaceColor565 fx;
        g_ctx = i;
        memset(&fx, 0x77, sizeof(fx));
        if (vxpe_replace_color_init(&fx, 0x1234u, RREPL, bad[i]) != 0) return 40;
        {
            const uint8_t* bytes = (const uint8_t*)&fx;
            int j;
            for (j = 0; j < (int)sizeof(fx); ++j) {
                if (bytes[j] != 0u) return 40;
            }
        }
    }
    if (vxpe_replace_color_init(NULL, 0x1234u, RREPL, 50) != 0) {
        g_ctx = NBAD;
        return 40;
    }
    /* The two ends of the legal range. */
    {
        VxpeReplaceColor565 fx;
        if (vxpe_replace_color_init(&fx, 0x8410u, RREPL, 0) != 1) return 40;
        g_ctx = 16;
        if (fx.n_r != 1 || fx.n_g != 1 || fx.n_b != 1) return 40;
        if (vxpe_replace_color_init(&fx, 0x8410u, RREPL, 255) != 1) return 40;
        g_ctx = 17;
        if (fx.n_r != 32 || fx.n_g != 64 || fx.n_b != 32) return 40;
    }
    /* A null plane, a null struct and a nonsense stride all leave the destination
     * exactly as it was. The tight plane here is only ever addressed with its own
     * width as pitch, so the fixture is copied cell for cell rather than by flat
     * index - the padded g_src has guard sentinels between its rows. */
    {
        static uint16_t plane[RW * RH];
        static uint16_t want[RW * RH];
        int col, row, i, changed = 0;
        rx_fill();
        for (row = 0; row < RH; ++row) {
            for (col = 0; col < RW; ++col) {
                plane[row * RW + col] = rx_s(col, row);
                want[row * RW + col] = rx_s(col, row);
            }
        }
        {
            const VxpeReplaceColor565 fx = rx_fx(rx_s(3, 2), RREPL, 100);
            g_ctx = 18;
            vxpe2d_replace_color_rect(NULL, plane, RW, RH, RW, 0, 0, RW, RH, &fx);
            vxpe2d_replace_color_rect(plane, NULL, RW, RH, RW, 0, 0, RW, RH, &fx);
            vxpe2d_replace_color_rect(plane, plane, RW, RH, RW, 0, 0, RW, RH, NULL);
            vxpe2d_replace_color_rect(plane, plane, RW, RH, RW - 3, 0, 0, RW, RH,
                                      &fx);
            vxpe2d_replace_color_rect(plane, plane, 0, RH, RW, 0, 0, RW, RH, &fx);
            vxpe2d_replace_color_rect(plane, plane, RW, -RH, RW, 0, 0, RW, RH, &fx);
            for (i = 0; i < RW * RH; ++i) {
                changed += plane[i] != want[i];
            }
            if (changed != 0) return 40;
            /* The refusals above really were refusals: this target and slider do
             * recolour the same plane when the arguments are legal. */
            {
                int written = 0;
                vxpe2d_replace_color_rect(want, plane, RW, RH, RW, 0, 0, RW, RH, &fx);
                for (i = 0; i < RW * RH; ++i) {
                    written += plane[i] != want[i];
                }
                g_ctx = written;
                if (written == 0) return 40;
            }
        }
    }
    return 0;
}

/* --------------------------------------------------------------- the rect law */

static int rx_rect_differential(void) {
    const uint16_t target = rx_pack(9, 20, 7);
    const int tol = VXPE_REPLACE_TOLERANCE_TOOL;
    const VxpeReplaceColor565 fx = rx_fx(target, RREPL, tol);
    static uint16_t ref[RCELLS];
    int col, row, hits = 0, wrong = 0;

    rx_fill();
    memcpy(g_dst, g_src, sizeof(g_dst));
    vxpe2d_replace_color_rect(g_src + RPITCH, g_dst + RPITCH, RW, RH, RPITCH, 0, 0,
                              RW, RH, &fx);
    for (row = 0; row < RH; ++row) {
        for (col = 0; col < RW; ++col) {
            const int in = rx_accepts(rx_s(col, row), target, tol) != 0;
            const uint16_t want = in ? RREPL : rx_s(col, row);
            hits += in;
            if (rx_d(col, row) != want) {
                wrong = 1;
            }
        }
    }
    g_ctx = hits;
    if (wrong) return 50;
    if (hits < 1 || hits >= RW * RH) return 50; /* the fixture must have both halves */
    if (!rx_guard_ok(g_src) || !rx_guard_ok(g_dst)) return 51;
    memcpy(ref, g_dst, sizeof(ref)); /* the copy pass's picture, for the arms below */

    /* The cells holding the replacement are the accepted cells, and no more: a pass
     * that recoloured a neighbour would show up here even if the differential above
     * were satisfied by the same mistake on both sides. */
    {
        int repl_cells = 0;
        for (row = 0; row < RH; ++row) {
            for (col = 0; col < RW; ++col) {
                repl_cells += rx_d(col, row) == RREPL;
            }
        }
        g_ctx = repl_cells;
        if (repl_cells != hits) return 53;
    }

    /* In place, from a fresh copy, must give the same picture as the copy pass. */
    rx_fill();
    memcpy(g_dst, g_src, sizeof(g_dst));
    vxpe2d_replace_color_rect(g_dst + RPITCH, g_dst + RPITCH, RW, RH, RPITCH, 0, 0,
                              RW, RH, &fx);
    {
        int differs = 0;
        for (row = 0; row < RH; ++row) {
            for (col = 0; col < RW; ++col) {
                differs += rx_d(col, row) != ref[(row + 1) * RPITCH + col];
            }
        }
        g_ctx = differs;
        if (differs != 0) return 53;
        if (!rx_guard_ok(g_dst)) return 51;
    }

    /* And writing the plane onto itself in place is the same picture again. */
    rx_fill();
    vxpe2d_replace_color_rect(g_src + RPITCH, g_src + RPITCH, RW, RH, RPITCH, 0, 0,
                              RW, RH, &fx);
    {
        int differs = 0;
        for (row = 0; row < RH; ++row) {
            for (col = 0; col < RW; ++col) {
                differs += rx_s(col, row) != ref[(row + 1) * RPITCH + col];
            }
        }
        g_ctx = differs;
        if (differs != 0) return 53;
        if (!rx_guard_ok(g_src)) return 51;
    }
    /* The in-place arms moved the same cells the copy arm did: a pass that wrote
     * nothing, or wrote the whole plane, would still agree with itself. */
    {
        int moved = 0;
        for (row = 0; row < RH; ++row) {
            for (col = 0; col < RW; ++col) {
                moved += rx_s(col, row) != g_orig[(row + 1) * RPITCH + col];
            }
        }
        g_ctx = moved;
        if (moved != hits) return 53;
    }
    return 0;
}

/* -------------------------------------------------------------------- windows */

struct rx_win {
    int x, y, w, h;
    int draws; /* 1 draws the clipped box, 0 draws nothing at all */
};

static int rx_windows(void) {
    const uint16_t target = rx_pack(9, 20, 7);
    const VxpeReplaceColor565 fx = rx_fx(target, RREPL,
                                        VXPE_REPLACE_TOLERANCE_TOOL);
    static const struct rx_win arms[] = {
        {0, 0, RW, RH, 1},       {2, 1, 4, 3, 1},      {0, 0, 1, 1, 1},
        {RW - 1, RH - 1, 1, 1, 1}, {-3, -2, 6, 5, 1},  {RW - 2, RH - 2, 9, 9, 1},
        {-RW, -RH, RW + RH, RW + RH, 1},
        {0, 0, RW + 40, RH + 40, 1},
        {-RW, -RH, RW, RH, 0},   {RW, RH, 4, 4, 0},    {0, RH, RW, 3, 0},
        {RW, 0, 3, RH, 0},       {-RW - 2, 0, 3, RH, 0}, {0, 0, 0, RH, 0},
        {0, 0, RW, 0, 0},        {3, 3, -4, -4, 0},    {1 << 27, 1 << 27, 1 << 27, 1 << 27, 0},
        {-(1 << 27), -(1 << 27), 1 << 19, 1 << 19, 0},
    };
    static const int NARM = (int)(sizeof(arms) / sizeof(arms[0]));
    int arm;
    for (arm = 0; arm < NARM; ++arm) {
        const struct rx_win a = arms[arm];
        const int x0 = a.x < 0 ? 0 : a.x;
        const int y0 = a.y < 0 ? 0 : a.y;
        const long right = (long)a.x + a.w;
        const long bottom = (long)a.y + a.h;
        int x1 = right > RW ? RW : (int)right;
        int y1 = bottom > RH ? RH : (int)bottom;
        int col, row, bad = 0;
        if (x1 < x0) x1 = x0;
        if (y1 < y0) y1 = y0;
        rx_fill();
        if (a.draws) {
            memcpy(g_dst, g_src, sizeof(g_dst));
        } else {
            rx_clear_dst();
        }
        vxpe2d_replace_color_rect(g_src + RPITCH, g_dst + RPITCH, RW, RH, RPITCH,
                                  a.x, a.y, a.w, a.h, &fx);
        for (row = 0; row < RH; ++row) {
            for (col = 0; col < RW; ++col) {
                const int in = col >= x0 && col < x1 && row >= y0 && row < y1;
                if (a.draws && in) {
                    const int acc = rx_accepts(rx_s(col, row), target,
                                              VXPE_REPLACE_TOLERANCE_TOOL) != 0;
                    bad += rx_d(col, row) != (acc ? RREPL : rx_s(col, row));
                } else if (a.draws) {
                    bad += rx_d(col, row) != g_orig[(row + 1) * RPITCH + col];
                } else {
                    bad += rx_d(col, row) != 0u;
                }
            }
        }
        g_ctx = arm;
        if (bad) return 60;
        if (!rx_guard_ok(g_dst)) return 60;
    }
    return 0;
}

/* ---------------------------------------------------- stride and repeated passes */

static int rx_stride_and_repeats(void) {
    const uint16_t target = rx_pack(9, 20, 7);
    const int tol = VXPE_REPLACE_TOLERANCE_TOOL;
    const VxpeReplaceColor565 fx = rx_fx(target, RREPL, tol);
    static uint16_t tight[RW * RH];
    static uint16_t padded[RPITCH * RH];
    static uint16_t saved[RW * RH];
    int col, row, differs = 0;

    /* A padded plane and a tight one hold the same colours at the same cell
     * addresses, so with each one's own stride the two pictures have to match -
     * which is only true if the pitch was honoured on both calls. */
    rx_fill();
    for (row = 0; row < RH; ++row) {
        for (col = 0; col < RW; ++col) {
            tight[row * RW + col] = rx_s(col, row);
            padded[row * RPITCH + col] = rx_s(col, row);
            int k;
            for (k = RW; k < RPITCH; ++k) {
                padded[row * RPITCH + k] = RSENT;
            }
        }
    }
    vxpe2d_replace_color_rect(tight, tight, RW, RH, 0, 0, 0, RW, RH, &fx);
    vxpe2d_replace_color_rect(padded, padded, RW, RH, RPITCH, 0, 0, RW, RH, &fx);
    for (row = 0; row < RH; ++row) {
        for (col = 0; col < RW; ++col) {
            differs += tight[row * RW + col] != padded[row * RPITCH + col];
        }
    }
    g_ctx = differs;
    if (differs) return 70;
    /* A stride of 0 and a stride of the width are the same call, and a stride past
     * the width reads only its own rows. */
    {
        static uint16_t a[RW * RH];
        static uint16_t b[RW * RH];
        rx_fill();
        for (row = 0; row < RH; ++row) {
            for (col = 0; col < RW; ++col) {
                a[row * RW + col] = rx_s(col, row);
                b[row * RW + col] = rx_s(col, row);
            }
        }
        vxpe2d_replace_color_rect(a, a, RW, RH, RW, 0, 0, RW, RH, &fx);
        vxpe2d_replace_color_rect(b, b, RW, RH, 0, 0, 0, RW, RH, &fx);
        differs = 0;
        for (row = 0; row < RW * RH; ++row) {
            differs += a[row] != b[row];
        }
        if (differs) return 70;
        /* A stride wider than the width is a legal call: the pitch is shared by src
         * and dst, so both planes here carry the picture in their first RW cells and
         * padding in the rest. The picture must match the tight one and the padding
         * must never be written. */
        {
            static uint16_t wide_src[RPITCH * RH];
            static uint16_t wide_dst[RPITCH * RH];
            int touched = 0;
            rx_fill();
            for (row = 0; row < RH; ++row) {
                for (col = 0; col < RPITCH; ++col) {
                    wide_src[row * RPITCH + col] = col < RW ? rx_s(col, row) : 0x0000u;
                    wide_dst[row * RPITCH + col] = col < RW ? rx_s(col, row) : 0x0000u;
                }
            }
            vxpe2d_replace_color_rect(wide_src, wide_dst, RW, RH, RPITCH, 0, 0, RW,
                                      RH, &fx);
            for (row = 0; row < RH; ++row) {
                for (col = RW; col < RPITCH; ++col) {
                    touched += wide_dst[row * RPITCH + col] != 0x0000u;
                }
                for (col = 0; col < RW; ++col) {
                    differs += wide_dst[row * RPITCH + col] != tight[row * RW + col];
                }
            }
            g_ctx = touched * 256 + differs;
            if (touched || differs) return 70;
        }
    }
    /* A second identical pass is a no-op: an accepted cell already holds the
     * replacement and a rejected one is written with its own value. */
    {
        int i, first_replaced = 0;
        rx_fill();
        for (row = 0; row < RH; ++row) {
            for (col = 0; col < RW; ++col) {
                tight[row * RW + col] = rx_s(col, row);
            }
        }
        vxpe2d_replace_color_rect(tight, tight, RW, RH, 0, 0, 0, RW, RH, &fx);
        memcpy(saved, tight, sizeof(saved));
        vxpe2d_replace_color_rect(tight, tight, RW, RH, 0, 0, 0, RW, RH, &fx);
        differs = 0;
        for (i = 0; i < RW * RH; ++i) {
            differs += tight[i] != saved[i];
        }
        g_ctx = differs;
        if (differs) return 70;
        for (i = 0, first_replaced = 0; i < RW * RH; ++i) {
            first_replaced += saved[i] == RREPL;
        }
        g_ctx = first_replaced;
        /* The no-op claim is only interesting if the first pass replaced cells. */
        if (first_replaced < 1) return 70;
        /* Chaining a band that covers the first replacement moves the cells the
         * first pass only copied through as well, which is the reason a colour swap
         * needs a scratch colour. */
        {
            const VxpeReplaceColor565 chain = rx_fx(RREPL, 0x0F1Fu, tol);
            int wrong = 0, moved = 0;
            vxpe2d_replace_color_rect(tight, tight, RW, RH, 0, 0, 0, RW, RH, &chain);
            for (i = 0; i < RW * RH; ++i) {
                const int in = rx_accepts(saved[i], RREPL, tol) != 0;
                wrong += tight[i] != (in ? (uint16_t)0x0F1Fu : saved[i]);
                moved += tight[i] != saved[i];
            }
            g_ctx = wrong;
            if (wrong) return 70;
            g_ctx = moved;
            if (moved < first_replaced) return 70;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------- palettes */

/* Six entries, each named by the 565 colour it holds and the widened values of
 * that colour, so the counts below are arithmetic rather than a guess:
 *
 *   0x0000 black            widened   0,   0,   0
 *   0x9AD6 pack565(19,22,22) widened 156,  89, 156 - the target
 *   0x9AD6 again             two indices, one colour
 *   0xCC54 pack565(25,34,20) widened 206, 138, 165 - red by exactly 50
 *   0x18E1 pack565(3,7,1)    widened  25,  28,   8
 *   0xFFFF white            widened 255, 255, 255
 *
 * At the scale default of 50 the target's band is widened 106..206 on red and blue
 * and 39..139 on green, which takes entries 1, 2 and 3 and leaves black, the dark
 * green and white outside. */
static const uint16_t kPal[6] = {
    0x0000u, 0x9AD6u, 0x9AD6u, 0xCC54u, 0x18E1u, 0xFFFFu
};

static void rx_palette(VxpePalette2D* pal, int count) {
    int i;
    memset(pal, 0, sizeof(*pal));
    for (i = 0; i < count; ++i) {
        pal->color[i] = kPal[i % 6];
    }
    pal->count = (uint8_t)count;
}

static int rx_palette_rewrite(void) {
    const uint16_t target = 0x9AD6u;
    const int tol = VXPE_REPLACE_TOLERANCE_SCALE;
    const uint16_t repl = 0x0F1Fu;
    const VxpeReplaceColor565 fx = rx_fx(target, repl, tol);
    VxpePalette2D pal;
    uint16_t before[6];
    int i, want_written = 0;

    rx_palette(&pal, 6);
    memcpy(before, pal.color, sizeof(before));
    for (i = 0; i < 6; ++i) {
        want_written += rx_accepts(pal.color[i], target, tol) != 0;
    }
    g_ctx = want_written;
    if (want_written != 3) return 80;
    /* The band's own edges, from the widened values above: 156 - 50 = 106 and
     * 156 + 50 = 206, and 89 - 50 = 39 and 89 + 50 = 139. */
    {
        int lo = -1;
        if (rx_band(19, tol, 0, &lo) != 13 || lo != 13) return 80;
        if (rx_band(22, tol, 1, &lo) != 25 || lo != 10) return 80;
    }
    {
        const int written = vxpe_pal_replace_color(&pal, &fx);
        int wrong = 0;
        if (written != want_written) return 80;
        for (i = 0; i < 6; ++i) {
            const uint16_t want = rx_accepts(before[i], target, tol) ? repl : before[i];
            wrong += pal.color[i] != want;
        }
        g_ctx = wrong;
        if (wrong) return 80;
    }
    /* Past count nothing is read and nothing written: the tail keeps its garbage. */
    {
        VxpePalette2D one;
        int kept = 0;
        memset(&one, 0x3C, sizeof(one));
        one.count = 1;
        one.color[0] = target;
        g_ctx = 1;
        if (vxpe_pal_replace_color(&one, &fx) != 1) return 81;
        if (one.color[0] != 0x0F1Fu) return 81;
        for (i = 1; i < VXPE_PALETTE_MAX; ++i) {
            kept += one.color[i] != 0x3C3Cu;
        }
        if (kept) return 81;
        /* A count past the table is clamped twice over: it neither cancels the walk
         * nor lets it run past the entries the caller owns. The tail carries the same
         * colour as the table, so an unclamped walk finds matches out there and counts
         * them - a tail of garbage would read as nothing accepted and hide exactly the
         * overrun the clamp exists to stop. */
        {
            struct { VxpePalette2D pal; uint16_t tail[160]; } wrapped;
            int w, written;
            memset(&wrapped, 0x5C, sizeof(wrapped));
            for (w = 0; w < VXPE_PALETTE_MAX; ++w) {
                wrapped.pal.color[w] = target;
            }
            for (w = 0; w < 160; ++w) {
                wrapped.tail[w] = target;
            }
            wrapped.pal.count = 0xA0u;
            written = vxpe_pal_replace_color(&wrapped.pal, &fx);
            g_ctx = written;
            if (written != VXPE_PALETTE_MAX) return 82;
            for (w = 0; w < VXPE_PALETTE_MAX; ++w) {
                if (wrapped.pal.color[w] != repl) return 82;
            }
            for (w = 0; w < 160; ++w) {
                if (wrapped.tail[w] != target) return 82;
            }
            if (wrapped.pal.count != 0xA0u) return 82;
        }
    }
    /* Nulls, and the exact case. */
    {
        VxpeReplaceColor565 dead;
        VxpePalette2D pal2;
        int moved = 0;
        memset(&dead, 0, sizeof(dead));
        rx_palette(&pal2, 6);
        g_ctx = 3;
        if (vxpe_pal_replace_color(&pal2, NULL) != 0) return 82;
        if (vxpe_pal_replace_color(NULL, &fx) != 0) return 82;
        if (vxpe_pal_replace_color(&pal2, &dead) != 0) return 82;
        for (i = 0; i < 6; ++i) {
            static const uint16_t colors[6] = { 0x0000u, 0x9AD6u, 0x9AD6u, 0xCC54u,
                                                0x18E1u, 0xFFFFu };
            moved += pal2.color[i] != colors[i];
        }
        if (moved) return 82;
        /* Exact tolerance hits the two duplicates and nothing else. */
        {
            const VxpeReplaceColor565 one_tol = rx_fx(target, 0x0F1Fu,
                                                     VXPE_REPLACE_TOLERANCE_SELECT);
            rx_palette(&pal2, 6);
            g_ctx = 4;
            if (vxpe_pal_replace_color(&pal2, &one_tol) != 2) return 82;
            if (pal2.color[3] != 0xCC54u) return 82;
        }
    }
    return 0;
}

/* ---------------------------------------------------------------- index planes */

#define IW 9
#define IH 6
#define IPITCH 12
#define IROWS (IH + 2)
#define ICELLS (IPITCH * IROWS)
#define ITRANSPARENT 0u
#define ISTALE 250u
#define IDST 2u

static uint8_t g_idx[ICELLS];

static uint8_t rx_idx(int col, int row) {
    return g_idx[(row + 1) * IPITCH + col];
}

static void rx_build_idx(void) {
    int col, row, i;
    for (i = 0; i < ICELLS; ++i) {
        g_idx[i] = 0x3Cu;
    }
    for (row = 0; row < IH; ++row) {
        for (col = 0; col < IW; ++col) {
            unsigned idx = (unsigned)((row * IW + col * 3) % 6);
            if ((col * 2 + row * 3) % 7 == 1) {
                idx = ITRANSPARENT;
            }
            if ((col + row * 2) % 5 == 4) {
                idx = ISTALE;
            }
            g_idx[(row + 1) * IPITCH + col] = (uint8_t)idx;
        }
    }
}

static int rx_idx_guard_ok(void) {
    int i;
    for (i = 0; i < ICELLS; ++i) {
        const int guard = (i < IPITCH) || (i >= IPITCH * (IH + 1))
                          || ((i % IPITCH) >= IW);
        if (guard && g_idx[i] != 0x3Cu) {
            return 0;
        }
    }
    return 1;
}

static int rx_idx_changed(const uint8_t* before) {
    int n = 0, col, row;
    for (row = 0; row < IH; ++row) {
        for (col = 0; col < IW; ++col) {
            n += rx_idx(col, row) != before[(row + 1) * IPITCH + col];
        }
    }
    return n;
}

static int rx_index_rect(void) {
    const uint16_t target = 0x9AD6u;
    const int tol = VXPE_REPLACE_TOLERANCE_TOOL;
    const VxpeReplaceColor565 fx = rx_fx(target, 0x0F1Fu, tol);
    VxpePalette2D pal;
    static uint8_t before[ICELLS];
    static uint8_t whole[ICELLS];
    int col, row, wrong = 0, changed = 0;

    rx_palette(&pal, 6);
    /* Which entries the band accepts, as indices: 1 and 2 are the target and 3 is
     * inside on all three channels. */
    {
        int accepted[6];
        for (col = 0; col < 6; ++col) {
            accepted[col] = rx_accepts(pal.color[col], target, tol) != 0;
        }
        g_ctx = 0;
        if (!accepted[1] || !accepted[2] || !accepted[3]) return 90;
        if (accepted[0] || accepted[4] || accepted[5]) return 90;
    }
    /* The whole plane, byte by byte against the reference remap. */
    rx_build_idx();
    memcpy(before, g_idx, sizeof(before));
    vxpe_pal_replace_index_rect(g_idx + IPITCH, IW, IH, IPITCH, 0, 0, IW, IH, &pal,
                                &fx, ITRANSPARENT, IDST);
    for (row = 0; row < IH; ++row) {
        for (col = 0; col < IW; ++col) {
            const uint8_t b = before[(row + 1) * IPITCH + col];
            const int skippable = b == ITRANSPARENT || b >= pal.count;
            const uint8_t want = !skippable
                                    && rx_accepts(pal.color[b], target, tol) != 0
                                    ? IDST
                                    : b;
            wrong += rx_idx(col, row) != want;
            changed += want != b;
        }
    }
    g_ctx = wrong;
    if (wrong) return 90;
    if (rx_idx_changed(before) != changed) return 90;
    if (changed < 1) return 90;
    if (!rx_idx_guard_ok()) return 91;

    /* A hole never moves, even when the recolour aims at its own colour, and a
     * stale byte is never read as a palette entry. Entry 0 is black, so a zero
     * tolerance on black is exactly the case where an implementation without the
     * hole test repaints every hole. */
    {
        const VxpeReplaceColor565 hole = rx_fx(0x0000u, 0x0F1Fu, 0);
        int holes = 0, holes_moved = 0, stale = 0, stale_moved = 0;
        rx_build_idx();
        memcpy(before, g_idx, sizeof(before));
        vxpe_pal_replace_index_rect(g_idx + IPITCH, IW, IH, IPITCH, 0, 0, IW, IH,
                                    &pal, &hole, ITRANSPARENT, IDST);
        for (row = 0; row < IH; ++row) {
            for (col = 0; col < IW; ++col) {
                const uint8_t b = before[(row + 1) * IPITCH + col];
                if (b == ITRANSPARENT) {
                    ++holes;
                    holes_moved += rx_idx(col, row) != ITRANSPARENT;
                }
                if (b == ISTALE) {
                    ++stale;
                    stale_moved += rx_idx(col, row) != ISTALE;
                }
            }
        }
        g_ctx = holes * 4 + stale;
        if (holes < 1 || stale < 1) return 91;
        if (holes_moved || stale_moved) return 91;
        /* And the transparent slot as a destination is refused: the call would turn
         * a recolour into an erase. */
        rx_build_idx();
        memcpy(before, g_idx, sizeof(before));
        vxpe_pal_replace_index_rect(g_idx + IPITCH, IW, IH, IPITCH, 0, 0, IW, IH,
                                    &pal, &fx, ITRANSPARENT, ITRANSPARENT);
        g_ctx = 2;
        if (rx_idx_changed(before) != 0) return 92;
        /* A destination past the palette's count likewise. */
        vxpe_pal_replace_index_rect(g_idx + IPITCH, IW, IH, IPITCH, 0, 0, IW, IH,
                                    &pal, &fx, ITRANSPARENT, pal.count);
        if (rx_idx_changed(before) != 0) return 92;
        vxpe_pal_replace_index_rect(g_idx + IPITCH, IW, IH, IPITCH, 0, 0, IW, IH,
                                    &pal, &fx, ITRANSPARENT,
                                    (uint8_t)(VXPE_PALETTE_MAX - 1));
        if (rx_idx_changed(before) != 0) return 92;
        /* An empty palette resolves neither an index nor a destination. */
        {
            VxpePalette2D none;
            memset(&none, 0, sizeof(none));
            vxpe_pal_replace_index_rect(g_idx + IPITCH, IW, IH, IPITCH, 0, 0, IW, IH,
                                        &none, &fx, ITRANSPARENT, 1);
            if (rx_idx_changed(before) != 0) return 92;
        }
    }
    /* Windows: the whole-plane reference above is `before`'s remap, so a clipped
     * call can be checked inside against it and outside against the untouched
     * bytes. */
    rx_build_idx();
    memcpy(whole, g_idx, sizeof(whole));
    vxpe_pal_replace_index_rect(whole + IPITCH, IW, IH, IPITCH, 0, 0, IW, IH, &pal,
                                &fx, ITRANSPARENT, IDST);
    {
        static const struct rx_win wins[] = {
            {0, 0, IW, IH, 1},   {2, 1, 3, 2, 1},      {0, 0, 1, 1, 1},
            {IW - 1, IH - 1, 1, 1, 1}, {-4, -3, 6, 5, 1},
            {IW - 2, IH - 2, 7, 7, 1}, {-IW, -IH, IW, IH, 0},
            {IW, IH, 3, 3, 0},   {0, 0, 0, 0, 0},      {2, 2, -3, 9, 0},
            {0, IH, IW, 2, 0},
        };
        static const int NWIN = (int)(sizeof(wins) / sizeof(wins[0]));
        int arm;
        for (arm = 0; arm < NWIN; ++arm) {
            const struct rx_win a = wins[arm];
            const int x0 = a.x < 0 ? 0 : a.x;
            const int y0 = a.y < 0 ? 0 : a.y;
            long right = (long)a.x + a.w;
            long bottom = (long)a.y + a.h;
            int x1 = right > IW ? IW : (int)right;
            int y1 = bottom > IH ? IH : (int)bottom;
            int bad = 0;
            if (x1 < x0) x1 = x0;
            if (y1 < y0) y1 = y0;
            rx_build_idx();
            memcpy(before, g_idx, sizeof(before));
            vxpe_pal_replace_index_rect(g_idx + IPITCH, IW, IH, IPITCH, a.x, a.y,
                                        a.w, a.h, &pal, &fx, ITRANSPARENT, IDST);
            for (row = 0; row < IH; ++row) {
                for (col = 0; col < IW; ++col) {
                    const int in = a.draws && col >= x0 && col < x1
                                   && row >= y0 && row < y1;
                    if (in) {
                        bad += rx_idx(col, row)
                               != whole[(row + 1) * IPITCH + col];
                    } else {
                        bad += rx_idx(col, row)
                               != before[(row + 1) * IPITCH + col];
                    }
                }
            }
            g_ctx = arm;
            if (bad) return 93;
            if (!rx_idx_guard_ok()) return 93;
        }
    }
    /* Bad arguments and a narrow stride. */
    {
        static uint8_t tight[IW * IH];
        int differs = 0;
        rx_build_idx();
        memcpy(before, g_idx, sizeof(before));
        vxpe_pal_replace_index_rect(NULL, IW, IH, IPITCH, 0, 0, IW, IH, &pal, &fx,
                                    ITRANSPARENT, IDST);
        vxpe_pal_replace_index_rect(g_idx + IPITCH, IW, IH, IPITCH, 0, 0, IW, IH,
                                    NULL, &fx, ITRANSPARENT, IDST);
        vxpe_pal_replace_index_rect(g_idx + IPITCH, IW, IH, IPITCH, 0, 0, IW, IH,
                                    &pal, NULL, ITRANSPARENT, IDST);
        vxpe_pal_replace_index_rect(g_idx + IPITCH, 0, IH, IPITCH, 0, 0, IW, IH,
                                    &pal, &fx, ITRANSPARENT, IDST);
        vxpe_pal_replace_index_rect(g_idx + IPITCH, IW, 0, IPITCH, 0, 0, IW, IH,
                                    &pal, &fx, ITRANSPARENT, IDST);
        vxpe_pal_replace_index_rect(g_idx + IPITCH, IW, IH, IW - 2, 0, 0, IW, IH,
                                    &pal, &fx, ITRANSPARENT, IDST);
        g_ctx = 1;
        if (rx_idx_changed(before) != 0) return 94;
        /* The same colours on a tight pitch remap identically. */
        rx_build_idx();
        for (row = 0; row < IH; ++row) {
            for (col = 0; col < IW; ++col) {
                tight[row * IW + col] = rx_idx(col, row);
            }
        }
        vxpe_pal_replace_index_rect(tight, IW, IH, 0, 0, 0, IW, IH, &pal, &fx,
                                    ITRANSPARENT, IDST);
        rx_build_idx();
        vxpe_pal_replace_index_rect(g_idx + IPITCH, IW, IH, IPITCH, 0, 0, IW, IH,
                                    &pal, &fx, ITRANSPARENT, IDST);
        for (row = 0; row < IH; ++row) {
            for (col = 0; col < IW; ++col) {
                differs += rx_idx(col, row) != tight[row * IW + col];
            }
        }
        g_ctx = differs;
        if (differs) return 94;
    }
    return 0;
}

/* -------------------------------------------------------------- editor's units */

static int rx_editor_units(void) {
    /* The three macros are the editor's floats times 255. */
    if (VXPE_REPLACE_TOLERANCE_TOOL != 100) return 110;
    if (VXPE_REPLACE_TOLERANCE_SCALE != 50) return 110;
    if (VXPE_REPLACE_TOLERANCE_SELECT != 1) return 110;
    if ((int)(0.392157 * 255.0 + 0.5) != VXPE_REPLACE_TOLERANCE_TOOL) return 110;
    if ((int)(0.196078 * 255.0 + 0.5) != VXPE_REPLACE_TOLERANCE_SCALE) return 110;
    if ((int)(0.003 * 255.0 + 0.5) != VXPE_REPLACE_TOLERANCE_SELECT) return 110;

    /* A wider slider can only ever accept more: every channel's band grows outward
     * and never inward over all 256 settings. This is the law that lets the core
     * take the first and last accepted code instead of collecting a set. */
    {
        int tol, prev_lo_r = 32, prev_hi_r = -1, prev_lo_g = 64, prev_hi_g = -1;
        int prev_lo_b = 32, prev_hi_b = -1, prev_volume = 0;
        const uint16_t target = rx_pack(11, 45, 20);
        for (tol = 0; tol <= 255; ++tol) {
            const VxpeReplaceColor565 t = rx_fx(target, RREPL, tol);
            const int lo_r = t.lo_r, hi_r = t.lo_r + t.n_r;
            const int lo_g = t.lo_g, hi_g = t.lo_g + t.n_g;
            const int lo_b = t.lo_b, hi_b = t.lo_b + t.n_b;
            const int volume = t.n_r * t.n_g * t.n_b;
            g_ctx = tol;
            if (lo_r > prev_lo_r || hi_r < prev_hi_r || lo_g > prev_lo_g
                || hi_g < prev_hi_g || lo_b > prev_lo_b || hi_b < prev_hi_b
                || volume < prev_volume) {
                return 111;
            }
            /* And the stored band is the solved one, at every setting: three calls,
             * one per field, each compared against both the count and the origin. */
            {
                int lo5r = -1, lo6 = -1, lo5b = -1;
                const int n5r = rx_band(11, tol, 0, &lo5r);
                const int n6 = rx_band(45, tol, 1, &lo6);
                const int n5b = rx_band(20, tol, 0, &lo5b);
                if (t.n_r != n5r || t.lo_r != lo5r) return 111;
                if (t.n_g != n6 || t.lo_g != lo6) return 111;
                if (t.n_b != n5b || t.lo_b != lo5b) return 111;
            }
            prev_lo_r = lo_r;
            prev_hi_r = hi_r;
            prev_lo_g = lo_g;
            prev_hi_g = hi_g;
            prev_lo_b = lo_b;
            prev_hi_b = hi_b;
            prev_volume = volume;
        }
        g_ctx = 255;
        if (prev_lo_r != 0 || prev_hi_r != 32) return 111;
        if (prev_lo_g != 0 || prev_hi_g != 64) return 111;
        if (prev_lo_b != 0 || prev_hi_b != 32) return 111;
        if (prev_volume != 32 * 64 * 32) return 111;
    }
    /* What the struct keeps: the slider value itself, and both colours. */
    {
        const VxpeReplaceColor565 fx = rx_fx(0x2D47u, RREPL,
                                            VXPE_REPLACE_TOLERANCE_SCALE);
        g_ctx = 0;
        if (fx.tolerance != VXPE_REPLACE_TOLERANCE_SCALE) return 112;
        if (fx.target != 0x2D47u) return 112;
        if (fx.replacement != RREPL) return 112;
        if (fx.spare != 0u) return 112;
        /* The same target one step down the slider cannot have a wider band, and
         * one step up cannot have a narrower one. */
        {
            const VxpeReplaceColor565 less = rx_fx(0x2D47u, RREPL, 49);
            const VxpeReplaceColor565 more = rx_fx(0x2D47u, RREPL, 51);
            if (less.n_r > fx.n_r || less.n_g > fx.n_g || less.n_b > fx.n_b) {
                return 112;
            }
            if (more.n_r < fx.n_r || more.n_g < fx.n_g || more.n_b < fx.n_b) {
                return 112;
            }
            if (more.n_r == less.n_r && more.n_g == less.n_g
                && more.n_b == less.n_b) {
                return 112; /* the slider must actually move something */
            }
        }
    }
    return 0;
}

/* --------------------------------------------------------------- widened tables */

/* The two widening tables are the core's own mapping restated as data, checked here
 * against the split arithmetic and against the closed-form band in one pass. */
static int rx_widening(void) {
    static const uint8_t w5[32] = {
          0,   8,  16,  25,  33,  41,  49,  58,
         66,  74,  82,  90,  99, 107, 115, 123,
        132, 140, 148, 156, 165, 173, 181, 189,
        197, 206, 214, 222, 230, 239, 247, 255
    };
    static const uint8_t w6[64] = {
          0,   4,   8,  12,  16,  20,  24,  28,
         32,  36,  40,  45,  49,  53,  57,  61,
         65,  69,  73,  77,  81,  85,  89,  93,
         97, 101, 105, 109, 113, 117, 121, 125,
        130, 134, 138, 142, 146, 150, 154, 158,
        162, 166, 170, 174, 178, 182, 186, 190,
        194, 198, 202, 206, 210, 215, 219, 223,
        227, 231, 235, 239, 243, 247, 251, 255
    };
    int c, min5 = 255, max5 = 0, min6 = 255, max6 = 0;
    g_ctx = 0;
    for (c = 0; c < 32; ++c) {
        if (rx_w5(c) != w5[c]) return 120;
    }
    for (c = 0; c < 64; ++c) {
        if (rx_w6(c) != w6[c]) return 120;
    }
    /* The step minima are what make every tolerance under four the exact-colour
     * case, so they are measured here rather than asserted in prose. */
    for (c = 0; c + 1 < 32; ++c) {
        const int gap = w5[c + 1] - w5[c];
        if (gap < min5) min5 = gap;
        if (gap > max5) max5 = gap;
    }
    for (c = 0; c + 1 < 64; ++c) {
        const int gap = w6[c + 1] - w6[c];
        if (gap < min6) min6 = gap;
        if (gap > max6) max6 = gap;
    }
    g_ctx = 1;
    if (min5 != 8 || max5 != 9) return 120;
    if (min6 != 4 || max6 != 5) return 120;
    /* Under the narrowest step, every band is one code, and the predicate accepts
     * exactly one colour of 65536. */
    for (c = 0; c < min6; ++c) {
        const uint16_t target = rx_pack(3 * c + 4, 9 * c + 7, 5 * c + 2);
        const VxpeReplaceColor565 fx = rx_fx(target, RREPL, c);
        int i, matched = 0, which = 0;
        g_ctx = c;
        if (fx.n_r != 1 || fx.n_g != 1 || fx.n_b != 1) return 121;
        for (i = 0; i <= 0xFFFF; ++i) {
            if (vxpe_replace_color_match565(&fx, (uint16_t)i)) {
                ++matched;
                which = i;
            }
        }
        if (matched != 1 || which != (int)target) return 121;
    }
    return 0;
}

int main(void) {
    int code;
    code = rx_struct_surface();
    if (code) return rx_finish(code);
    code = rx_widening();
    if (code) return rx_finish(code);
    code = rx_band_sweep();
    if (code) return rx_finish(code);
    code = rx_golden_bands();
    if (code) return rx_finish(code);
    code = rx_rejects();
    if (code) return rx_finish(code);
    code = rx_rect_differential();
    if (code) return rx_finish(code);
    code = rx_windows();
    if (code) return rx_finish(code);
    code = rx_stride_and_repeats();
    if (code) return rx_finish(code);
    code = rx_palette_rewrite();
    if (code) return rx_finish(code);
    code = rx_index_rect();
    if (code) return rx_finish(code);
    code = rx_editor_units();
    if (code) return rx_finish(code);
    printf("PASS_ALL vxpe_replace2d_c_api\n");
    return 0;
}
