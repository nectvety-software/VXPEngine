/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * Regression gate for VxpToneMap2D - Pixelorama's gradient map and posterise as
 * integer RGB565 tone operations.
 *
 * Evidence: reports/pixelorama-survey/survey.json (upstream commit 4d1c3289) for
 * src/Shaders/Effects/GradientMap.gdshaderinc:1,13,14,16 (Rec.709 luma, a
 * filter_nearest clamped ramp sample), Luma.gdshaderinc:10-12 (the same weights)
 * and Posterize.gdshaderinc:3-4,17-27 (the 2x2 ordered offset and the double
 * round).
 *
 * Two kinds of expectation, deliberately kept independent of the code under test:
 *
 *   - Golden LUT rows, transcribed by tmp/golden_emit.py, which evaluates the
 *     shader's own maths on exact rationals; the port is not involved in producing
 *     them. A change to posterize_code()'s scaling, its rounding bias or its
 *     narrowing shift shows up here as a disagreeing byte.
 *   - Independent references. The luma is re-derived from the shader's weights in
 *     tenths-of-a-milli (integer, divide by 10000, no Q8), the ramp index by a
 *     division-free search for the texel whose band covers the coordinate, and the
 *     whole posterise by round-half-away-from-zero plus a nearest-and-clamp byte
 *     store - a different algorithm from the LUT builder's floor-of-a-biased
 *     numerator, so a mutation cannot copy itself into the expectation.
 *
 * The RGB565-grid laws swept near the end are measured, not reasoned, over every
 * setting the uniform allows (tmp/tm_law.cpp with tmp/tm_law.py). They are in the
 * gate because they are the part of this module a reader is most likely to get
 * wrong: the visible band count is not monotone in `colors` once `colors`
 * approaches the channel's own code grid.
 */
#include "graphics/VxpToneMap2D.h"

#include "graphics/VxpPalette2D.h"
#include "graphics/VxpRender2D.h"

#include <cstdio>
#include <cstring>

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    if (ok) {
        return;
    }
    ++g_failures;
    std::printf("FAIL: %s\n", what);
    /* Flushed immediately: this file walks 65536-colour loops, and stdout is
     * block-buffered when it is a pipe, so a crash would hide which gate broke. */
    std::fflush(stdout);
}

constexpr int W = 32;
constexpr int H = 24;
constexpr int GUARD = 512;
constexpr uint16_t SENTINEL = 0xA5A5u;

uint16_t guarded[GUARD + W * H + GUARD];
uint16_t* const gfb = guarded + GUARD;

void fill_guard() {
    for (int i = 0; i < GUARD; ++i) {
        guarded[i] = SENTINEL;
        guarded[GUARD + W * H + i] = SENTINEL;
    }
    for (int i = 0; i < W * H; ++i) {
        gfb[i] = 0;
    }
}

void check_guard(const char* what) {
    bool ok = gfb[0] != SENTINEL;
    for (int i = 0; i < GUARD && ok; ++i) {
        ok = guarded[i] == SENTINEL && guarded[GUARD + W * H + i] == SENTINEL;
    }
    check(ok, what);
}

constexpr int widen5(int code) { return (code * 255 + 15) / 31; }
constexpr int widen6(int code) { return (code * 255 + 31) / 63; }

/* --- independent references -------------------------------------------------- */

/* Rec.709 exactly as the shader writes it, kept in tenths-of-a-milli so no
 * floating point and none of the port's Q8 weight-sharing is involved. The
 * largest numerator is 255 * 10000, so the whole expression stays in 32 bits. */
int ref_luma(uint16_t color) {
    const int r = widen5((color >> 11) & 31u);
    const int g = widen6((color >> 5) & 63u);
    const int b = widen5(color & 31u);
    return (2126 * r + 7152 * g + 722 * b + 5000) / 10000;
}

/* The texel a filter_nearest, clamped sampler picks, found by search: band i
 * covers [i/count, (i+1)/count), so the answer is the largest i below count whose
 * band start is still at or under the coordinate. Cross-multiplied, no divide. */
int ref_index(uint8_t luma, int count) {
    if (count <= 0) {
        return 0;
    }
    int best = 0;
    for (int i = 1; i < count; ++i) {
        if (255 * i <= (int)luma * count) {
            best = i;
        }
    }
    return best;
}

int ref_round_half_away(int num, int den) {
    /* GLSL round(): ties away from zero, on an exact integer quotient. */
    return num >= 0 ? (2 * num + den) / (2 * den) : -((-2 * num + den) / (2 * den));
}

int ref_byte_of_level(int level, int colors) {
    /* round(level * 255 / colors), then the clamp a float-to-byte store applies. */
    if (level <= 0) {
        return 0;
    }
    if (level >= colors) {
        return 255;
    }
    return (2 * level * 255 + colors) / (2 * colors);
}

/* Posterize.gdshaderinc:21-27 read literally: round(v*colors +/- d)/colors, stored
 * to a byte, narrowed to the channel's code grid. */
uint16_t ref_posterize(int colors, int dither_q8, uint16_t color, int parity) {
    const int den = 130560;
    const int offset = dither_q8 * 255;
    const int sign = parity == 1 ? 1 : -1;
    int out = 0;
    for (int ch = 0; ch < 3; ++ch) {
        const int pos = ch == 0 ? 11 : (ch == 1 ? 5 : 0);
        const bool six = ch == 1;
        const int code = six ? widen6((color >> pos) & 63u)
                             : widen5((color >> pos) & 31u);
        const int num = code * colors * 512 + sign * offset;
        const int byte = ref_byte_of_level(ref_round_half_away(num, den), colors);
        const int narrow = byte >> (six ? 2 : 3);
        out |= ch == 0 ? (narrow << 11) : (ch == 1 ? (narrow << 5) : narrow);
    }
    return (uint16_t)out;
}

/* --- golden LUTs (tmp/golden_emit.py: shader maths on exact rationals) -------- */

const uint8_t kPost2_256_r5[2][32] = {
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
     16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 31},
    {16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16,
     31, 31, 31, 31, 31, 31, 31, 31, 31, 31, 31, 31, 31, 31, 31, 31}};
const uint8_t kPost2_256_g6[2][64] = {
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
     0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
     32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32,
     32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 63},
    {32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32,
     32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32,
     63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63,
     63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63}};

const uint8_t kPost3_0_r5[2][32] = {
    {0, 0, 0, 0, 0, 0, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
     21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 31, 31, 31, 31, 31, 31},
    {0, 0, 0, 0, 0, 0, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10,
     21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 31, 31, 31, 31, 31, 31}};
const uint8_t kPost3_0_g6[2][64] = {
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 21, 21, 21, 21, 21,
     21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21,
     42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42,
     42, 42, 42, 42, 42, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63},
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 21, 21, 21, 21, 21,
     21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21,
     42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42, 42,
     42, 42, 42, 42, 42, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63}};

const uint8_t kPost4_128_r5[2][32] = {
    {0, 0, 0, 0, 0, 0, 8, 8, 8, 8, 8, 8, 8, 8, 16, 16,
     16, 16, 16, 16, 16, 16, 23, 23, 23, 23, 23, 23, 23, 23, 31, 31},
    {0, 0, 8, 8, 8, 8, 8, 8, 8, 8, 16, 16, 16, 16, 16, 16,
     16, 16, 23, 23, 23, 23, 23, 23, 23, 23, 31, 31, 31, 31, 31, 31}};
const uint8_t kPost4_128_g6[2][64] = {
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 16, 16, 16, 16,
     16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 32, 32, 32, 32,
     32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 47, 47, 47, 47,
     47, 47, 47, 47, 47, 47, 47, 47, 47, 47, 47, 47, 63, 63, 63, 63},
    {0, 0, 0, 0, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16,
     16, 16, 16, 16, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32,
     32, 32, 32, 32, 47, 47, 47, 47, 47, 47, 47, 47, 47, 47, 47, 47,
     47, 47, 47, 47, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63}};

const uint8_t kPost8_64_r5[2][32] = {
    {0, 0, 0, 4, 4, 4, 4, 8, 8, 8, 8, 12, 12, 12, 12, 16,
     16, 16, 19, 19, 19, 19, 23, 23, 23, 23, 27, 27, 27, 27, 31, 31},
    {0, 0, 4, 4, 4, 4, 8, 8, 8, 8, 12, 12, 12, 12, 16, 16,
     16, 19, 19, 19, 19, 23, 23, 23, 23, 27, 27, 27, 27, 31, 31, 31}};
const uint8_t kPost8_64_g6[2][64] = {
    {0, 0, 0, 0, 0, 8, 8, 8, 8, 8, 8, 8, 8, 16, 16, 16,
     16, 16, 16, 16, 16, 24, 24, 24, 24, 24, 24, 24, 24, 32, 32, 32,
     32, 32, 32, 32, 32, 39, 39, 39, 39, 39, 39, 39, 39, 47, 47, 47,
     47, 47, 47, 47, 47, 55, 55, 55, 55, 55, 55, 55, 55, 63, 63, 63},
    {0, 0, 0, 8, 8, 8, 8, 8, 8, 8, 8, 16, 16, 16, 16, 16,
     16, 16, 16, 24, 24, 24, 24, 24, 24, 24, 24, 32, 32, 32, 32, 32,
     32, 32, 32, 39, 39, 39, 39, 39, 39, 39, 39, 47, 47, 47, 47, 47,
     47, 47, 47, 55, 55, 55, 55, 55, 55, 55, 55, 63, 63, 63, 63, 63}};

