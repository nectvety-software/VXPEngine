/*
 * C99 gate for VxpToneMap2D.
 *
 * Compiled as C99, not C++: a game written against the default C template
 * includes graphics/VxpToneMap2D.h, declares a VxpePosterize2D on the stack and
 * fills it by hand when it wants a cached effect init() has already built once.
 * make_fx() names every field in declaration order, so a struct that only
 * assembles under a C++ initialiser, a header that stops parsing as C, or a field
 * that silently grows past the 260 bytes the LUT budget promises fails here
 * instead of in someone's release build.
 *
 * The expectations are a second transcription, deliberately written as different
 * arithmetic from the C++ regression so the two gates can disagree:
 *
 *   - the colors 8 / dither_q8 64 rows are the literal rows of
 *     Posterize.gdshaderinc:21-27 emitted from the shader's own rationals by
 *     tmp/golden_emit.py, which never invokes the port;
 *   - the band law of GradientMap.gdshaderinc:14 is checked by cross
 *     multiplication - idx is the band whose interval contains the luma - instead
 *     of by a divide or a search loop;
 *   - the luma anchors are the Q8 weights (55, 183, 18) hand-evaluated on the
 *     four pure colours, and the sweep grades against tenths-of-a-milli weights
 *     with the one-step tolerance the docs cite (measured: 12089 of the 65536
 *     colours sit one step off, none two - tmp/tm_off1.c re-measures that);
 *   - the ramp anchors come from the exact per-channel lerp of
 *     tmp/tonemap_oracle.py.
 *
 * Failure codes stay under 256. A git-bash `$?` masks the exit status to eight
 * bits, so a code like 303 reads back as 47 and sends you hunting for a gate that
 * never existed.
 *
 * The level counts, differing-cell counts and non-fixed-point counts are the
 * measured laws recorded in the header: colors + 1 bands across the authored
 * range, an offset that moves the rounding tie rather than the band index, and
 * band aliasing only once the level step drops below the channel's own grid.
 */
#include "graphics/VxpPalette2D.h"
#include "graphics/VxpRender2D.h"
#include "graphics/VxpToneMap2D.h"

#include <stddef.h>
#include <string.h>

#define TW 20
#define TH 14
#define TGUARD 512
#define TSENT 0xA5A5u
#define PSENT 0x5Au

/* Rows of Posterize.gdshaderinc:21-27 at colors 8, dither_intensity 0.125. */
static const uint8_t c_gold8_r_minus[32] = {
    0, 0, 0, 4, 4, 4, 4, 8, 8, 8, 8, 12, 12, 12, 12, 16,
    16, 16, 19, 19, 19, 19, 23, 23, 23, 23, 27, 27, 27, 27, 31, 31
};
static const uint8_t c_gold8_r_plus[32] = {
    0, 0, 4, 4, 4, 4, 8, 8, 8, 8, 12, 12, 12, 12, 16, 16,
    16, 19, 19, 19, 19, 23, 23, 23, 23, 27, 27, 27, 27, 31, 31, 31
};
static const uint8_t c_gold8_g_minus[64] = {
    0, 0, 0, 0, 0, 8, 8, 8, 8, 8, 8, 8, 8, 16, 16, 16,
    16, 16, 16, 16, 16, 24, 24, 24, 24, 24, 24, 24, 24, 32, 32, 32,
    32, 32, 32, 32, 32, 39, 39, 39, 39, 39, 39, 39, 39, 47, 47, 47,
    47, 47, 47, 47, 47, 55, 55, 55, 55, 55, 55, 55, 55, 63, 63, 63
};
static const uint8_t c_gold8_g_plus[64] = {
    0, 0, 0, 8, 8, 8, 8, 8, 8, 8, 8, 16, 16, 16, 16, 16,
    16, 16, 16, 24, 24, 24, 24, 24, 24, 24, 24, 32, 32, 32, 32, 32,
    32, 32, 32, 39, 39, 39, 39, 39, 39, 39, 39, 47, 47, 47, 47, 47,
    47, 47, 47, 55, 55, 55, 55, 55, 55, 55, 55, 63, 63, 63, 63, 63
};

/* The core's own widening, restated here so the luma anchors can be derived
 * without calling anything in VxpToneMap2D. */
static int c_widen5(int code) {
    return (code * 255 + 15) / 31;
}

static int c_widen6(int code) {
    return (code * 255 + 31) / 63;
}

static void c_channels(uint16_t code, int* r, int* g, int* b) {
    *r = c_widen5((code >> 11) & 31u);
    *g = c_widen6((code >> 5) & 63u);
    *b = c_widen5(code & 31u);
}

/* 0.2126 r + 0.7152 g + 0.0722 b at one more digit than the Q8 weights, rounded
 * to the nearest byte: a different series than (55, 183, 18)/256, so a weight
 * typed wrong by one digit is caught rather than repeated. */
static int c_luma_milli(int r, int g, int b) {
    return (2126 * r + 7152 * g + 722 * b + 5000) / 10000;
}

/* The band law without a divide: idx is the band whose half-open interval
 * [idx * 255 / count, (idx + 1) * 255 / count) contains luma / 255. Crossed over,
 * that is two comparisons and no rounding at all. Exactly one band holds for
 * every luma when count >= 1, which is what makes it a reference. */
static int c_band_holds(int idx, int luma, int count) {
    return idx * 255 <= luma * count && (idx + 1) * 255 > luma * count;
}

/* The band the clamped sampler picks, found by the law rather than by a divide.
 * Exactly one band holds for every luma under 255; luma 255 holds none, because
 * its coordinate is the ramp's end and repeat_disable answers with the last
 * entry, so that is the value returned when the search finds nothing. */
static int c_band_of(int luma, int count) {
    int k, want = count > 0 ? count - 1 : 0;
    for (k = 0; k < count; ++k) {
        if (c_band_holds(k, luma, count)) want = k;
    }
    return want;
}

/* Every field named, in declaration order - the point of the file. */
static VxpePosterize2D make_fx(const uint8_t* red_minus, const uint8_t* red_plus,
                               const uint8_t* green_minus,
                               const uint8_t* green_plus, uint8_t colors,
                               uint16_t dither_q8) {
    VxpePosterize2D fx;
    memcpy(fx.r[0], red_minus, 32);
    memcpy(fx.r[1], red_plus, 32);
    memcpy(fx.g[0], green_minus, 64);
    memcpy(fx.g[1], green_plus, 64);
    /* Blue shares red's row: the shader runs the same expression on all three
     * channels and only the channel width differs. */
    memcpy(fx.b[0], red_minus, 32);
    memcpy(fx.b[1], red_plus, 32);
    fx.colors = colors;
    fx.dither_q8 = dither_q8;
    return fx;
}

/* --- the indexed gradient map ------------------------------------------------- */

/* The 8- and 16-step vxpe_pal_ramp() output for base 0xC6F5 under the default
 * preset, transcribed literally (tmp/pg_probe4.c) so this gate does not inherit
 * VxpPalette2D's ramp to prove VxpToneMap2D's map. */