const uint8_t kPost16_256_r5[2][32] = {
    {0, 0, 2, 2, 4, 4, 6, 6, 8, 8, 10, 10, 12, 12, 14, 14,
     16, 16, 17, 17, 19, 19, 21, 21, 23, 23, 25, 25, 27, 27, 29, 31},
    {2, 2, 4, 4, 6, 6, 8, 8, 10, 10, 12, 12, 14, 14, 16, 16,
     17, 17, 19, 19, 21, 21, 23, 23, 25, 25, 27, 27, 29, 29, 31, 31}};
const uint8_t kPost16_256_g6[2][64] = {
    {0, 0, 0, 0, 4, 4, 4, 4, 8, 8, 8, 8, 12, 12, 12, 12,
     16, 16, 16, 16, 20, 20, 20, 20, 24, 24, 24, 24, 28, 28, 28, 28,
     32, 32, 32, 32, 35, 35, 35, 35, 39, 39, 39, 39, 43, 43, 43, 43,
     47, 47, 47, 47, 51, 51, 51, 51, 55, 55, 55, 55, 59, 59, 59, 63},
    {4, 4, 4, 4, 8, 8, 8, 8, 12, 12, 12, 12, 16, 16, 16, 16,
     20, 20, 20, 20, 24, 24, 24, 24, 28, 28, 28, 28, 32, 32, 32, 32,
     35, 35, 35, 35, 39, 39, 39, 39, 43, 43, 43, 43, 47, 47, 47, 47,
     51, 51, 51, 51, 55, 55, 55, 55, 59, 59, 59, 59, 63, 63, 63, 63}};

/* --- tests ------------------------------------------------------------------ */

void test_sizes() {
    /* The header promises one page of LUT. 256 bytes of table plus the echoed
     * uniforms, with no pointer in the struct, so the figure holds on the 32-bit
     * device build as well as here. */
    static_assert(sizeof(VxpePosterize2D) == 260, "posterise LUT is 256 bytes");
    check(sizeof(VxpePosterize2D) == 260, "VxpePosterize2D stayed at 260 bytes");
}

void test_luma() {
    check(vxpe_luma709_565(0x0000) == 0, "black has luma 0");
    check(vxpe_luma709_565(0xFFFF) == 255, "white has luma 255, not 254");
    check(vxpe_luma709_565(0xF800) == 55, "pure red");
    check(vxpe_luma709_565(0x07E0) == 182, "pure green");
    check(vxpe_luma709_565(0x001F) == 18, "pure blue");

    /* Over all 65536 codes against the tenths-of-a-milli reference: the Q8 weights
     * may be off by one step, never more, and the agreement is a measured 53447
     * exact / 12089 one-step. The split is the point: the identical sweep with the
     * rounding bias dropped lands 32624 codes off and up to 2 low, because a
     * truncating luma is systematically dark and shifts every gradient-map bin.
     * tmp/tonemap_oracle.py cross-checks that variant through the shader's own
     * float rounding and reports 32622 off, worst 2. */
    int worst = 0, off1 = 0, exact = 0;
    int worst_code = -1, worst_ref = -1, worst_got = -1;
    for (int c = 0; c < 65536; ++c) {
        const int got = vxpe_luma709_565((uint16_t)c);
        const int ref = ref_luma((uint16_t)c);
        const int d = got > ref ? got - ref : ref - got;
        if (d > worst) {
            worst = d;
            worst_code = c;
            worst_ref = ref;
            worst_got = got;
        }
        off1 += d == 1;
        exact += d == 0;
    }
    check(worst <= 1, "luma never leaves the reference by more than one step");
    check(exact == 53447 && off1 == 12089,
          "luma sits on the shader weights as precisely as measured");
    std::printf("  luma vs exact weights: max delta %d at 0x%04X (ref %d, got %d)\n",
                worst, (unsigned)worst_code, worst_ref, worst_got);

    /* Grey must not be a special case that only works on one channel. Each entry
     * has all three channels at the same 8-bit value, so its luma is that value. */
    int grey_bad = 0;
    for (int i = 0; i < 32; ++i) {
        const int v = widen5(i);
        const int g6 = (v * 63 + 127) / 255;
        const uint16_t grey = vxpe2d_rgb565((uint8_t)v, (uint8_t)widen6(g6), (uint8_t)v);
        const int l = vxpe_luma709_565(grey);
        const int d = l > v ? l - v : v - l;
        grey_bad += d > 2;
    }
    check(grey_bad == 0, "a grey ramp reads as its own brightness");
}

void test_gradient_index() {
    const int counts[] = {1, 2, 3, 5, 8, 16, 32, 64, 128, 255};
    int bad = 0;
    for (unsigned k = 0; k < sizeof(counts) / sizeof(counts[0]); ++k) {
        for (int luma = 0; luma < 256; ++luma) {
            bad += vxpe_gradient_map_index((uint8_t)luma, (uint8_t)counts[k]) !=
                   ref_index((uint8_t)luma, counts[k]);
        }
    }
    check(bad == 0, "the ramp index picks the texel the clamped sampler picks");

    /* count 0 cannot index anything, and luma 255 is the repeat_disable edge that
     * must land on the last entry rather than wrapping to the first. */
    check(vxpe_gradient_map_index(0, 0) == 0 && vxpe_gradient_map_index(255, 0) == 0,
          "an empty map indexes 0 instead of running off a null ramp");
    int edge = 0;
    for (unsigned k = 0; k < sizeof(counts) / sizeof(counts[0]); ++k) {
        edge += vxpe_gradient_map_index(255, (uint8_t)counts[k]) != counts[k] - 1;
        edge += vxpe_gradient_map_index(0, (uint8_t)counts[k]) != 0;
    }
    check(edge == 0, "luma 255 clamps to the last texel and 0 to the first");

    /* floor, not round: for a 2-entry ramp the second band starts at luma 128,
     * because 128*2 already reaches 255. A rounding helper would hand the lower
     * half of the ramp to the upper half and throw away the darkest colour. */
    check(vxpe_gradient_map_index(127, 2) == 0, "the darkest half stays in band 0");
    check(vxpe_gradient_map_index(128, 2) == 1, "and band 1 opens at 128, not 129");
}

void test_posterize_golden_luts() {
    struct Case {
        int colors;
        int dither;
        const uint8_t (*r5)[32];
        const uint8_t (*g6)[64];
        const char* name;
    };
    const Case cases[] = {
        {2, 256, kPost2_256_r5, kPost2_256_g6, "colors 2 at maximum dither"},
        {3, 0, kPost3_0_r5, kPost3_0_g6, "colors 3 undithered"},
        {4, 128, kPost4_128_r5, kPost4_128_g6, "colors 4 at half the maximum offset"},
        {8, 64, kPost8_64_r5, kPost8_64_g6, "colors 8 at an eighth offset"},
        {16, 256, kPost16_256_r5, kPost16_256_g6, "colors 16 at maximum dither"},
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        VxpePosterize2D fx;
        char label[96];
        std::snprintf(label, sizeof(label), "%s: LUT matches the shader maths",
                      cases[i].name);
        check(vxpe_posterize_init(&fx, cases[i].colors, cases[i].dither) == 1, label);
        check(std::memcmp(fx.r, cases[i].r5, sizeof(fx.r)) == 0, label);
        check(std::memcmp(fx.g, cases[i].g6, sizeof(fx.g)) == 0, label);
        std::snprintf(label, sizeof(label), "%s: blue follows red", cases[i].name);
        check(std::memcmp(fx.b, fx.r, sizeof(fx.b)) == 0, label);
        std::snprintf(label, sizeof(label), "%s: uniforms echoed", cases[i].name);
        check(fx.colors == (uint8_t)cases[i].colors &&
                  fx.dither_q8 == (uint16_t)cases[i].dither,
              label);
    }

    /* Two rows of that table are worth naming, because they are what a reader is
     * tempted to "fix". The undithered halves are equal by construction, and the
     * maximum-dither halves are not - every cell but the top one moves, since the
     * plus offset can only push a code up and 31 is already white. */
    int agree = 1, moved = 0;
    for (int i = 0; i < 32; ++i) {
        agree = agree && kPost3_0_r5[0][i] == kPost3_0_r5[1][i];
        moved += kPost2_256_r5[0][i] != kPost2_256_r5[1][i];
    }
    check(agree == 1, "an undithered posterise has one lattice, not two");
    check(moved == 31, "a maximum-dither posterise moves every red cell but white");

    /* The shader's n+1 bands, on a channel wide enough to still show them. */
    VxpePosterize2D fx;
    vxpe_posterize_init(&fx, 2, 0);
    check(fx.r[0][0] == 0 && fx.r[0][16] == 16 && fx.r[0][31] == 31,
          "3 bands on a 5-bit channel: 0, half, full");
    check(fx.g[0][0] == 0 && fx.g[0][32] == 32 && fx.g[0][63] == 63,
          "3 bands on a 6-bit channel: 0, half, full");
}