static const uint16_t c_ramp8[8] = {0x4245u, 0x5B46u, 0x7468u, 0x858Au,
                                    0x960Eu, 0xAE92u, 0xC716u, 0xDF9Bu};
static const uint16_t c_ramp16[16] = {
    0x4245u, 0x52C5u, 0x5B46u, 0x63C7u, 0x7448u, 0x7CC9u, 0x854Au, 0x8DABu,
    0x95EDu, 0x9E2Fu, 0xA671u, 0xAEB3u, 0xB6F5u, 0xC737u, 0xCF59u, 0xDF9Bu};

/* The 32-entry 5-bit grey palette, each entry widened and re-narrowed by hand. */
static const uint16_t c_grey32[32] = {
    0x0000u, 0x0841u, 0x1082u, 0x18C3u, 0x2104u, 0x2945u, 0x3186u, 0x39C7u,
    0x4208u, 0x4A49u, 0x528Au, 0x5ACBu, 0x630Cu, 0x6B4Du, 0x738Eu, 0x7BCFu,
    0x8430u, 0x8C71u, 0x94B2u, 0x9CF3u, 0xA534u, 0xAD75u, 0xB5B6u, 0xBDF7u,
    0xC638u, 0xCE79u, 0xD6BAu, 0xDEFBu, 0xE73Cu, 0xEF7Du, 0xF7BEu, 0xFFFFu};

/* The resulting index LUTs, measured (tmp/pg_probe.cpp, tmp/pg_probe3.cpp): four
 * greys to a band at 8 steps, two at 16. */
static const uint8_t c_pal8_lut[32] = {
    0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3,
    4, 4, 4, 4, 5, 5, 5, 5, 6, 6, 6, 6, 7, 7, 7, 7};
static const uint8_t c_pal16_lut[32] = {
    0,  0,  1,  1,  2,  2,  3,  3,  4,  4,  5,  5,  6,  6,  7,  7,
    8,  8,  9,  9,  10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15};

/* Every field named, in declaration order. A header that reorders them, or a LUT
 * that turns out narrower than the R8 plane it indexes, fails to compile here. */
static VxpePalGradientMap make_pmap(const uint8_t* lut32, const uint16_t* ramp,
                                    int ramp_count, uint8_t src_count,
                                    uint8_t dst_count, uint8_t transparent) {
    VxpePalGradientMap fx;
    int i;
    for (i = 0; i < 256; ++i) {
        fx.index_of[i] = i < src_count ? lut32[i] : (uint8_t)i;
    }
    for (i = 0; i < VXPE_PALETTE_MAX; ++i) {
        fx.ramp[i] = i < ramp_count ? ramp[i] : 0u;
    }
    fx.src_count = (uint8_t)src_count;
    fx.ramp_count = (uint8_t)ramp_count;
    fx.dst_count = (uint8_t)dst_count;
    fx.transparent = transparent;
    return fx;
}

/* Nearest palette entry, found by hand from the widened channel codes with the
 * core's 2*dR^2 + 4*dG^2 + dB^2 metric - first minimum wins a tie - without
 * calling vxpe_pal_index(). */
static int c_snap(const VxpePalette2D* p, uint16_t color) {
    int r, g, b, best = 0, i;
    long best_d = -1;
    c_channels(color, &r, &g, &b);
    for (i = 0; i < p->count; ++i) {
        int pr, pg, pb;
        long dr, dg, db, d;
        c_channels(p->color[i], &pr, &pg, &pb);
        dr = r - pr;
        dg = g - pg;
        db = b - pb;
        d = 2 * dr * dr + 4 * dg * dg + db * db;
        if (best_d < 0 || d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

static uint8_t pguarded[TGUARD + TW * TH + TGUARD];
static uint8_t* const pplane = pguarded + TGUARD;
static uint8_t pbefore[TW * TH];

static void preset_pattern(int modulo) {
    int i;
    for (i = 0; i < TGUARD; ++i) {
        pguarded[i] = PSENT;
        pguarded[TGUARD + TW * TH + i] = PSENT;
    }
    for (i = 0; i < TW * TH; ++i) {
        pplane[i] = modulo ? (uint8_t)(i & 31) : (uint8_t)i;
    }
}

static int pguard_dirty(void) {
    int i;
    for (i = 0; i < TGUARD; ++i) {
        if (pguarded[i] != PSENT || pguarded[TGUARD + TW * TH + i] != PSENT) {
            return 1;
        }
    }
    return 0;
}

static uint16_t tguarded[TGUARD + TW * TH + TGUARD];
static uint16_t* const tfb = tguarded + TGUARD;
static uint16_t tout[256];
static uint16_t tbefore[TW * TH];

static void treset(uint16_t base) {
    int i;
    for (i = 0; i < TGUARD + TW * TH + TGUARD; ++i) {
        tguarded[i] = base;
    }
}

static void tfill(uint16_t value) {
    int i;
    for (i = 0; i < TW * TH; ++i) tfb[i] = value;
}

static int tguard_dirty(void) {
    int i;
    for (i = 0; i < TGUARD; ++i) {
        if (tguarded[i] != TSENT || tguarded[TGUARD + TW * TH + i] != TSENT) {
            return 1;
        }
    }
    return 0;
}

/* Pixels that differ from the value the frame held before the call. */
static int tchanged(uint16_t before) {
    int i, n = 0;
    for (i = 0; i < TW * TH; ++i) {
        n += tfb[i] != before;
    }
    return n;
}

static int count_levels(const uint8_t* row_values, int n) {
    unsigned char seen[64];
    int i, out = 0;
    memset(seen, 0, sizeof(seen));
    for (i = 0; i < n; ++i) {
        if (!seen[row_values[i]]) {
            seen[row_values[i]] = 1;
            ++out;
        }
    }
    return out;
}

static int count_differing(const uint8_t* a, const uint8_t* b, int n) {
    int i, out = 0;
    for (i = 0; i < n; ++i) {
        out += a[i] != b[i];
    }
    return out;
}

/* Cells that are not a fixed point of their own row - the band aliasing the
 * header's fact 2 describes, counted instead of asserted away. */
static int count_not_fixed(const uint8_t* row_values, int n) {
    int i, out = 0;
    for (i = 0; i < n; ++i) {
        out += row_values[row_values[i]] != row_values[i];
    }
    return out;
}

int main(void) {
    VxpePosterize2D fx;
    VxpePosterize2D hand;
    VxpeGradientMap2D map;
    static const uint16_t ramp5[5] = {0x0000u, 0x4A29u, 0x8C51u, 0xBDF7u,
                                      0xFFFFu};
    int i, j, r, g, b, n;

    /* ---- the struct surface ---------------------------------------------- */

    /* 256 bytes of LUT plus the two uniform fields, on any target: a widened
     * field or a third parity half would blow the budget the header promises. */
    if (sizeof(VxpePosterize2D) != 260u) return 1;
    if (sizeof(fx.r) != 64u || sizeof(fx.g) != 128u || sizeof(fx.b) != 64u) return 2;

    /* [0] is the minus-offset half and [1] the plus-offset half, and the field
     * order is r, g, b, colors, dither_q8. Filling the struct by hand from the
     * shader rows and getting init()'s rows back is what proves both. */
    if (!vxpe_posterize_init(&fx, 8, 64)) return 3;
    hand = make_fx(c_gold8_r_minus, c_gold8_r_plus, c_gold8_g_minus,
                   c_gold8_g_plus, 8, 64);
    if (memcmp(hand.r, fx.r, sizeof(fx.r)) != 0) return 4;
    if (memcmp(hand.g, fx.g, sizeof(fx.g)) != 0) return 5;
    if (memcmp(hand.b, fx.b, sizeof(fx.b)) != 0) return 6;
    if (hand.colors != fx.colors || hand.dither_q8 != fx.dither_q8) return 7;
    /* And the two structs must draw identically, not merely compare equal. */
    if (vxpe_posterize_color(&hand, 0x7BEFu, 1)
        != vxpe_posterize_color(&fx, 0x7BEFu, 1)) return 8;

    /* ---- luma ------------------------------------------------------------- */

    /* The Q8 weights sum to 256, so white is 255 and black 0 with no second
     * clamp, and a pure channel returns its own weight: those corners are the
     * whole argument for Q8 over the usual Q16 triple. */
    if (vxpe_luma709_565(0x0000u) != 0u) return 10;
    if (vxpe_luma709_565(0xFFFFu) != 255u) return 11;
    if (vxpe_luma709_565(0xF800u) != 55u) return 12;
    if (vxpe_luma709_565(0x07E0u) != 182u) return 13;
    if (vxpe_luma709_565(0x001Fu) != 18u) return 14;

    /* Over every RGB565 colour the Q8 luma stays one step off the more precise
     * weights and never two (measured: 12089 of 65536 off by one). A weight typed
     * wrong by one digit moves that to two steps long before the count changes.
     * Monotonicity in each channel is checked in the same sweep, because a luma
     * that is not monotone bins colours at random. */
    for (n = 0; n <= 0xFFFF; ++n) {
        uint8_t luma;
        int ref, delta;
        c_channels((uint16_t)n, &r, &g, &b);
        luma = vxpe_luma709_565((uint16_t)n);
        ref = c_luma_milli(r, g, b);
        delta = (int)luma - ref;
        if (delta < 0) delta = -delta;
        if (delta > 1) return 15;
        /* One step up each field, guarded on that field's own top code: blue is
         * bits 0..4, green 5..10, red 11..15. A mask off by one field lets the
         * neighbour carry into the next channel and darkens the colour, which
         * reads as a broken weight rather than as a broken test. */
        if ((n & 31u) != 31u) {
            if (vxpe_luma709_565((uint16_t)(n + 1)) < luma) return 16;
        }
        if ((n & 0x7E0u) != 0x7E0u) {
            if (vxpe_luma709_565((uint16_t)(n + 32)) < luma) return 17;
        }
        if ((n & 0xF800u) != 0xF800u) {
            if (vxpe_luma709_565((uint16_t)(n + 2048)) < luma) return 18;
        }
    }

    /* ---- the ramp index --------------------------------------------------- */

    {
        static const int counts[10] = {1, 2, 3, 5, 8, 16, 32, 64, 128, 255};
        int k;
        for (k = 0; k < 10; ++k) {
            const int count = counts[k];
            unsigned char hit[256];
            memset(hit, 0, sizeof(hit));
            for (i = 0; i <= 255; ++i) {
                const uint8_t idx =
                    vxpe_gradient_map_index((uint8_t)i, (uint8_t)count);
                if ((int)idx > count - 1) return 21;
                /* luma 255 is the one coordinate a clamped sampler cannot leave in
                 * its own band - it lands exactly on the ramp's end - so it is
                 * checked as the clamp instead of as the division. */
                if (i == 255) {
                    if (idx != (uint8_t)(count - 1)) return 30;
                } else if (!c_band_holds((int)idx, i, count)) {
                    return 20;
                }
                hit[idx] = 1;
            }
            /* A ramp no longer than the luma range has no unreachable texel:
             * every band is entered, which is why the top clamp is load bearing
             * rather than decoration. */
            for (j = 0; j < count; ++j) {
                if (!hit[j]) return 22;
            }
        }
        /* The top edge is where repeat_disable shows: floor(255 * count / 255) is
         * count, one past the ramp, and holding the last entry is what the
         * editor's clamped sampler does. Rounding instead of flooring moves the
         * seam at luma 128 for a two-entry ramp. */
        if (vxpe_gradient_map_index(255u, 4u) != 3u) return 23;
        if (vxpe_gradient_map_index(0u, 4u) != 0u) return 24;
        if (vxpe_gradient_map_index(127u, 2u) != 0u) return 25;
        if (vxpe_gradient_map_index(128u, 2u) != 1u) return 26;
        if (vxpe_gradient_map_index(255u, 1u) != 0u) return 27;
        if (vxpe_gradient_map_index(199u, 1u) != 0u) return 28;
        if (vxpe_gradient_map_index(0u, 0u) != 0u) return 29;
    }

    /* ---- the posterise LUTs ----------------------------------------------- */

    if (!vxpe_posterize_init(&fx, 8, 64)) return 40;
    if (memcmp(fx.r[0], c_gold8_r_minus, 32) != 0) return 41;
    if (memcmp(fx.r[1], c_gold8_r_plus, 32) != 0) return 42;
    if (memcmp(fx.g[0], c_gold8_g_minus, 64) != 0) return 43;
    if (memcmp(fx.g[1], c_gold8_g_plus, 64) != 0) return 44;
    if (memcmp(fx.b, fx.r, sizeof(fx.b)) != 0) return 45;

    /* Selected cells of the other four settings, from the same emit run: the
     * seams where an eighth, a half and the full offset each move a tie. */
    {
        static const int cases[4][2] = {{2, 256}, {3, 0}, {4, 128}, {16, 256}};
        /* r0[0] r0[16] r0[31] r1[0] r1[16] r1[30] r1[31]
           g0[0] g0[31] g0[63] g1[0] g1[32] g1[63] */
        static const int want[4][13] = {
            {0, 16, 31, 16, 31, 31, 31, 0, 0, 63, 32, 63, 63},
            {0, 21, 31, 0, 21, 31, 31, 0, 21, 63, 0, 42, 63},
            {0, 16, 31, 0, 16, 31, 31, 0, 32, 63, 0, 32, 63},
            {0, 16, 31, 2, 17, 31, 31, 0, 28, 63, 4, 35, 63}
        };
        int k;
        for (k = 0; k < 4; ++k) {
            if (!vxpe_posterize_init(&fx, cases[k][0], cases[k][1])) return 46;
            if (fx.r[0][0] != want[k][0] || fx.r[0][16] != want[k][1]
                || fx.r[0][31] != want[k][2] || fx.r[1][0] != want[k][3]
                || fx.r[1][16] != want[k][4] || fx.r[1][30] != want[k][5]
                || fx.r[1][31] != want[k][6]) return 47;
            if (fx.g[0][0] != want[k][7] || fx.g[0][31] != want[k][8]
                || fx.g[0][63] != want[k][9] || fx.g[1][0] != want[k][10]
                || fx.g[1][32] != want[k][11]
                || fx.g[1][63] != want[k][12]) return 48;
        }
    }

    /* Fact 1: posterizing to n levels yields n + 1 values, because the shader
     * rounds v * n and divides by n, so v = 1.0 lands on n/n. And the count of
     * cells the two parities disagree on is the band grid's own beat, not a
     * fraction of the channel: at maximum offset every red cell but the top ties
     * (31 of 32), at an eighth offset only the cells beside a band edge move. */
    {
        static const int cases[5][2] = {{2, 256}, {3, 0}, {4, 128}, {8, 64},
                                        {16, 256}};
        static const int differ_red[5] = {31, 0, 16, 8, 31};
        static const int differ_green[5] = {63, 0, 32, 16, 63};
        int k;
        for (k = 0; k < 5; ++k) {
            if (!vxpe_posterize_init(&fx, cases[k][0], cases[k][1])) return 50;
            if (count_levels(fx.r[0], 32) != cases[k][0] + 1) return 51;
            if (count_levels(fx.g[0], 64) != cases[k][0] + 1) return 52;
            if (count_differing(fx.r[0], fx.r[1], 32) != differ_red[k]) return 53;
            if (count_differing(fx.g[0], fx.g[1], 64) != differ_green[k]) return 54;
        }
    }

    /* colors 1 is the degenerate setting the editor's range starts above, but it
     * has an honest answer: round(v) is 0 below half and 1 at half or over, so
     * red splits between codes 15 and 16 - widened 123 and 132 - and green
     * between 31 and 32, i.e. 125 and 129. The tie never lands exactly, because
     * half of 255 is not a channel value. */
    if (!vxpe_posterize_init(&fx, 1, 0)) return 55;
    for (i = 0; i < 16; ++i) {
        if (fx.r[0][i] != 0u) return 56;
    }
    for (i = 16; i < 32; ++i) {
        if (fx.r[0][i] != 31u) return 57;
    }
    for (i = 0; i < 32; ++i) {
        if (fx.g[0][i] != 0u) return 58;
    }
    for (i = 32; i < 64; ++i) {
        if (fx.g[0][i] != 63u) return 59;
    }

    /* dither_q8 is uint16_t for one reason: 256 is the shader's maximum offset
     * and a byte field would wrap it to 0, silently turning a dithered posterise
     * into a plain one. Both the field and the two halves have to say so. */
    if (!vxpe_posterize_init(&fx, 2, 256)) return 60;
    if (fx.dither_q8 != 256) return 61;
    if (memcmp(fx.r[0], fx.r[1], 32) == 0) return 62;

    /* Fact 2 again, as a count: below the aliasing threshold every cell is a
     * fixed point of its own parity, so one pass is the whole effect and a game
     * that re-posterises a frame each frame changes nothing. At maximum offset
     * with 16 levels a third of the red cells and most of the green step a second
     * time, which is the double rounding folding bands onto each other. */
    if (!vxpe_posterize_init(&fx, 8, 64)) return 63;
    if (count_not_fixed(fx.r[0], 32) != 0) return 64;
    if (count_not_fixed(fx.r[1], 32) != 0) return 65;
    if (count_not_fixed(fx.g[0], 64) != 0) return 66;
    if (count_not_fixed(fx.g[1], 64) != 0) return 67;
    if (!vxpe_posterize_init(&fx, 16, 256)) return 68;
    if (count_not_fixed(fx.r[0], 32) != 13) return 69;
    if (count_not_fixed(fx.r[1], 32) != 16) return 70;
    if (count_not_fixed(fx.g[0], 64) != 27) return 71;
    if (!vxpe_posterize_init(&fx, 2, 256)) return 72;
    if (count_not_fixed(fx.r[0], 32) != 0) return 73;
    if (count_not_fixed(fx.r[1], 32) != 16) return 74;
    if (count_not_fixed(fx.g[1], 64) != 32) return 75;

    /* ---- parity, and the rectangle that uses it ---------------------------- */

    if (!vxpe_posterize_init(&fx, 8, 64)) return 80;
    /* Any odd value selects the plus half, matching the shader's `c`; any even
     * value the minus half. Three table reads and three shifts, no divide. */
    {
        const int cr = (int)((0x1234u >> 11) & 31u);
        const int cg = (int)((0x1234u >> 5) & 63u);
        const int cb = (int)(0x1234u & 31u);
        c_channels(0x1234u, &r, &g, &b);
        if (cr != 2 || cg != 17 || cb != 20 || r != c_widen5(2)
            || g != c_widen6(17) || b != c_widen5(20)) {
            return 81;
        }
        if (vxpe_posterize_color(&fx, 0x1234u, 0)
            != (uint16_t)((fx.r[0][cr] << 11) | (fx.g[0][cg] << 5)
                          | fx.b[0][cb])) {
            return 82;
        }
        if (vxpe_posterize_color(&fx, 0x1234u, 1)
            != (uint16_t)((fx.r[1][cr] << 11) | (fx.g[1][cg] << 5)
                          | fx.b[1][cb])) {
            return 83;
        }
    }
    if (vxpe_posterize_color(&fx, 0x1234u, 7)
        != vxpe_posterize_color(&fx, 0x1234u, 1)) return 84;
    if (vxpe_posterize_color(&fx, 0x1234u, 4)
        != vxpe_posterize_color(&fx, 0x1234u, 0)) return 85;

    /* Screen-anchored lattice: the phase is (x + y) of the destination, not an
     * internal counter, so a posterised sprite stays in step with the posterised
     * background under it. One grey at maximum offset walks both halves, so the
     * frame holds exactly the two parity results on the diagonal classes. */
    if (!vxpe_posterize_init(&fx, 2, 256)) return 86;
    treset(TSENT);
    tfill(0x7BEFu);
    {
        const uint16_t even = vxpe_posterize_color(&fx, 0x7BEFu, 0);
        const uint16_t odd = vxpe_posterize_color(&fx, 0x7BEFu, 1);
        int row, col;
        if (even == odd) return 87;
        vxpe_posterize_rect(tfb, TW, TH, 0, 0, TW, TH, &fx);
        if (tguard_dirty()) return 88;
        for (row = 0; row < TH; ++row) {
            for (col = 0; col < TW; ++col) {
                if (tfb[row * TW + col]
                    != ((row + col) & 1 ? odd : even)) return 89;
            }
        }
        if (tchanged(0x7BEFu) != TW * TH) return 90;
        /* Drawing an offset window keeps the phase absolute: the untouched
         * column to the left shifts every drawn cell by one parity. */
        treset(TSENT);
        tfill(0x7BEFu);
        vxpe_posterize_rect(tfb, TW, TH, 1, 0, TW - 1, TH, &fx);
        if (tguard_dirty()) return 91;
        if (tfb[0] != 0x7BEFu) return 92;
        /* The phase stays absolute: destination (row 0, col 1) is odd, the cell
         * below it on the same column is even. */
        if (tfb[1] != odd) return 93;
        if (tfb[TW + 1] != even) return 94;
    }

    /* Clipped, never wrapped: a window past the far edge stops there, and one
     * that ends at 0 or starts past the frame draws nothing. 0x7BEF moves under
     * both parities at colors 2 / maximum offset, so a cell counter is a real
     * counter here rather than a colour that maps onto itself. */
    treset(TSENT);
    tfill(0x7BEFu);
    vxpe_posterize_rect(tfb, TW, TH, TW - 3, TH - 2, 40, 40, &fx);
    if (tguard_dirty()) return 95;
    if (tchanged(0x7BEFu) != 3 * 2) return 96;
    tfill(0x7BEFu);
    vxpe_posterize_rect(tfb, TW, TH, -40, 0, 40, TH, &fx);
    vxpe_posterize_rect(tfb, TW, TH, 0, -40, TW, 40, &fx);
    vxpe_posterize_rect(tfb, TW, TH, TW, 0, 8, 8, &fx);
    vxpe_posterize_rect(tfb, TW, TH, 1 << 28, 1 << 28, 1 << 28, 1 << 28, &fx);
    if (tguard_dirty()) return 97;
    if (tchanged(0x7BEFu) != 0) return 98;
    /* A straddle draws only its inside part, on the absolute phase. */
    treset(TSENT);
    tfill(0x7BEFu);
    vxpe_posterize_rect(tfb, TW, TH, -1, -1, 6, 6, &fx);
    if (tguard_dirty()) return 99;
    if (tchanged(0x7BEFu) != 5 * 5) return 100;
    if (tfb[0] != vxpe_posterize_color(&fx, 0x7BEFu, 0)) return 101;

    /* Degenerate calls leave the surface alone entirely. */
    treset(TSENT);
    tfill(0x8410u);
    memset(&fx, 0, sizeof(fx));
    vxpe_posterize_rect(tfb, TW, TH, 0, 0, TW, TH, &fx);
    vxpe_posterize_rect(tfb, TW, TH, 0, 0, 0, 8, &fx);
    vxpe_posterize_rect(tfb, TW, TH, 0, 0, 8, -8, &fx);
    vxpe_posterize_rect(tfb, 0, TH, 0, 0, 8, 8, &fx);
    vxpe_posterize_rect(NULL, TW, TH, 0, 0, 8, 8, &fx);
    vxpe_posterize_rect(tfb, TW, TH, 0, 0, 8, 8, NULL);
    if (tguard_dirty()) return 102;
    if (tchanged(0x8410u) != 0) return 103;
    /* A zeroed struct - what init() leaves behind for a rejected setting - is a
     * defined pass-through rather than a trip through an empty table. */
    if (vxpe_posterize_color(&fx, 0x1234u, 1) != 0x1234u) return 104;
    if (vxpe_posterize_color(NULL, 0x1234u, 1) != 0x1234u) return 105;

    /* init() reports misuse and zeroes: outside 1..255 levels or 0..256 offset
     * there is no honest LUT, and a caller that ignores the return value gets the
     * pass-through above instead of random colours. */
    memset(&fx, 0xA5, sizeof(fx));
    if (vxpe_posterize_init(&fx, 0, 64)) return 106;
    for (i = 0; i < (int)sizeof(fx); ++i) {
        if (((unsigned char*)&fx)[i] != 0) return 107;
    }
    if (vxpe_posterize_init(&fx, 256, 0)) return 108;
    if (vxpe_posterize_init(&fx, 1, -1)) return 109;
    if (vxpe_posterize_init(&fx, 1, 257)) return 110;
    if (vxpe_posterize_init(&fx, -1, 0)) return 111;
    if (vxpe_posterize_init(NULL, 4, 0)) return 112;
    if (!vxpe_posterize_init(&fx, 1, 0)) return 113;
    if (!vxpe_posterize_init(&fx, 255, 0)) return 114;
    if (fx.colors != 255u) return 115;

    /* ---- gradient map on a surface ----------------------------------------- */

    map.ramp = ramp5;
    map.count = 5;
    treset(TSENT);
    for (i = 0; i < TW * TH; ++i) {
        tfb[i] = (uint16_t)(i * 977u + 31u); /* a spread of hues, not a ramp */
    }
    {
        memcpy(tbefore, tfb, sizeof(tbefore));
        vxpe2d_gradient_map_rect(tfb, TW, TH, 0, 0, TW, TH, &map);
        if (tguard_dirty()) return 120;
        for (i = 0; i < TW * TH; ++i) {
            /* Port luma, independently derived band: the index here is the
             * cross-multiplication law above, not the core's divide. */
            const int luma = vxpe_luma709_565(tbefore[i]);
            if (tfb[i] != ramp5[c_band_of(luma, map.count)]) return 121;
        }
        /* A second pass through the same map is the same function again, applied
         * to the colours it just wrote - which is what makes a gradient map safe
         * to re-run every frame. */
        memcpy(tbefore, tfb, sizeof(tbefore));
        vxpe2d_gradient_map_rect(tfb, TW, TH, 0, 0, TW, TH, &map);
        n = 0;
        for (i = 0; i < TW * TH; ++i) {
            const int luma = vxpe_luma709_565(tbefore[i]);
            if (tfb[i] != ramp5[c_band_of(luma, map.count)]) n += 1;
        }
        if (n != 0) return 122;
    }

    /* A ramp whose entries sit in their own bands - greys at 8-bit 10, 70, 130,
     * 180 and 240, which widen and weight to luma 8, 68, 130, 182 and 244 and so
     * land in bands 0 to 4 of 5 - is a genuine fixed point: mapping it twice is
     * mapping it once. That is the form an artist ships, and the one a remap that
     * read back what it had just written would break. */
    {
        static const uint16_t sorted[5] = {0x0841u, 0x4228u, 0x8410u, 0xB5B6u,
                                          0xF79Eu};
        static const int grey[5] = {10, 70, 130, 180, 240};
        int k;
        /* The literals are the pack of the greys, restated rather than trusted:
         * if vxpe2d_rgb565 ever disagreed with them the ramp would not be the one
         * whose bands were hand-computed above. */
        for (k = 0; k < 5; ++k) {
            if (vxpe2d_rgb565((uint8_t)grey[k], (uint8_t)grey[k],
                              (uint8_t)grey[k])
                != sorted[k]) return 123;
        }
        map.ramp = sorted;
        treset(TSENT);
        for (i = 0; i < TW * TH; ++i) {
            tfb[i] = (uint16_t)(i * 419u + 5u);
        }
        vxpe2d_gradient_map_rect(tfb, TW, TH, 0, 0, TW, TH, &map);
        memcpy(tbefore, tfb, sizeof(tbefore));
        if (tguard_dirty()) return 124;
        for (i = 0; i < TW * TH; ++i) {
            const int luma = vxpe_luma709_565(tbefore[i]);
            if (tfb[i] != sorted[c_band_of(luma, map.count)]) return 125;
        }
        n = 0;
        vxpe2d_gradient_map_rect(tfb, TW, TH, 0, 0, TW, TH, &map);
        for (i = 0; i < TW * TH; ++i) n += tfb[i] != tbefore[i];
        if (n != 0) return 126;
    }
    map.ramp = ramp5;

    /* Clipping and empty maps. Pure red is luma 55, which is inside band 1 of 5,
     * so a drawn cell visibly differs from the pixel it replaced. */
    treset(TSENT);
    tfill(0xF800u);
    vxpe2d_gradient_map_rect(tfb, TW, TH, TW - 2, TH - 4, 30, 30, &map);
    if (tguard_dirty()) return 127;
    if (tchanged(0xF800u) != 2 * 4) return 128;
    if (tfb[(TH - 1) * TW + (TW - 1)] != ramp5[1]) return 129;
    tfill(0xF800u);
    map.count = 0;
    vxpe2d_gradient_map_rect(tfb, TW, TH, 0, 0, TW, TH, &map);
    if (tguard_dirty()) return 130;
    if (tchanged(0xF800u) != 0) return 131;
    map.ramp = NULL;
    map.count = 4;
    vxpe2d_gradient_map_rect(tfb, TW, TH, 0, 0, TW, TH, &map);
    vxpe2d_gradient_map_rect(NULL, TW, TH, 0, 0, TW, TH, &map);
    vxpe2d_gradient_map_rect(tfb, TW, TH, 0, 0, TW, TH, NULL);
    vxpe2d_gradient_map_rect(tfb, TW, TH, 0, 0, -1, -1, &map);
    vxpe2d_gradient_map_rect(tfb, TW, TH, TW, TH, 8, 8, &map);
    if (tguard_dirty()) return 132;
    if (tchanged(0xF800u) != 0) return 133;

    /* ---- the palette form --------------------------------------------------- */

    {
        VxpePalette2D src, dst, inplace;
        static const uint16_t entry[8] = {0x0000u, 0x1082u, 0x4A29u, 0x8C51u,
                                         0xBD37u, 0xEFFDu, 0xFFFFu, 0xF800u};
        map.ramp = ramp5;
        map.count = 5;
        memset(&src, 0, sizeof(src));
        for (i = 0; i < 8; ++i) src.color[i] = entry[i];
        src.count = 8;
        memset(&dst, 0xA5, sizeof(dst));
        n = vxpe_pal_gradient_map_palette(&dst, &src, &map);
        if (n != 8) return 200;
        if (dst.count != 8) return 201;
        for (i = 0; i < 8; ++i) {
            const int luma = vxpe_luma709_565(entry[i]);
            if (dst.color[i] != ramp5[c_band_of(luma, map.count)]) return 202;
        }
        /* Entries past the source count are not written, so a caller can reuse a
         * full-size palette without clearing it first. */
        for (i = 8; i < VXPE_PALETTE_MAX; ++i) {
            if (dst.color[i] != 0xA5A5u) return 203;
        }
        /* In place is the form a runtime swap wants - the index plane never
         * changes - and it has to give the same eight colours. Only the eight
         * live entries are comparable: the two-buffer form was filled from a
         * 0xA5 pattern and the in-place copy from a zeroed source, so the dead
         * slots differ by construction rather than by the remap. */
        inplace = src;
        n = vxpe_pal_gradient_map_palette(&inplace, &inplace, &map);
        if (n != 8) return 204;
        if (inplace.count != dst.count) return 205;
        j = 0;
        for (i = 0; i < 8; ++i) {
            j += dst.color[i] != inplace.color[i];
        }
        if (j != 0) return 212;
        memset(&src, 0, sizeof(src));
        if (vxpe_pal_gradient_map_palette(&dst, &src, &map) != 0) return 206;
        src.count = 3;
        map.count = 0;
        if (vxpe_pal_gradient_map_palette(&dst, &src, &map) != 0) return 207;
        map.count = 4;
        map.ramp = NULL;
        if (vxpe_pal_gradient_map_palette(&dst, &src, &map) != 0) return 208;
        if (vxpe_pal_gradient_map_palette(&dst, NULL, &map) != 0) return 209;
        if (vxpe_pal_gradient_map_palette(NULL, &src, &map) != 0) return 210;
        if (vxpe_pal_gradient_map_palette(&dst, &src, NULL) != 0) return 211;
    }

    /* ---- ramps built from keys ---------------------------------------------- */

    {
        const uint16_t red_blue[2] = {0xF800u, 0x001Fu};
        const uint16_t black_white[2] = {0x0000u, 0xFFFFu};
        const uint16_t four[4] = {0x0000u, 0xF800u, 0x07E0u, 0xFFFFu};
        const uint16_t one[1] = {0x0A1Eu};
        static const uint16_t want_rb[5] = {0xF800u, 0xB808u, 0x8010u, 0x4017u,
                                            0x001Fu};
        static const uint16_t want_bw[8] = {0x0000u, 0x2124u, 0x4A49u, 0x6B6Du,
                                            0x9492u, 0xB5B6u, 0xDEDBu, 0xFFFFu};
        static const uint16_t want4_4[4] = {0x0000u, 0xF800u, 0x07E0u, 0xFFFFu};
        static const uint16_t want4_7[7] = {0x0000u, 0x8000u, 0xF800u, 0x8400u,
                                            0x07E0u, 0x87F0u, 0xFFFFu};
        if (vxpe_gradient_ramp_from_keys(tout, 5, red_blue, 2) != 5) return 140;
        for (i = 0; i < 5; ++i) {
            if (tout[i] != want_rb[i]) return 141;
        }
        if (vxpe_gradient_ramp_from_keys(tout, 8, black_white, 2) != 8) return 142;
        for (i = 0; i < 8; ++i) {
            if (tout[i] != want_bw[i]) return 143;
        }
        /* Keys land exactly on their own index when n = k * (key_count - 1) + 1,
         * so a four-key ramp at four and at seven entries puts every key back
         * where it came from. A midpoint that swings through hue instead of
         * through grey is the bug this catches: red to blue goes desaturated, not
         * purple, because the lerp is per channel. */
        if (vxpe_gradient_ramp_from_keys(tout, 4, four, 4) != 4) return 144;
        for (i = 0; i < 4; ++i) {
            if (tout[i] != want4_4[i]) return 145;
        }
        if (vxpe_gradient_ramp_from_keys(tout, 7, four, 4) != 7) return 146;
        for (i = 0; i < 7; ++i) {
            if (tout[i] != want4_7[i]) return 147;
        }
        if (vxpe_gradient_ramp_from_keys(tout, 3, one, 1) != 3) return 148;
        for (i = 0; i < 3; ++i) {
            if (tout[i] != 0x0A1Eu) return 149;
        }
        if (vxpe_gradient_ramp_from_keys(tout, 1, four, 4) != 1) return 150;
        if (tout[0] != 0x0000u) return 151;
        if (vxpe_gradient_ramp_from_keys(tout, 6, red_blue, 2) != 6) return 152;
        if (tout[0] != 0xF800u || tout[5] != 0x001Fu) return 153;
        for (i = 1; i < 6; ++i) {
            /* Each channel moves in its own key's direction, never past it: red
             * 31 -> 0, green 0 -> 0, blue 0 -> 31 across the same ramp. */
            const int pr = (tout[i - 1] >> 11) & 31u;
            const int cr = (tout[i] >> 11) & 31u;
            const int pg = (tout[i - 1] >> 5) & 63u;
            const int cg = (tout[i] >> 5) & 63u;
            const int pb = tout[i - 1] & 31u;
            const int cb = tout[i] & 31u;
            if (cr > pr || cg != pg || cb < pb) return 154;
        }
        if (vxpe_gradient_ramp_from_keys(NULL, 4, four, 4) != 0) return 155;
        if (vxpe_gradient_ramp_from_keys(tout, 4, NULL, 4) != 0) return 156;
        if (vxpe_gradient_ramp_from_keys(tout, 0, four, 4) != 0) return 157;
        if (vxpe_gradient_ramp_from_keys(tout, -3, four, 4) != 0) return 158;
        if (vxpe_gradient_ramp_from_keys(tout, 4, four, 0) != 0) return 159;
        if (vxpe_gradient_ramp_from_keys(tout, 4, four, -2) != 0) return 160;
        /* A ramp longer than a uint8_t count cannot be indexed by the map at all,
         * so it is refused rather than silently truncated. */
        if (vxpe_gradient_ramp_from_keys(tout, 256, four, 4) != 0) return 161;
        if (vxpe_gradient_ramp_from_keys(tout, 4, four, 256) != 0) return 162;
        if (vxpe_gradient_ramp_from_keys(tout, 255, four, 4) != 255) return 163;
        if (tout[0] != 0x0000u || tout[254] != 0xFFFFu) return 164;
    }

    /* ---- the two effects compose ------------------------------------------- */

    /* A gradient map over a posterised frame: both are functions of the channel
     * codes alone, so the result is still a ramp entry at every pixel, and the
     * clipping of one cannot spill past the other. */
    map.ramp = ramp5;
    map.count = 5;
    if (!vxpe_posterize_init(&fx, 4, 128)) return 170;
    treset(TSENT);
    for (i = 0; i < TW * TH; ++i) {
        tfb[i] = (uint16_t)(i * 613u + 7u);
    }
    vxpe_posterize_rect(tfb, TW, TH, 0, 0, TW, TH, &fx);
    vxpe2d_gradient_map_rect(tfb, TW, TH, 0, 0, TW, TH, &map);
    if (tguard_dirty()) return 171;
    for (i = 0; i < TW * TH; ++i) {
        int found = 0, k;
        for (k = 0; k < 5; ++k) found += tfb[i] == ramp5[k];
        if (!found) return 172;
    }

    /* ---- the indexed gradient map ------------------------------------------ */

    {
        VxpeRamp2D cfg;
        VxpePalette2D greys, dst;
        VxpePalGradientMap fx2;
        int j, moved, touched, missed;

        if (sizeof(VxpePalGradientMap) != 324) return 180;

        cfg.hue_start_q10 = -60;
        cfg.hue_end_q10 = 60;
        cfg.sat_start = 191;
        cfg.sat_end = 256;
        cfg.val_start = 56;
        cfg.val_end = 232;
        /* The hand-typed preset has to be the preset the core ships, or the
         * golden ramp below is being built from a ramp the module never uses. */
        {
            VxpeRamp2D want;
            vxpe_pal_ramp_default(&want);
            if (want.hue_start_q10 != cfg.hue_start_q10 ||
                want.hue_end_q10 != cfg.hue_end_q10 ||
                want.sat_start != cfg.sat_start || want.sat_end != cfg.sat_end ||
                want.val_start != cfg.val_start || want.val_end != cfg.val_end) {
                return 181;
            }
        }

        memset(&greys, 0, sizeof(greys));
        for (j = 0; j < 32; ++j) {
            greys.color[j] = c_grey32[j];
        }
        greys.count = 32;
        memset(&dst, 0, sizeof(dst));
        for (j = 0; j < 8; ++j) {
            dst.color[j] = c_ramp8[j];
        }
        dst.count = 8;

        if (!vxpe_pal_gradient_map_init(&fx2, &greys, &dst, 0xC6F5u, &cfg, 8,
                                        (int)VXPE_PAL_GRADIENT_NO_TRANSPARENT)) {
            return 182;
        }
        if (fx2.src_count != 32 || fx2.ramp_count != 8 || fx2.dst_count != 8) {
            return 183;
        }
        for (j = 0; j < 8; ++j) {
            /* The ramp the struct carries is the one transcribed above: a
             * VxpeRamp2D whose interpolation moved would show up here before it
             * moved the LUT. */
            if (fx2.ramp[j] != c_ramp8[j]) return 184;
        }
        for (j = 0; j < 32; ++j) {
            if (fx2.index_of[j] != c_pal8_lut[j]) return 185;
        }
        /* The R8 tail: a byte of 200 is legal plane content and must not read past
         * a palette-sized table or be recoloured. */
        for (j = 32; j < 256; ++j) {
            if (fx2.index_of[j] != (uint8_t)j) return 186;
        }
        if (fx2.transparent != (uint8_t)VXPE_PAL_GRADIENT_NO_TRANSPARENT) {
            return 187;
        }

        /* Hand-built struct through the plane path: the caller that caches an init
         * as rodata and replays it is the reason the field order is a contract. */
        fx2 = make_pmap(c_pal8_lut, c_ramp8, 8, 32, 8,
                        (uint8_t)VXPE_PAL_GRADIENT_NO_TRANSPARENT);
        preset_pattern(0);
        vxpe_pal_gradient_map_rect(pplane, pplane, TW, TH, 0, 0, 0, TW, TH, &fx2);
        if (pguard_dirty()) return 188;
        moved = 0;
        for (j = 0; j < TW * TH; ++j) {
            const uint8_t in = (uint8_t)j;
            if (pplane[j] != fx2.index_of[in]) return 189;
            moved += pplane[j] != in;
        }
        /* 280 cells of the i & 256 sweep: the plane holds values 1..31 twice over
         * minus the top of the second pass, i.e. 31 + 23 = 54 moved cells. Values
         * 0 and 32..255 are the map's fixed points, so 226 cells stay as they were. */
        if (moved != 54) return 190;

        /* Geometry, on a plane whose every byte is a palette index. */
        preset_pattern(1);
        memcpy(pbefore, pplane, TW * TH);
        vxpe_pal_gradient_map_rect(pplane, pplane, TW, TH, 0, 2, 1, 9, 5, &fx2);
        if (pguard_dirty()) return 191;
        touched = 0;
        missed = 0;
        for (j = 0; j < TW * TH; ++j) {
            const int row = j / TW, col = j % TW;
            const int inside = col >= 2 && col < 11 && row >= 1 && row < 6;
            const int did = pplane[j] != pbefore[j];
            touched += inside && did;
            missed += !inside && did;
        }
        if (missed != 0) return 192;
        /* 45 cells in the window, one of them - row 3, column 4, byte 64 & 31 = 0 -
         * holding the map's only fixed point. */
        if (touched != 44) return 193;

        preset_pattern(1);
        memcpy(pbefore, pplane, TW * TH);
        vxpe_pal_gradient_map_rect(pplane, pplane, TW, TH, 0, -6, -6, 12, 12, &fx2);
        if (pguard_dirty()) return 194;
        touched = 0;
        missed = 0;
        for (j = 0; j < TW * TH; ++j) {
            const int row = j / TW, col = j % TW;
            const int inside = row < 6 && col < 6;
            const int did = pplane[j] != pbefore[j];
            touched += inside && did;
            missed += !inside && did;
        }
        if (missed != 0) return 195;
        /* 36 clipped cells, two of them - (0,0) and (3,4), whose bytes are 0 and 64
         * and both read as index 0 - sit on the map's single fixed point. */
        if (touched != 34) return 196;

        /* Nothing drawn for an empty or fully outside window, and a stride under
         * the width is refused instead of aliasing rows together. */
        preset_pattern(1);
        memcpy(pbefore, pplane, TW * TH);
        vxpe_pal_gradient_map_rect(pplane, pplane, TW, TH, 0, TW, 0, 8, 8, &fx2);
        vxpe_pal_gradient_map_rect(pplane, pplane, TW, TH, 0, 0, TH, 8, 8, &fx2);
        vxpe_pal_gradient_map_rect(pplane, pplane, TW, TH, 0, 0, 0, 0, 4, &fx2);
        vxpe_pal_gradient_map_rect(pplane, pplane, TW, TH, TW - 4, 0, 0, TW, TH, &fx2);
        if (pguard_dirty()) return 197;
        for (j = 0; j < TW * TH; ++j) {
            if (pplane[j] != pbefore[j]) return 198;
        }

        /* Reference sweep: band by cross multiplication, snap by hand, over the
         * same grid the C++ gate runs but a different set of step counts. */
        {
            const int steps[4] = {1, 4, 12, 32};
            int combos = 0;
            for (j = 0; j < 4; ++j) {
                const int n = steps[j];
                uint16_t ramp[VXPE_PALETTE_MAX];
                int k;
                for (k = 0; k < 65536; k += 4093) {
                    if (vxpe_pal_ramp(ramp, n, (uint16_t)k, &cfg) != n) {
                        return 199;
                    }
                    memset(&dst, 0, sizeof(dst));
                    for (i = 0; i < n; ++i) {
                        dst.color[i] = ramp[i];
                    }
                    dst.count = (uint8_t)n;
                    if (!vxpe_pal_gradient_map_init(
                            &fx2, &greys, &dst, (uint16_t)k, &cfg, n,
                            (int)VXPE_PAL_GRADIENT_NO_TRANSPARENT)) {
                        return 200;
                    }
                    {
                        int q;
                        ++combos;
                        for (q = 0; q < 32; ++q) {
                            int r, g, b, luma;
                            c_channels(greys.color[q], &r, &g, &b);
                            luma = c_luma_milli(r, g, b);
                            if (fx2.index_of[q] !=
                                c_snap(&dst, ramp[c_band_of(luma, n)])) {
                                return 201;
                            }
                        }
                    }
                }
            }
            if (combos != 68) return 202;
        }

        /* The 16-step golden, and the pin. */
        memset(&dst, 0, sizeof(dst));
        for (j = 0; j < 16; ++j) {
            dst.color[j] = c_ramp16[j];
        }
        dst.count = 16;
        if (!vxpe_pal_gradient_map_init(&fx2, &greys, &dst, 0xC6F5u, &cfg, 16, 3)) {
            return 203;
        }
        for (j = 0; j < 32; ++j) {
            if (j == 3) {
                if (fx2.index_of[j] != 3) return 204;
            } else if (fx2.index_of[j] != c_pal16_lut[j]) {
                return 205;
            }
        }
        if (fx2.transparent != 3) return 206;

        /* Rejections leave a defined identity LUT, so a caller that ignores the
         * return value still gets its plane back unchanged. */
        memset(&greys, 0, sizeof(greys));
        for (j = 0; j < 256; ++j) {
            fx2.index_of[j] = 0u;
        }
        {
            int refused = 0;
            refused += !vxpe_pal_gradient_map_init(NULL, &greys, &dst, 0xC6F5u, &cfg, 8, 0);
            refused += !vxpe_pal_gradient_map_init(&fx2, NULL, &dst, 0xC6F5u, &cfg, 8, 0);
            refused += !vxpe_pal_gradient_map_init(&fx2, &greys, NULL, 0xC6F5u, &cfg, 8, 0);
            refused += !vxpe_pal_gradient_map_init(&fx2, &greys, &dst, 0xC6F5u, NULL, 8, 0);
            refused += !vxpe_pal_gradient_map_init(&fx2, &greys, &dst, 0xC6F5u, &cfg, 0, 0);
            refused += !vxpe_pal_gradient_map_init(&fx2, &greys, &dst, 0xC6F5u, &cfg, -1, 0);
            if (refused != 6) return 207;
        }
        for (j = 0; j < 256; ++j) {
            if (fx2.index_of[j] != (uint8_t)j) return 208;
        }
        if (fx2.src_count != 0 || fx2.ramp_count != 0 || fx2.dst_count != 0) {
            return 209;
        }
        if (vxpe_pal_gradient_map_index(&fx2, 200) != 200) return 210;
        if (vxpe_pal_gradient_map_index(NULL, 200) != 200) return 211;
        vxpe_pal_gradient_map_rect(NULL, pplane, TW, TH, 0, 0, 0, TW, TH, &fx2);
        vxpe_pal_gradient_map_rect(pplane, NULL, TW, TH, 0, 0, 0, TW, TH, &fx2);
        vxpe_pal_gradient_map_rect(pplane, pplane, 0, TH, 0, 0, 0, TW, TH, &fx2);
        vxpe_pal_gradient_map_rect(pplane, pplane, TW, TH, 0, 0, 0, TW, TH, NULL);
        if (pguard_dirty()) return 212;
        preset_pattern(1);
        memcpy(pbefore, pplane, TW * TH);
        vxpe_pal_gradient_map_rect(pplane, pplane, TW, TH, 0, 0, 0, TW, TH, NULL);
        for (j = 0; j < TW * TH; ++j) {
            if (pplane[j] != pbefore[j]) return 213;
        }

        /* Composed with the RGB565 form: a colour taken straight through
         * vxpe2d_gradient_map_rect must be the very ramp entry the indexed map
         * sends its own index to, because both are one band sample. */
        for (j = 0; j < 32; ++j) {
            greys.color[j] = c_grey32[j];
        }
        greys.count = 32;
        if (!vxpe_pal_gradient_map_init(&fx2, &greys, &dst, 0xC6F5u, &cfg, 16,
                                        (int)VXPE_PAL_GRADIENT_NO_TRANSPARENT)) {
            return 214;
        }
        {
            const VxpeGradientMap2D gmap = {c_ramp16, 16};
            int mismatch = 0;
            for (j = 0; j < 32; ++j) {
                treset(TSENT);
                tfb[0] = c_grey32[j];
                vxpe2d_gradient_map_rect(tfb, 1, 1, 0, 0, 1, 1, &gmap);
                if (tguard_dirty()) return 215;
                mismatch += tfb[0] != fx2.ramp[fx2.index_of[j]];
            }
            if (mismatch != 0) return 216;
        }
    }

    return 0;
}