void test_posterize_colour_pass() {
    /* Every 565 colour through the port and through the shader maths, at three
     * settings: undithered, half offset, maximum offset. */
    struct Case {
        int colors;
        int dither;
        const char* name;
    };
    const Case cases[] = {
        {3, 0, "colors 3 undithered"},
        {2, 128, "colors 2 at half the maximum offset"},
        {16, 256, "colors 16 at maximum dither"},
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        VxpePosterize2D fx;
        vxpe_posterize_init(&fx, cases[i].colors, cases[i].dither);
        char label[128];
        int bad[2] = {0, 0};
        int first_bad = -1;
        for (int c = 0; c < 65536; ++c) {
            for (int p = 0; p < 2; ++p) {
                if (vxpe_posterize_color(&fx, (uint16_t)c, p) !=
                    ref_posterize(cases[i].colors, cases[i].dither, (uint16_t)c, p)) {
                    ++bad[p];
                    if (first_bad < 0) {
                        first_bad = c;
                    }
                }
            }
        }
        std::snprintf(label, sizeof(label), "%s: both parities over all 65536 colours",
                      cases[i].name);
        check(bad[0] == 0 && bad[1] == 0, label);
        if (first_bad >= 0) {
            std::printf("  first colour off the reference at %s: 0x%04X\n",
                        cases[i].name, (unsigned)first_bad);
        }
    }

    /* The clamp both ends of the shader's float maths rely on, reached through the
     * LUT rather than a branch in the draw loop. */
    VxpePosterize2D fx;
    vxpe_posterize_init(&fx, 2, 256);
    check(vxpe_posterize_color(&fx, 0x0000, 0) == 0x0000,
          "black with the minus offset does not wrap below the channel");
    check(vxpe_posterize_color(&fx, 0xFFFF, 1) == 0xFFFF,
          "white with the plus offset does not carry past the channel");

    /* Measured consequence, and the one a game has to be told about: the offset
     * moves black a whole band up on odd parity, and that band moves again. Two
     * posterise passes over the same pixels at maximum dither walk the art toward
     * white, so a frame-looped effect must re-draw from source, not from itself. */
    check(vxpe_posterize_color(&fx, 0x0000, 1) == 0x8410,
          "black on the plus half of a 2-band maximum dither");
    check(vxpe_posterize_color(&fx, 0x8410, 1) == 0xFFFF,
          "and the plus half pushes that band again");
    int unstable = 0;
    for (int c = 0; c < 65536; ++c) {
        for (int p = 0; p < 2; ++p) {
            const uint16_t once = vxpe_posterize_color(&fx, (uint16_t)c, p);
            unstable += vxpe_posterize_color(&fx, once, p) != once;
        }
    }
    check(unstable > 0, "maximum dither is deliberately not idempotent");

    /* A quarter offset is a fixed point on every colour and both halves, which is
     * what makes it the safe setting for a per-frame post-pass. */
    VxpePosterize2D soft;
    vxpe_posterize_init(&soft, 2, 64);
    int stable = 0;
    for (int c = 0; c < 65536; ++c) {
        for (int p = 0; p < 2; ++p) {
            const uint16_t once = vxpe_posterize_color(&soft, (uint16_t)c, p);
            stable += vxpe_posterize_color(&soft, once, p) != once;
        }
    }
    check(stable == 0, "an eighth-offset posterise is a fixed point, both halves");
}

void test_posterize_grid_laws() {
    /* Sweep every setting the uniform allows and record what the RGB565 grid
     * actually does. Anchors, not ranges, because the ranges are not contiguous. */
    int rlev[256] = {0}, glev[256] = {0};
    int rid[256] = {0}, gid[256] = {0};
    int red_blind = 0, green_blind = 0, noops = 0;
    int law_r_bad = 0, law_g_bad = 0;
    for (int colors = 1; colors <= 255; ++colors) {
        VxpePosterize2D f0, f256;
        vxpe_posterize_init(&f0, colors, 0);
        vxpe_posterize_init(&f256, colors, 256);
        uint8_t sr[32] = {0}, sg[64] = {0};
        int is_red_id = 1, is_green_id = 1, ralt = 0, galt = 0;
        for (int i = 0; i < 32; ++i) {
            if (f0.r[0][i] != i || f0.r[1][i] != i) {
                is_red_id = 0;
            }
            ralt += f256.r[0][i] != f256.r[1][i];
            sr[f0.r[0][i]] = 1;
        }
        for (int i = 0; i < 64; ++i) {
            if (f0.g[0][i] != i || f0.g[1][i] != i) {
                is_green_id = 0;
            }
            galt += f256.g[0][i] != f256.g[1][i];
            sg[f0.g[0][i]] = 1;
        }
        for (int i = 0; i < 32; ++i) {
            rlev[colors] += sr[i] != 0;
        }
        for (int i = 0; i < 64; ++i) {
            glev[colors] += sg[i] != 0;
        }
        rid[colors] = is_red_id;
        gid[colors] = is_green_id;
        red_blind += ralt == 0;
        green_blind += galt == 0;
        noops += is_red_id && is_green_id;
        /* The shader's n+1 bands, while the channel is wide enough to hold them:
         * colors 1..29 for a 5-bit channel, 1..51 for a 6-bit one. */
        if (colors <= 29) {
            law_r_bad += rlev[colors] != colors + 1;
        }
        if (colors <= 51) {
            law_g_bad += glev[colors] != colors + 1;
        }
    }
    check(law_r_bad == 0, "all n+1 bands survive on a 5-bit channel for colors 1..29");
    check(law_g_bad == 0, "all n+1 bands survive on a 6-bit channel for colors 1..51");

    /* Past those ranges the double rounding - code to level, level back to code -
     * aliases bands onto each other, so the count stops tracking the uniform and
     * stops growing with it. colors 35 is coarser than colors 32. */
    check(rlev[30] == 30, "colors 30 already loses a band, where the law says 31");
    check(rlev[31] == 32 && rlev[32] == 32, "31 and 32 fold red onto itself");
    check(rid[31] == 1 && rid[32] == 1, "and the red LUT really is the identity there");
    check(glev[32] == 33 && gid[32] == 0,
          "but colors 32 is no no-op: green still maps 64 codes onto 33 levels");
    check(rlev[35] == 28 && rlev[35] < rlev[32],
          "the band count is not monotone in colors: 35 is coarser than 32");
    check(glev[52] == 52, "green loses its first band at colors 52");
    check(gid[63] == 1 && gid[64] == 1, "green folds onto itself at 63 and 64");
    check(rid[64] == 1 && gid[64] == 1, "colors 64 is the first setting that is inert");
    check(noops == 43, "43 of the 255 settings are a no-op undithered");

    /* The offset moves the rounding tie, not the band index, so the two halves stay
     * distinct almost everywhere: only 19 settings blind red and 3 blind green. */
    check(red_blind == 19, "only 19 settings make red blind to maximum dither");
    check(green_blind == 3, "only 3 settings make green blind to maximum dither");

    /* Anchors inside those sets, named so a regression says which one moved rather
     * than just a count - the blind settings are scattered, not a threshold. */
    VxpePosterize2D fx;
    vxpe_posterize_init(&fx, 64, 256);
    int blind64 = 1;
    for (int i = 0; i < 32; ++i) {
        blind64 = blind64 && fx.r[0][i] == fx.r[1][i];
    }
    check(blind64, "colors 64 is one of the settings red cannot dither at");
    vxpe_posterize_init(&fx, 65, 256);
    int alt65 = 0;
    for (int i = 0; i < 32; ++i) {
        alt65 += fx.r[0][i] != fx.r[1][i];
    }
    check(alt65 > 0, "but colors 65 dithers again - the blind settings are scattered");
}

void test_posterize_rect() {
    const uint16_t kColour = 0x7BEFu; /* r15 g31 b15: every channel has room to move */
    VxpePosterize2D fx;
    vxpe_posterize_init(&fx, 2, 256);

    fill_guard();
    for (int i = 0; i < W * H; ++i) {
        gfb[i] = kColour;
    }
    vxpe_posterize_rect(gfb, W, H, 0, 0, W, H, &fx);
    check_guard("a full posterise stays inside the framebuffer");
    uint16_t whole[W * H];
    std::memcpy(whole, gfb, sizeof(whole));
    int phase_bad = 0, p0 = 0;
    for (int row = 0; row < H; ++row) {
        for (int col = 0; col < W; ++col) {
            const int parity = (col + row) & 1;
            p0 += parity == 0;
            phase_bad += gfb[row * W + col] != vxpe_posterize_color(&fx, kColour, parity);
        }
    }
    check(phase_bad == 0, "each cell goes through its own parity half");
    check(p0 == W * H / 2, "the 2x2 lattice splits the rectangle evenly");
    int differs = 0;
    for (int i = 0; i < W * H; ++i) {
        differs += gfb[i] != kColour;
    }
    check(differs == W * H, "a dithered 2-band posterise moves every cell of an even grey");
    /* On a uniform field the lattice has to produce exactly the two parity halves
     * and nothing else: a third colour would mean the phase came from the wrong
     * coordinate, and one colour would mean both halves were built the same. */
    const uint16_t a = gfb[0], b = gfb[1];
    int wrong = a == b ? W * H : 0;
    for (int i = 0; i < W * H; ++i) {
        wrong += gfb[i] != a && gfb[i] != b;
    }
    check(wrong == 0, "and the uniform field comes out as exactly two parity colours");

    /* Screen-anchored phase: re-posterising only part of the frame must reproduce
     * the same cells, because the lattice keys on absolute coordinates the way the
     * Bayer phase does. A port that used the loop-local row and column would shift
     * every cell by the clip origin and beat against the layer underneath. */
    for (int i = 0; i < W * H; ++i) {
        gfb[i] = kColour;
    }
    vxpe_posterize_rect(gfb, W, H, 4, 0, W - 4, H, &fx);
    check_guard("a clipped posterise stays inside the framebuffer");
    int clip_bad = 0, touched_outside = 0;
    for (int row = 0; row < H; ++row) {
        for (int col = 0; col < W; ++col) {
            if (col < 4) {
                touched_outside += gfb[row * W + col] != kColour;
                continue;
            }
            clip_bad += gfb[row * W + col] != whole[row * W + col];
        }
    }
    check(clip_bad == 0, "clipping does not re-anchor the dither lattice");
    check(touched_outside == 0, "and does not draw outside the clip");

    /* The opposite corner: a window that starts inside and runs off the right and
     * bottom edges is cut there, on the same shared clip as the gradient map. */
    for (int i = 0; i < W * H; ++i) {
        gfb[i] = kColour;
    }
    vxpe_posterize_rect(gfb, W, H, W - 4, H - 4, 12, 12, &fx);
    check_guard("a window past the bottom-right edge stops at the edge");
    int edge_bad = 0;
    for (int row = 0; row < H; ++row) {
        for (int col = 0; col < W; ++col) {
            const bool inside = col >= W - 4 && row >= H - 4;
            const uint16_t want = inside ? whole[row * W + col] : kColour;
            edge_bad += gfb[row * W + col] != want;
        }
    }
    check(edge_bad == 0, "and the corner window matches the full-frame cells exactly");

    /* Negative origin and offscreen window: clipped, nothing wrapped, and the
     * additions widened so a huge x cannot overflow into a visible rectangle. */
    fill_guard();
    for (int i = 0; i < W * H; ++i) {
        gfb[i] = kColour;
    }
    vxpe_posterize_rect(gfb, W, H, -8, 0, 8, H, &fx);
    int wrote = 0;
    for (int i = 0; i < W * H; ++i) {
        wrote += gfb[i] != kColour;
    }
    check(wrote == 0, "a rectangle ending at x 0 draws nothing");
    check_guard("and leaves no trace");
    vxpe_posterize_rect(gfb, W, H, -8, -8, 12, 12, &fx);
    int drawn = 0;
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            drawn += gfb[row * W + col] != kColour;
        }
    }
    check(drawn == 16, "a rectangle straddling the origin draws its inside part only");
    check_guard("and the guard bands are intact after the straddle");
    vxpe_posterize_rect(gfb, W, H, 1 << 28, 1 << 28, 1 << 28, 1 << 28, &fx);
    check_guard("an overflowing window is clipped away, not wrapped into the frame");
    int sentinel_pixels = 0;
    for (int i = 0; i < W * H; ++i) {
        sentinel_pixels += gfb[i] == SENTINEL;
    }
    check(sentinel_pixels == 0, "and no pixel of the frame was written by it");

    /* Degenerate calls must not read the LUT at all. */
    for (int i = 0; i < W * H; ++i) {
        gfb[i] = kColour;
    }
    vxpe_posterize_rect(gfb, W, H, 0, 0, 0, 10, &fx);
    vxpe_posterize_rect(gfb, W, H, 0, 0, 10, -3, &fx);
    vxpe_posterize_rect(gfb, W, H, 40, 40, 8, 8, &fx);
    vxpe_posterize_rect(gfb, 0, H, 0, 0, 10, 10, &fx);
    vxpe_posterize_rect(gfb, W, H, 0, 0, W, H, nullptr);
    VxpePosterize2D dead;
    std::memset(&dead, 0, sizeof(dead));
    vxpe_posterize_rect(gfb, W, H, 0, 0, W, H, &dead);
    int left = 0;
    for (int i = 0; i < W * H; ++i) {
        left += gfb[i] != kColour;
    }
    check(left == 0, "degenerate and zeroed-posterise calls draw nothing");
    check(vxpe_posterize_color(&dead, 0x1234, 1) == 0x1234,
          "and a colors 0 struct is a defined pass-through");
    check(vxpe_posterize_color(nullptr, 0x1234, 1) == 0x1234,
          "and so is a missing struct");
}

void test_gradient_map_rect() {
    /* An authored ramp, dark to light, as a VxpeGradientMap2D carries it. */
    const uint16_t ramp4[4] = {0x0000u, 0x4A29u, 0x8C51u, 0xFFFFu};
    const VxpeGradientMap2D map = {ramp4, 4};
    const VxpeGradientMap2D empty = {ramp4, 0};

    fill_guard();
    /* A staircase that is not a gradient in any single channel, so a helper that
     * read only one of them still has to prove itself. */
    for (int row = 0; row < H; ++row) {
        for (int col = 0; col < W; ++col) {
            gfb[row * W + col] = vxpe2d_rgb565((uint8_t)(col * 8),
                                               (uint8_t)(row * 11),
                                               (uint8_t)((col + row) * 4));
        }
    }
    uint16_t before[W * H];
    std::memcpy(before, gfb, sizeof(before));

    vxpe2d_gradient_map_rect(gfb, W, H, 2, 3, 20, 10, &map);
    check_guard("a gradient map stays inside the framebuffer");
    int bad = 0, changed = 0;
    for (int row = 0; row < H; ++row) {
        for (int col = 0; col < W; ++col) {
            const bool inside = col >= 2 && col < 22 && row >= 3 && row < 13;
            const uint16_t want = inside
                ? ramp4[ref_index(vxpe_luma709_565(before[row * W + col]), 4)]
                : before[row * W + col];
            bad += gfb[row * W + col] != want;
            changed += gfb[row * W + col] != before[row * W + col];
        }
    }
    check(bad == 0, "every pixel becomes the ramp texel at its own luma");
    check(changed > 0 && changed <= 20 * 10, "and only the requested window changes");

    /* A ramp whose entries are sorted by luma is a fixed point, which is what lets
     * a game re-colourise the same surface from itself each frame. It is a property
     * of the ramp, not of the helper: an unsorted ramp would move, so the test says
     * which half of the contract it is checking. */
    fill_guard();
    std::memcpy(gfb, before, sizeof(before));
    vxpe2d_gradient_map_rect(gfb, W, H, 0, 0, W, H, &map);
    uint16_t once[W * H];
    std::memcpy(once, gfb, sizeof(once));
    vxpe2d_gradient_map_rect(gfb, W, H, 0, 0, W, H, &map);
    int moved = 0;
    for (int i = 0; i < W * H; ++i) {
        moved += gfb[i] != once[i];
    }
    check(moved == 0, "a luma-sorted ramp is a fixed point on the second pass");

    /* The other side of the clip: a window that starts inside and runs past the
     * right and bottom edges has to be cut at the surface, not wrapped around it.
     * Compared cell by cell rather than by a changed-pixel count, because a black
     * source pixel legitimately maps to a black ramp entry. */
    fill_guard();
    std::memcpy(gfb, before, sizeof(before));
    vxpe2d_gradient_map_rect(gfb, W, H, W - 6, H - 6, 20, 20, &map);
    check_guard("a window past the edge still stops at the edge");
    int edge_missing = 0, edge_spilled = 0;
    for (int row = 0; row < H; ++row) {
        for (int col = 0; col < W; ++col) {
            const bool inside = col >= W - 6 && row >= H - 6;
            const uint16_t want = inside
                ? ramp4[ref_index(vxpe_luma709_565(before[row * W + col]), 4)]
                : before[row * W + col];
            if (gfb[row * W + col] != want) {
                edge_missing += inside;
                edge_spilled += !inside;
            }
        }
    }
    check(edge_missing == 0, "and draws the whole part of it that is on screen");
    check(edge_spilled == 0, "with nothing outside the window touched");

    /* Negative and overflowing windows, and the no-op forms. */
    fill_guard();
    for (int i = 0; i < W * H; ++i) {
        gfb[i] = 0x1234u;
    }
    vxpe2d_gradient_map_rect(gfb, W, H, -5, -5, 5, 5, &map);
    vxpe2d_gradient_map_rect(gfb, W, H, 1 << 28, 0, 1 << 28, 4, &map);
    vxpe2d_gradient_map_rect(gfb, W, H, 0, 0, W, H, &empty);
    vxpe2d_gradient_map_rect(gfb, W, H, 0, 0, W, H, nullptr);
    vxpe2d_gradient_map_rect(nullptr, W, H, 0, 0, W, H, &map);
    int touched = 0;
    for (int i = 0; i < W * H; ++i) {
        touched += gfb[i] != 0x1234u;
    }
    check(touched == 0, "an offscreen, empty or null map draws nothing");
    check_guard("with the guards intact");
}

void test_gradient_map_palette() {
    const uint16_t ramp4[4] = {0x0000u, 0x4A29u, 0x8C51u, 0xFFFFu};
    const VxpeGradientMap2D map = {ramp4, 4};
    const VxpeGradientMap2D empty = {ramp4, 0};

    const uint16_t art[8] = {0x0000u, 0x1234u, 0x8410u, 0xF800u, 0x07E0u, 0x001Fu,
                             0xBD35u, 0xFFFFu};
    VxpePalette2D src;
    std::memset(&src, 0, sizeof(src));
    for (int i = 0; i < 8; ++i) {
        src.color[i] = art[i];
    }
    src.count = 8;

    VxpePalette2D out;
    std::memset(&out, 0, sizeof(out));
    for (int i = 0; i < VXPE_PALETTE_MAX; ++i) {
        out.color[i] = SENTINEL;
    }
    const int n = vxpe_pal_gradient_map_palette(&out, &src, &map);
    check(n == 8 && out.count == 8, "the remap reports the entries it touched");
    int bad = 0;
    for (int i = 0; i < 8; ++i) {
        bad += out.color[i] != ramp4[ref_index(vxpe_luma709_565(art[i]), 4)];
    }
    check(bad == 0, "each palette entry takes the ramp colour at its own luma");
    int untouched = 1;
    for (int i = 8; i < VXPE_PALETTE_MAX; ++i) {
        untouched = untouched && out.color[i] == SENTINEL;
    }
    check(untouched == 1, "and entries past the count are not written");

    /* In place is the form a runtime re-skin uses: the index plane is shared, so
     * the palette has to be remappable without a second buffer. */
    VxpePalette2D inplace = src;
    check(vxpe_pal_gradient_map_palette(&inplace, &inplace, &map) == 8,
          "an in-place remap reports its count");
    int same = 1;
    for (int i = 0; i < 8; ++i) {
        same = same && inplace.color[i] == out.color[i];
    }
    check(same == 1, "and gives exactly the same palette as the two-buffer form");

    /* The count is a byte, so a hand-built palette can claim more entries than the
     * 32 the struct holds; the remap has to clamp rather than run past the array. */
    VxpePalette2D over;
    std::memset(&over, 0, sizeof(over));
    over.count = 33;
    check(vxpe_pal_gradient_map_palette(&over, &over, &map) == VXPE_PALETTE_MAX,
          "a palette claiming 33 entries remaps 32 and stops");

    VxpePalette2D none;
    std::memset(&none, 0, sizeof(none));
    check(vxpe_pal_gradient_map_palette(&none, &none, &map) == 0,
          "an empty palette remaps nothing");
    check(vxpe_pal_gradient_map_palette(&out, &src, &empty) == 0,
          "and so does an empty map");
    check(vxpe_pal_gradient_map_palette(nullptr, &src, &map) == 0,
          "and a missing destination");
}

/* --- the indexed gradient map ------------------------------------------------- */

constexpr int PW = 32;
constexpr int PH = 24;
constexpr int PGUARD = 512;
constexpr uint8_t PSENTINEL = 0x5Au;

uint8_t pguarded[PGUARD + PW * PH + PGUARD];
uint8_t* const gplane = pguarded + PGUARD;

void fill_pguard() {
    for (int i = 0; i < PGUARD; ++i) {
        pguarded[i] = PSENTINEL;
        pguarded[PGUARD + PW * PH + i] = PSENTINEL;
    }
    for (int i = 0; i < PW * PH; ++i) {
        gplane[i] = (uint8_t)i;
    }
}

/* The same guarded buffer with a plane whose every byte is a real palette index:
 * the i & 255 pattern above is the R8 coverage test, but it also makes 224 of the
 * 256 bytes fixed points of the LUT, which is the worst possible fixture for
 * measuring which pixels a window actually touched. */
void fill_pguard_pal() {
    for (int i = 0; i < PGUARD; ++i) {
        pguarded[i] = PSENTINEL;
        pguarded[PGUARD + PW * PH + i] = PSENTINEL;
    }
    for (int i = 0; i < PW * PH; ++i) {
        gplane[i] = (uint8_t)(i & 31);
    }
}

void check_pguard(const char* what) {
    bool ok = true;
    for (int i = 0; i < PGUARD && ok; ++i) {
        ok = pguarded[i] == PSENTINEL &&
             pguarded[PGUARD + PW * PH + i] == PSENTINEL;
    }
    check(ok, what);
}

/* The core's quantizer restated by hand: the smallest 2*dR^2 + 4*dG^2 + dB^2
 * over the palette, first entry wins a tie - the same rule VxpPalette2D's
 * nearest2() applies, arrived at from the widened channel codes instead of from
 * the shared helper. */
int ref_snap(const VxpePalette2D* p, uint16_t color) {
    int best = 0;
    long best_d = -1;
    for (int i = 0; i < p->count; ++i) {
        const int pr = widen5((p->color[i] >> 11) & 31u);
        const int pg = widen6((p->color[i] >> 5) & 63u);
        const int pb = widen5(p->color[i] & 31u);
        const int r = widen5((color >> 11) & 31u);
        const int g = widen6((color >> 5) & 63u);
        const int b = widen5(color & 31u);
        const long dr = r - pr, dg = g - pg, db = b - pb;
        const long d = 2 * dr * dr + 4 * dg * dg + db * db;
        if (best_d < 0 || d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

/* A saturated-but-not-primary base, written as the code itself so the goldens
 * cannot drift if the helper's rounding changes. Measured: codes 24/55/21, i.e.
 * widened (197, 223, 173) - a light sage, hue away from all three axes so the
 * default ramp's hue drift moves every channel and a single-channel regression
 * cannot pass by accident. */
constexpr uint16_t PROBE_BASE = 0xC6F5u;

void grey_palette(VxpePalette2D* p) {
    std::memset(p, 0, sizeof(*p));
    for (int i = 0; i < VXPE_PALETTE_MAX; ++i) {
        const int v = widen5(i);
        p->color[i] = vxpe2d_rgb565((uint8_t)v, (uint8_t)v, (uint8_t)v);
    }
    p->count = VXPE_PALETTE_MAX;
}

void test_pal_gradient_map() {
    /* 256 bytes of index LUT + 64 of ramp + four echoed counts, with no pointer in
     * the struct, so the figure holds on the 32-bit device build as well as here. */
    static_assert(sizeof(VxpePalGradientMap) == 324,
                  "indexed gradient map is one LUT plus one ramp");
    check(sizeof(VxpePalGradientMap) == 324,
          "VxpePalGradientMap stayed at 324 bytes");

    VxpeRamp2D cfg;
    vxpe_pal_ramp_default(&cfg);
    VxpePalette2D greys, dst;
    grey_palette(&greys);
    uint16_t ramp[8];
    check(vxpe_pal_ramp(ramp, 8, PROBE_BASE, &cfg) == 8,
          "the probe ramp builds");
    std::memset(&dst, 0, sizeof(dst));
    for (int i = 0; i < 8; ++i) {
        dst.color[i] = ramp[i];
    }
    dst.count = 8;

    VxpePalGradientMap fx;
    const int ok = vxpe_pal_gradient_map_init(
        &fx, &greys, &dst, PROBE_BASE, &cfg, 8, VXPE_PAL_GRADIENT_NO_TRANSPARENT);
    check(ok == 1, "the indexed map initialises");
    check(fx.src_count == 32 && fx.ramp_count == 8 && fx.dst_count == 8,
          "and echoes the three counts it resolved");
    check(fx.transparent == VXPE_PAL_GRADIENT_NO_TRANSPARENT,
          "and records that no entry is pinned");

    /* Golden LUT, measured rather than reasoned (tmp/pg_probe.cpp). It is the
     * strongest single assertion in this test: the destination palette is the ramp
     * itself, so the snap is exact and the map degenerates to the pure band law -
     * every one of the 32 greys lands on floor(luma * 8 / 255), and the 5-bit grey
     * grid is spaced so that exactly four of them fall in each of the eight bands.
     * A wrong divide, a missing clamp at the top band, or an off-by-one in
     * vxpe_gradient_map_index() all show up as a byte that is one too high or a
     * tail of 8s where the last block should be 7s. */
    static const uint8_t kGolden[32] = {
        0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3,
        4, 4, 4, 4, 5, 5, 5, 5, 6, 6, 6, 6, 7, 7, 7, 7};
    int bad = 0;
    for (int i = 0; i < 32; ++i) {
        bad += fx.index_of[i] != kGolden[i];
    }
    check(bad == 0, "32 greys onto an 8-step ramp land on four per band");
    int used[8] = {0};
    for (int i = 0; i < 32; ++i) {
        ++used[fx.index_of[i]];
    }
    bad = 0;
    for (int i = 0; i < 8; ++i) {
        bad += used[i] != 4;
    }
    check(bad == 0, "and every ramp entry is used, none twice over");

    /* Unresolved bytes are themselves. The plane is R8 (indexed_max_index 255), so
     * a byte of 200 is legal input even though no 32-entry palette has one, and
     * reading a 32-entry table with it would be out of bounds rather than wrong. */
    bad = 0;
    for (int i = 32; i < 256; ++i) {
        bad += fx.index_of[i] != i;
    }
    check(bad == 0, "the LUT tail past the palette is identity, not garbage");
    VxpePalette2D small = greys;
    small.count = 5;
    check(vxpe_pal_gradient_map_init(&fx, &small, &dst, PROBE_BASE, &cfg, 8,
                                     VXPE_PAL_GRADIENT_NO_TRANSPARENT) == 1 &&
              fx.index_of[5] == 5 && fx.index_of[31] == 31,
          "and entries past a shorter source count pass through too");
}

void test_pal_gradient_map_reference() {
    /* Agreement with an independently restated reference over a wide grid of
     * source palettes, destinations, step counts and transparent indices. The
     * reference builds no LUT: it takes the luma, finds the covering band by
     * cross-multiplication, and scans the destination metric by hand. */
    VxpeRamp2D cfg;
    vxpe_pal_ramp_default(&cfg);
    uint16_t ramp[VXPE_PALETTE_MAX];
    VxpePalette2D greys, few;
    grey_palette(&greys);
    std::memset(&few, 0, sizeof(few));
    const uint16_t art[6] = {0x0000u, 0xF800u, 0x07E0u, 0x001Fu, 0xBD35u, 0xFFFFu};
    for (int i = 0; i < 6; ++i) {
        few.color[i] = art[i];
    }
    few.count = 6;

    int mismatches = 0, combos = 0, distinct_worst = 0;
    const int counts[] = {1, 2, 3, 5, 8, 16, 32};
    for (int pi = 0; pi < 2; ++pi) {
        const VxpePalette2D* src = pi ? &few : &greys;
        for (int ci = 0; ci < 7; ++ci) {
            const int n = counts[ci];
            for (int base = 0; base < 65536; base += 1543) {
                const uint16_t probe = (uint16_t)base;
                vxpe_pal_ramp(ramp, n, probe, &cfg);
                VxpePalette2D dst;
                std::memset(&dst, 0, sizeof(dst));
                for (int i = 0; i < n; ++i) {
                    dst.color[i] = ramp[i];
                }
                dst.count = (uint8_t)n;
                const int hole = (base + n) % (src->count + 1);
                VxpePalGradientMap fx;
                if (!vxpe_pal_gradient_map_init(&fx, src, &dst, probe, &cfg, n,
                                                hole <= 31 ? hole
                                                           : (int)VXPE_PAL_GRADIENT_NO_TRANSPARENT)) {
                    ++mismatches;
                    continue;
                }
                ++combos;
                bool seen[VXPE_PALETTE_MAX] = {false};
                int distinct = 0;
                for (int i = 0; i < src->count; ++i) {
                    if (i == hole) {
                        /* pinned to itself: a hole has no colour to take a luma
                         * from, so no expectation applies to it */
                        continue;
                    }
                    const int expect = ref_snap(
                        &dst, ramp[ref_index(vxpe_luma709_565(src->color[i]), n)]);
                    mismatches += fx.index_of[i] != expect;
                    if (!seen[fx.index_of[i]]) {
                        seen[fx.index_of[i]] = true;
                        ++distinct;
                    }
                }
                if (distinct > distinct_worst) {
                    distinct_worst = distinct;
                }
            }
        }
    }
    check(mismatches == 0,
          "the resolved LUT is the band sample snapped by hand, on every combo");
    check(combos == 602, "and the grid really ran that many times");
    std::printf("  indexed map: %d palette/ramp/hole combos checked, %d distinct "
                "destination entries at most\n",
                combos, distinct_worst);
}

void test_pal_gradient_map_ramp_is_destination() {
    /* When the destination palette *is* the ramp, snapping is exact and the map is
     * the ramp index itself - so the LUT becomes a direct read of the band law
     * through a second, unrelated code path (the nearest search). */
    VxpeRamp2D cfg;
    vxpe_pal_ramp_default(&cfg);
    uint16_t ramp[VXPE_PALETTE_MAX];
    const int n = vxpe_pal_ramp(ramp, 16, PROBE_BASE, &cfg);
    check(n == 16, "the 16-step probe ramp builds");
    VxpePalette2D greys, dst;
    grey_palette(&greys);
    std::memset(&dst, 0, sizeof(dst));
    for (int i = 0; i < 16; ++i) {
        dst.color[i] = ramp[i];
    }
    dst.count = 16;
    VxpePalGradientMap fx;
    check(vxpe_pal_gradient_map_init(&fx, &greys, &dst, PROBE_BASE, &cfg, 16,
                                     VXPE_PAL_GRADIENT_NO_TRANSPARENT) == 1,
          "and the map onto it initialises");
    int bad = 0, unused = 0;
    for (int i = 0; i < 32; ++i) {
        bad += fx.index_of[i] !=
               (uint8_t)ref_index(vxpe_luma709_565(greys.color[i]), 16);
    }
    check(bad == 0, "greys onto their own ramp read out the band index");
    /* Measured (tmp/pg_probe3.cpp): the 32-entry 5-bit grey grid lands two to a
     * band across all sixteen bands, so the ramp the artist asked for is the ramp
     * the plane can reach. A luma biased low, or a band law that clamps early,
     * empties the top entries and this reports the count that went unused. */
    for (int i = 0; i < 16; ++i) {
        bool hit = false;
        for (int j = 0; j < 32; ++j) {
            hit = hit || fx.index_of[j] == i;
        }
        unused += !hit;
    }
    check(unused == 0, "and the 16-step ramp is used in all 16 entries");
    static const uint8_t kGolden16[32] = {
        0,  0,  1,  1,  2,  2,  3,  3,  4,  4,  5,  5,  6,  6,  7,  7,
        8,  8,  9,  9,  10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15};
    bad = 0;
    for (int i = 0; i < 32; ++i) {
        bad += fx.index_of[i] != kGolden16[i];
    }
    check(bad == 0, "and the 16-band LUT is exactly the measured two-to-a-band");

    /* An inverted preset is a duotone negative, not a no-op: val_start above
     * val_end has to send dark sources to the bright entries. */
    VxpeRamp2D inv = cfg;
    const uint8_t keep = inv.val_start;
    inv.val_start = inv.val_end;
    inv.val_end = keep;
    check(vxpe_pal_gradient_map_init(&fx, &greys, &dst, PROBE_BASE, &inv, 16,
                                     VXPE_PAL_GRADIENT_NO_TRANSPARENT) == 1,
          "an inverted ramp initialises");
    int still = 1, flipped = 0;
    for (int i = 0; i < 32; ++i) {
        const uint8_t k = fx.index_of[i];
        still = still && (k < 16);
        flipped += k > 8;
    }
    check(still == 1 && flipped > 0,
          "and the map reads the ramp backwards into its bright half");
}

void test_pal_gradient_map_transparent() {
    VxpeRamp2D cfg;
    vxpe_pal_ramp_default(&cfg);
    uint16_t ramp[VXPE_PALETTE_MAX];
    vxpe_pal_ramp(ramp, 8, PROBE_BASE, &cfg);
    VxpePalette2D greys, dst;
    grey_palette(&greys);
    std::memset(&dst, 0, sizeof(dst));
    for (int i = 0; i < 8; ++i) {
        dst.color[i] = ramp[i];
    }
    dst.count = 8;

    VxpePalGradientMap fx;
    check(vxpe_pal_gradient_map_init(&fx, &greys, &dst, PROBE_BASE, &cfg, 8, 0) == 1,
          "a pinned hole initialises");
    check(fx.transparent == 0 && fx.index_of[0] == 0,
          "index 0 keeps itself when it is named as the hole");
    check(fx.index_of[1] == 0,
          "and the darkest real colour still maps, so the pin is not a clamp");

    /* The core's indexed sprites carry the hole per sprite, not per format, so
     * any palette entry can be the one that must survive. */
    check(vxpe_pal_gradient_map_init(&fx, &greys, &dst, PROBE_BASE, &cfg, 8, 31) == 1,
          "a hole at the top of the palette initialises");
    check(fx.index_of[31] == 31, "and stays itself");
    /* Upstream's indexed format makes 0 the hole, but a plane may hold an
     * out-of-palette byte; naming an index past the palette must not corrupt the
     * entries below it. */
    check(vxpe_pal_gradient_map_init(&fx, &greys, &dst, PROBE_BASE, &cfg, 8, 200) == 1,
          "a hole outside the palette initialises");
    check(fx.transparent == VXPE_PAL_GRADIENT_NO_TRANSPARENT &&
              fx.index_of[200] == 200 && fx.index_of[0] == 0,
          "and pins nothing, leaving index 0 to map normally");
}

void test_pal_gradient_map_rect() {
    VxpeRamp2D cfg;
    vxpe_pal_ramp_default(&cfg);
    uint16_t ramp[VXPE_PALETTE_MAX];
    vxpe_pal_ramp(ramp, 8, PROBE_BASE, &cfg);
    VxpePalette2D greys, dst;
    grey_palette(&greys);
    std::memset(&dst, 0, sizeof(dst));
    for (int i = 0; i < 8; ++i) {
        dst.color[i] = ramp[i];
    }
    dst.count = 8;
    VxpePalGradientMap fx;
    check(vxpe_pal_gradient_map_init(&fx, &greys, &dst, PROBE_BASE, &cfg, 8,
                                     VXPE_PAL_GRADIENT_NO_TRANSPARENT) == 1,
          "the rectangle test has a resolved map");

    /* Whole plane: every byte 0..255 occurs, because the pattern is i & 255 over
     * 768 cells, so this is also the test that a legal R8 byte above the palette
     * neither crashes nor gets recoloured. */
    fill_pguard();
    vxpe_pal_gradient_map_rect(gplane, gplane, PW, PH, 0, 0, 0, PW, PH, &fx);
    check_pguard("the whole-plane map stays inside the buffer");
    int bad = 0;
    for (int i = 0; i < PW * PH; ++i) {
        const uint8_t in = (uint8_t)i;
        bad += gplane[i] != vxpe_pal_gradient_map_index(&fx, in);
    }
    check(bad == 0, "and the plane matches the LUT byte for byte");
    /* Of the 256 distinct bytes, only 1..31 move: 0 is the map's single fixed
     * point and 32..255 are the unresolved tail. Each value occurs three times in
     * a 768-cell i & 255 sweep, so 93 cells change and 675 are untouched. A LUT
     * whose tail were anything but identity would show up as a much bigger count. */
    int moved = 0;
    for (int i = 0; i < PW * PH; ++i) {
        moved += gplane[i] != (uint8_t)i;
    }
    check(moved == 93, "the unresolved tail leaves 675 of the 768 cells alone");

    /* stride 0 means the plane's width, as in VxpeSpritePal. */
    fill_pguard();
    vxpe_pal_gradient_map_rect(gplane, gplane, PW, PH, 0, 0, 0, PW, PH, &fx);
    uint8_t other[PW * PH];
    std::memcpy(other, gplane, sizeof(other));
    fill_pguard();
    vxpe_pal_gradient_map_rect(gplane, gplane, PW, PH, PW, 0, 0, PW, PH, &fx);
    bad = 0;
    for (int i = 0; i < PW * PH; ++i) {
        bad += gplane[i] != other[i];
    }
    check(bad == 0, "an explicit stride of width equals the implicit one");

    /* A sub-window leaves the rest of the plane exactly as found. */
    fill_pguard_pal();
    uint8_t before[PW * PH];
    std::memcpy(before, gplane, sizeof(before));
    vxpe_pal_gradient_map_rect(gplane, gplane, PW, PH, 0, 4, 3, 10, 6, &fx);
    check_pguard("a sub-window does not run past the plane");
    int touched = 0, missed = 0;
    for (int row = 0; row < PH; ++row) {
        for (int col = 0; col < PW; ++col) {
            const int i = row * PW + col;
            const bool inside = col >= 4 && col < 14 && row >= 3 && row < 9;
            const bool moved = gplane[i] != before[i];
            touched += inside && moved;
            missed += !inside && moved;
        }
    }
    check(missed == 0, "and only the window's own bytes change");
    /* The n=8 LUT has exactly one fixed point, index 0, and this window never
     * touches a column that is 0 mod 32 - so all 60 bytes move. A window that
     * silently stopped at its first row would show 6, a clipped width less than 56. */
    check(touched == 60, "and every byte of the window moves");

    /* Clipping, in both directions, and empty windows. */
    fill_pguard_pal();
    std::memcpy(before, gplane, sizeof(before));
    vxpe_pal_gradient_map_rect(gplane, gplane, PW, PH, 0, -8, -8, 16, 16, &fx);
    check_pguard("a negative origin clips instead of wrapping");
    int outside_changed = 0, inside_changed = 0;
    for (int row = 0; row < PH; ++row) {
        for (int col = 0; col < PW; ++col) {
            const int i = row * PW + col;
            const bool inside = row < 8 && col < 8;
            const bool moved = gplane[i] != before[i];
            outside_changed += !inside && moved;
            inside_changed += inside && moved;
        }
    }
    check(outside_changed == 0,
          "and the clip stops at 0,0 rather than drawing off the top-left");
    /* 8x8 = 64 clipped bytes, of which the eight at column 0 hold index 0 - the
     * map's only fixed point - so 56 of them have to move. */
    check(inside_changed == 56, "and covers exactly the 8x8 corner it overlaps");

    fill_pguard_pal();
    std::memcpy(before, gplane, sizeof(before));
    vxpe_pal_gradient_map_rect(gplane, gplane, PW, PH, 0, PW, 0, 8, 8, &fx);
    vxpe_pal_gradient_map_rect(gplane, gplane, PW, PH, 0, 0, PH, 8, 8, &fx);
    vxpe_pal_gradient_map_rect(gplane, gplane, PW, PH, 0, 0, 0, 0, 8, &fx);
    vxpe_pal_gradient_map_rect(gplane, gplane, PW, PH, 0, 8, 8, -4, -4, &fx);
    check_pguard("a fully outside or empty window draws nothing");
    int unchanged = 1;
    for (int i = 0; i < PW * PH; ++i) {
        unchanged = unchanged && gplane[i] == before[i];
    }
    check(unchanged == 1, "and leaves every byte as it was");

    /* A stride narrower than the plane aliases rows onto each other; the call is
     * refused rather than drawn. */
    fill_pguard_pal();
    std::memcpy(before, gplane, sizeof(before));
    vxpe_pal_gradient_map_rect(gplane, gplane, PW, PH, PW - 4, 0, 0, PW, PH, &fx);
    int aliased = 0;
    for (int i = 0; i < PW * PH; ++i) {
        aliased += gplane[i] != before[i];
    }
    check(aliased == 0, "a stride under the width is refused, not drawn");

    /* Two buffers, so a caller can keep the original plane. */
    fill_pguard_pal();
    uint8_t out2[PW * PH];
    vxpe_pal_gradient_map_rect(gplane, out2, PW, PH, 0, 0, 0, PW, PH, &fx);
    int src_untouched = 1, dst_matches = 1;
    for (int i = 0; i < PW * PH; ++i) {
        src_untouched = src_untouched && gplane[i] == (uint8_t)(i & 31);
        dst_matches = dst_matches && out2[i] == fx.index_of[(uint8_t)(i & 31)];
    }
    check(src_untouched == 1, "a separate destination leaves the source alone");
    check(dst_matches == 1, "and holds exactly the LUT's answer");
}

void test_pal_gradient_map_ramp_order() {
    /* The measured caveat the header documents: interpolating saturation means the
     * ramp's Rec.709 luma is not monotone in its position, so a gradient map is a
     * position sample and never a promise about neighbouring brightness. Swept
     * over every base colour, the same law tmp/pg_probe2.cpp reports. */
    VxpeRamp2D cfg;
    vxpe_pal_ramp_default(&cfg);
    uint16_t ramp[VXPE_PALETTE_MAX];
    int unsorted8 = 0, unsorted16 = 0, unsorted32 = 0, dup32 = 0;
    int worst8 = 0, worst32 = 0;
    for (int b = 0; b < 65536; ++b) {
        const uint16_t base = (uint16_t)b;
        for (int n = 8; n <= 32; n += 8) {
            vxpe_pal_ramp(ramp, n, base, &cfg);
            int inv = 0, dup = 0;
            for (int i = 1; i < n; ++i) {
                inv += vxpe_luma709_565(ramp[i]) < vxpe_luma709_565(ramp[i - 1]);
                dup += ramp[i] == ramp[i - 1];
            }
            if (n == 8) {
                unsorted8 += inv > 0;
                worst8 = inv > worst8 ? inv : worst8;
            } else if (n == 16) {
                unsorted16 += inv > 0;
            } else {
                unsorted32 += inv > 0;
                dup32 += dup > 0;
                worst32 = inv > worst32 ? inv : worst32;
            }
        }
    }
    check(unsorted8 == 722 && worst8 == 2,
          "8-step ramps leave the luma order on 722 of 65536 bases, worst 2 swaps");
    check(unsorted16 == 2270, "16-step ramps do it on 2270");
    check(unsorted32 == 10096 && worst32 == 6,
          "32-step ramps on 10096, worst 6 swaps");
    check(dup32 == 2868, "and 2868 of those 32-step ramps repeat a colour twice");
    std::printf("  ramp luma order over all 65536 bases (default preset): "
                "%d unsorted at n=8, %d at n=16, %d at n=32; %d with an equal "
                "neighbour at n=32\n",
                unsorted8, unsorted16, unsorted32, dup32);
}

void test_pal_gradient_map_bad_args() {
    VxpeRamp2D cfg;
    vxpe_pal_ramp_default(&cfg);
    VxpePalette2D greys, one;
    grey_palette(&greys);
    std::memset(&one, 0, sizeof(one));
    one.color[0] = 0x7BEF;
    one.count = 1;

    VxpePalGradientMap fx;
    /* Every rejection still has to leave a defined identity LUT, because the plane
     * loop reads it whether or not the caller checked the return value. */
    int rejected = 0;
    rejected += !vxpe_pal_gradient_map_init(&fx, nullptr, &one, PROBE_BASE, &cfg, 8, 0);
    check(fx.index_of[7] == 7, "a missing source palette gives an identity LUT");
    rejected += !vxpe_pal_gradient_map_init(&fx, &greys, nullptr, PROBE_BASE, &cfg, 8, 0);
    check(fx.index_of[7] == 7, "a missing destination does too");
    rejected += !vxpe_pal_gradient_map_init(&fx, &greys, &one, PROBE_BASE, nullptr, 8, 0);
    check(fx.index_of[7] == 7, "and a missing ramp");
    rejected += !vxpe_pal_gradient_map_init(&fx, &greys, &one, PROBE_BASE, &cfg, 0, 0);
    check(fx.index_of[7] == 7, "and a zero ramp count");
    rejected += !vxpe_pal_gradient_map_init(&fx, &greys, &one, PROBE_BASE, &cfg, -3, 0);
    check(fx.index_of[7] == 7, "and a negative one");
    VxpePalette2D empty;
    std::memset(&empty, 0, sizeof(empty));
    rejected += !vxpe_pal_gradient_map_init(&fx, &empty, &one, PROBE_BASE, &cfg, 8, 0);
    rejected += !vxpe_pal_gradient_map_init(&fx, &greys, &empty, PROBE_BASE, &cfg, 8, 0);
    check(rejected == 7, "all seven misuses are refused");
    int identity = 1;
    for (int i = 0; i < 256; ++i) {
        identity = identity && fx.index_of[i] == i;
    }
    check(identity == 1, "and the last of them leaves the whole LUT as identity");
    check(fx.src_count == 0 && fx.ramp_count == 0 && fx.dst_count == 0,
          "with every count echoed as zero");
    check(vxpe_pal_gradient_map_init(nullptr, &greys, &one, PROBE_BASE, &cfg, 8, 0) == 0,
          "and a missing struct is refused without dereferencing");

    /* ramp_count past the palette is clamped, the way vxpe_pal_ramp() clamps it,
     * so a 64-step request is a 32-step map rather than a ramp write off the end. */
    check(vxpe_pal_gradient_map_init(&fx, &greys, &one, PROBE_BASE, &cfg, 64,
                                     VXPE_PAL_GRADIENT_NO_TRANSPARENT) == 1 &&
              fx.ramp_count == VXPE_PALETTE_MAX,
          "a 64-step ramp is clamped to 32");
    VxpePalette2D over = greys;
    over.count = 33;
    check(vxpe_pal_gradient_map_init(&fx, &over, &one, PROBE_BASE, &cfg, 8,
                                     VXPE_PAL_GRADIENT_NO_TRANSPARENT) == 1 &&
              fx.src_count == VXPE_PALETTE_MAX,
          "and a source palette claiming 33 entries resolves 32");

    fill_pguard();
    vxpe_pal_gradient_map_rect(nullptr, gplane, PW, PH, 0, 0, 0, PW, PH, &fx);
    vxpe_pal_gradient_map_rect(gplane, nullptr, PW, PH, 0, 0, 0, PW, PH, &fx);
    vxpe_pal_gradient_map_rect(gplane, gplane, PW, PH, 0, 0, 0, PW, PH, nullptr);
    vxpe_pal_gradient_map_rect(gplane, gplane, 0, PH, 0, 0, 0, PW, PH, &fx);
    vxpe_pal_gradient_map_rect(gplane, gplane, PW, 0, 0, 0, 0, PW, PH, &fx);
    check_pguard("the rectangle ignores null and zero-sized calls");
    int untouched = 1;
    for (int i = 0; i < PW * PH; ++i) {
        untouched = untouched && gplane[i] == (uint8_t)i;
    }
    check(untouched == 1, "and writes nothing on them");
    check(vxpe_pal_gradient_map_index(nullptr, 200) == 200,
          "the single-index read passes through without a struct");
}

void test_ramp_from_keys() {
    const uint16_t bw[2] = {0x0000u, 0xFFFFu};
    const uint16_t hues[4] = {0x0000u, 0xF800u, 0x001Fu, 0xFFFFu};
    const uint16_t red_blue[2] = {0xF800u, 0x001Fu};
    const uint16_t one[1] = {0x1234u};

    /* A black-to-white ramp is the sanity case: exact endpoints, monotone per
     * channel, and near-grey. The grid cannot hold an exact grey at every level, so
     * the bound is the channel step, not zero. */
    const int sizes[] = {2, 3, 4, 5, 6, 9, 17, 33, 65, 129, 255};
    uint16_t ramp[255];
    int worst_spread = 0, monotone_bad = 0, end_bad = 0, grey_bad = 0, build_bad = 0;
    for (unsigned s = 0; s < sizeof(sizes) / sizeof(sizes[0]); ++s) {
        const int n = sizes[s];
        build_bad += vxpe_gradient_ramp_from_keys(ramp, n, bw, 2) != n;
        end_bad += ramp[0] != 0x0000u || ramp[n - 1] != 0xFFFFu;
        int prev[3] = {-1, -1, -1};
        for (int i = 0; i < n; ++i) {
            const int c[3] = {(ramp[i] >> 11) & 31, (ramp[i] >> 5) & 63,
                              ramp[i] & 31};
            for (int k = 0; k < 3; ++k) {
                monotone_bad += c[k] < prev[k];
            }
            const int w[3] = {widen5(c[0]), widen6(c[1]), widen5(c[2])};
            int hi = w[0], lo = w[0];
            if (w[1] > hi) hi = w[1];
            if (w[2] > hi) hi = w[2];
            if (w[1] < lo) lo = w[1];
            if (w[2] < lo) lo = w[2];
            if (hi - lo > worst_spread) worst_spread = hi - lo;
            grey_bad += hi - lo > 8;
            prev[0] = c[0];
            prev[1] = c[1];
            prev[2] = c[2];
        }
    }
    check(build_bad == 0, "a two-key ramp builds at every length a map can carry");
    check(end_bad == 0, "with the endpoints exactly the two keys");
    check(monotone_bad == 0, "and every channel brightening monotonically between them");
    check(grey_bad == 0, "and no entry going chromatic on the way");
    std::printf("  black->white ramps: worst channel spread %d (5-bit step is 8)\n",
                worst_spread);

    /* Interpolating per channel is the point of the Gradient.gdshaderinc split: a
     * red-to-blue ramp passes through a desaturated purple the way a screen-space
     * gradient does. Frozen to the measured bytes, because a luma-space or
     * hue-space lerp gives different ones and would silently change what a saved
     * ramp looks like on the device. */
    uint16_t rb[5];
    vxpe_gradient_ramp_from_keys(rb, 5, red_blue, 2);
    const uint16_t want_rb[5] = {0xF800u, 0xB808u, 0x8010u, 0x4017u, 0x001Fu};
    int rb_bad = 0;
    for (int i = 0; i < 5; ++i) {
        rb_bad += rb[i] != want_rb[i];
    }
    check(rb_bad == 0, "a red-to-blue 5-ramp sits on the measured per-channel lerp");
    check(rb[2] == 0x8010u, "and its midpoint is the desaturated one, not a hue swing");

    /* Multi-key: the keys have to land on the ramp's own stops. With 7 entries over
     * 4 keys, the segment length divides evenly, so keys 0..3 sit at 0, 2, 4, 6. */
    uint16_t h[7];
    check(vxpe_gradient_ramp_from_keys(h, 7, hues, 4) == 7, "a four-key ramp builds");
    check(h[0] == hues[0] && h[2] == hues[1] && h[4] == hues[2] && h[6] == hues[3],
          "and each key lands exactly on its stop");
    check(h[1] != hues[0] && h[1] != hues[1], "and the in-between stops are interpolated");

    uint16_t single[5];
    vxpe_gradient_ramp_from_keys(single, 5, one, 1);
    int flat = 1;
    for (int i = 0; i < 5; ++i) {
        flat = flat && single[i] == 0x1234u;
    }
    check(flat == 1, "one key gives a flat ramp, not a divide by zero");
    uint16_t first[1];
    vxpe_gradient_ramp_from_keys(first, 1, hues, 4);
    check(first[0] == hues[0], "and a length-1 ramp is the first key");

    int refused = 0;
    refused += vxpe_gradient_ramp_from_keys(ramp, 0, bw, 2) != 0;
    refused += vxpe_gradient_ramp_from_keys(ramp, -1, bw, 2) != 0;
    refused += vxpe_gradient_ramp_from_keys(ramp, 256, bw, 2) != 0;
    refused += vxpe_gradient_ramp_from_keys(ramp, 4, bw, 0) != 0;
    refused += vxpe_gradient_ramp_from_keys(ramp, 4, bw, 256) != 0;
    refused += vxpe_gradient_ramp_from_keys(nullptr, 4, bw, 2) != 0;
    refused += vxpe_gradient_ramp_from_keys(ramp, 4, nullptr, 2) != 0;
    check(refused == 0, "invalid ramp requests return 0 and write nothing");

    /* A ramp longer than a uint8_t count would be silently unreachable through a
     * VxpeGradientMap2D, so the refusal is the whole contract there. */
    uint16_t probe[4] = {0xBEEFu, 0xBEEFu, 0xBEEFu, 0xBEEFu};
    check(vxpe_gradient_ramp_from_keys(probe, 256, bw, 2) == 0 && probe[0] == 0xBEEFu,
          "a 256-entry ramp is refused, not truncated into an unreachable map");
}

void test_bad_arguments() {
    /* Every rejected request has to leave a defined struct, because the draw loop
     * reads fx->colors with no branch of its own. */
    VxpePosterize2D fx;
    const int bad_colors[] = {0, -1, 256, 1000};
    for (unsigned i = 0; i < sizeof(bad_colors) / sizeof(bad_colors[0]); ++i) {
        std::memset(&fx, 0x5A, sizeof(fx));
        check(vxpe_posterize_init(&fx, bad_colors[i], 128) == 0,
              "a colors outside 1..255 is refused");
        int nonzero = 0;
        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&fx);
        for (unsigned b = 0; b < sizeof(fx); ++b) {
            nonzero += bytes[b] != 0;
        }
        check(nonzero == 0, "and the refused struct comes back zeroed, i.e. inert");
    }
    const int bad_dither[] = {-1, 257, 512};
    for (unsigned i = 0; i < sizeof(bad_dither) / sizeof(bad_dither[0]); ++i) {
        std::memset(&fx, 0x5A, sizeof(fx));
        check(vxpe_posterize_init(&fx, 4, bad_dither[i]) == 0,
              "a dither outside 0..256 is refused");
    }
    std::memset(&fx, 0x5A, sizeof(fx));
    check(vxpe_posterize_init(nullptr, 4, 128) == 0, "and a missing struct is refused");
    std::memset(&fx, 0x5A, sizeof(fx));

    /* 256 is the shader's own maximum, and it is the value that forced dither_q8 to
     * be 16 bits: stored in a byte it wraps to 0 and turns a dithered posterise
     * into a plain one with nothing to show that anything went wrong. */
    check(vxpe_posterize_init(&fx, 4, 256) == 1,
          "the maximum offset itself is accepted");
    check(fx.dither_q8 == 256, "and is stored without wrapping to 0");
    check(vxpe_posterize_init(&fx, 1, 0) == 1, "the minimum level count is accepted");
    check(vxpe_posterize_init(&fx, 255, 255) == 1, "and the coarsest uniform too");
    check(vxpe_posterize_init(&fx, 2, 0) == 1 && vxpe_posterize_init(&fx, 2, 64) == 1,
          "and the settings the grid-law sweep relies on are all valid");
}

} /* namespace */

int main() {
    test_sizes();
    test_luma();
    test_gradient_index();
    test_posterize_golden_luts();
    test_posterize_colour_pass();
    test_posterize_grid_laws();
    test_posterize_rect();
    test_gradient_map_rect();
    test_gradient_map_palette();
    test_pal_gradient_map();
    test_pal_gradient_map_reference();
    test_pal_gradient_map_ramp_is_destination();
    test_pal_gradient_map_transparent();
    test_pal_gradient_map_rect();
    test_pal_gradient_map_ramp_order();
    test_pal_gradient_map_bad_args();
    test_ramp_from_keys();
    test_bad_arguments();
    if (g_failures == 0) {
        std::printf("PASS_ALL vxpe_tonemap2d_regression\n");
        return 0;
    }
    std::printf("FAILURES %d\n", g_failures);
    return 1;
}
