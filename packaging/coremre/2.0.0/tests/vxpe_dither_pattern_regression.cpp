/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * Regression gate for VxpDitherPattern - Pixelorama's dither matrices as byte
 * thresholds.
 *
 * Evidence: reports/pixelorama-survey/survey.json (upstream commit 4d1c3289).
 * src/Classes/ShaderLoader.gd:16-21 registers assets/dither-matrices/
 * bayer{2,4,8,16}.png, and src/Classes/ShaderLoader.gd:35-43 with
 * src/Main.gd:205-208 append whatever an artist drops in user://dither_matrices,
 * so the library has to take an authored table, not only the four built-ins. The
 * two rules this file guards come from src/Shaders/Effects/
 * Gradient.gdshaderinc:78-87 - the cell is sampled at screen coordinates modulo
 * the matrix (the texture is `filter_nearest, repeat_enable`, so tiling is a
 * mask) and the test is `modified_uv < threshold ? 0.0 : 1.0`, which puts a
 * tie on the upper level.
 *
 * The byte tables below are transcribed from survey.json -> facts.bayer_assets,
 * which decodes each PNG. Comparing against a literal rather than against the
 * asset at run time is deliberate: a core test must not need the upstream clone
 * to run, and a typo in either copy shows up as a disagreement here.
 */
#include "graphics/VxpDitherPattern.h"

#include "graphics/VxpBlend2D.h"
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
    /* Flushed immediately: a mutation that walks off the buffer kills the process
     * with an access violation, and stdout is block-buffered when it is a pipe,
     * so without this the harness sees a non-zero exit and no explanation. */
    std::fflush(stdout);
}

constexpr int W = 24;
constexpr int H = 24;
constexpr int GUARD = 1024;
constexpr uint16_t SENTINEL = 0xA5A5u;

uint16_t guarded[GUARD + W * H + GUARD];
uint16_t* const gfb = guarded + GUARD;

/* bayer2.png / bayer4.png / bayer8.png / bayer16.png as decoded by the survey
 * harness, sha256 437e8596, 29505e17, 1ce86566 and a68ffa4e. */
const uint8_t kAsset2[4] = {
      0, 128,
    192,  64};
const uint8_t kAsset4[16] = {
      0, 128,  32, 160,
    192,  64, 224,  96,
     48, 176,  16, 144,
    240, 112, 208,  80};
const uint8_t kAsset8[64] = {
      0, 128,  32, 160,   8, 136,  40, 168,
    192,  64, 224,  96, 200,  72, 232, 104,
     48, 176,  16, 144,  56, 184,  24, 152,
    240, 112, 208,  80, 248, 120, 216,  88,
     12, 140,  44, 172,   4, 132,  36, 164,
    204,  76, 236, 108, 196,  68, 228, 100,
     60, 188,  28, 156,  52, 180,  20, 148,
    252, 124, 220,  92, 244, 116, 212,  84};
const uint8_t kAsset16[256] = {
      0, 128,  32, 160,   8, 136,  40, 168,   2, 130,  34, 162,  10, 138,  42, 170,
    192,  64, 224,  96, 200,  72, 232, 104, 194,  66, 226,  98, 202,  74, 234, 106,
     48, 176,  16, 144,  56, 184,  24, 152,  50, 178,  18, 146,  58, 186,  26, 154,
    240, 112, 208,  80, 248, 120, 216,  88, 242, 114, 210,  82, 250, 122, 218,  90,
     12, 140,  44, 172,   4, 132,  36, 164,  14, 142,  46, 174,   6, 134,  38, 166,
    204,  76, 236, 108, 196,  68, 228, 100, 206,  78, 238, 110, 198,  70, 230, 102,
     60, 188,  28, 156,  52, 180,  20, 148,  62, 190,  30, 158,  54, 182,  22, 150,
    252, 124, 220,  92, 244, 116, 212,  84, 254, 126, 222,  94, 246, 118, 214,  86,
      3, 131,  35, 163,  11, 139,  43, 171,   1, 129,  33, 161,   9, 137,  41, 169,
    195,  67, 227,  99, 203,  75, 235, 107, 193,  65, 225,  97, 201,  73, 233, 105,
     51, 179,  19, 147,  59, 187,  27, 155,  49, 177,  17, 145,  57, 185,  25, 153,
    243, 115, 211,  83, 251, 123, 219,  91, 241, 113, 209,  81, 249, 121, 217,  89,
     15, 143,  47, 175,   7, 135,  39, 167,  13, 141,  45, 173,   5, 133,  37, 165,
    207,  79, 239, 111, 199,  71, 231, 103, 205,  77, 237, 109, 197,  69, 229, 101,
     63, 191,  31, 159,  55, 183,  23, 151,  61, 189,  29, 157,  53, 181,  21, 149,
    255, 127, 223,  95, 247, 119, 215,  87, 253, 125, 221,  93, 245, 117, 213,  85};

const VxpeDitherPattern* const kBuiltins[4] = {
    &vxpe_dither_pattern_bayer2,
    &vxpe_dither_pattern_bayer4,
    &vxpe_dither_pattern_bayer8,
    &vxpe_dither_pattern_bayer16};
const uint8_t* const kAsset[4] = {kAsset2, kAsset4, kAsset8, kAsset16};
const int kSizes[4] = {2, 4, 8, 16};
const int kShifts[4] = {6, 4, 2, 0};

void reset_guarded(uint16_t base) {
    for (int i = 0; i < GUARD + W * H + GUARD; ++i) {
        guarded[i] = base;
    }
}

int guard_dirty() {
    for (int i = 0; i < GUARD; ++i) {
        if (guarded[i] != SENTINEL || guarded[GUARD + W * H + i] != SENTINEL) return 1;
    }
    return 0;
}

int painted_in_guarded(uint16_t ink) {
    int n = 0;
    for (int i = 0; i < W * H; ++i) {
        if (gfb[i] == ink) ++n;
    }
    return n;
}

/* Owned cells inside one whole tile of the pattern. */
int owned_in_tile(const VxpeDitherPattern* p, uint8_t value) {
    int n = 0;
    for (int y = 0; y < p->size; ++y) {
        for (int x = 0; x < p->size; ++x) {
            if (vxpe_dither_pattern_owned(p, x, y, value)) ++n;
        }
    }
    return n;
}

void test_tables() {
    const int cell_counts[4] = {4, 16, 64, 256};
    for (int i = 0; i < 4; ++i) {
        const VxpeDitherPattern* p = kBuiltins[i];
        char label[96];
        std::snprintf(label, sizeof(label),
                      "the built-in %d x %d table is the asset's bytes, cell for cell",
                      kSizes[i], kSizes[i]);
        check(std::memcmp(p->cells, kAsset[i], cell_counts[i]) == 0, label);

        std::snprintf(label, sizeof(label), "built-in %d reports size %d", i, kSizes[i]);
        check(p->size == static_cast<uint8_t>(kSizes[i]), label);
        std::snprintf(label, sizeof(label), "built-in %d reports mask %d", i, kSizes[i] - 1);
        check(p->mask == static_cast<uint8_t>(kSizes[i] - 1), label);
        std::snprintf(label, sizeof(label), "built-in %d reports level shift %d", i, kShifts[i]);
        check(p->level_shift == static_cast<uint8_t>(kShifts[i]), label);
        check(vxpe_dither_pattern_ok(p), "every built-in is usable");
    }

    /* The editor's own labels ride along, so a contact-sheet legend cannot drift
     * from the matrix it drew. */
    check(std::strcmp(vxpe_dither_pattern_bayer2.name, "Bayer 2x2") == 0,
          "the smallest matrix carries the editor's name");
    check(std::strcmp(vxpe_dither_pattern_bayer4.name, "Bayer 4x4") == 0,
          "so does the 4x4");
    check(std::strcmp(vxpe_dither_pattern_bayer8.name, "Bayer 8x8") == 0,
          "and the 8x8");
    check(std::strcmp(vxpe_dither_pattern_bayer16.name, "Bayer 16x16") == 0,
          "and the 16x16");

    /* The relationship the header promises: the new byte tables are the core's
     * historic level tables scaled by 256 / N^2, cell for cell. That is what makes
     * the library and the blitter two views of one lattice rather than two
     * lattices. */
    for (int i = 0; i < 16; ++i) {
        check(vxpe_dither_bayer4[i] == static_cast<uint8_t>(vxpe_bayer4[i] << 4),
              "the byte 4x4 is vxpe_bayer4 scaled by exactly 16");
    }
    for (int i = 0; i < 64; ++i) {
        check(vxpe_dither_bayer8[i] == static_cast<uint8_t>(vxpe_bayer8[i] << 2),
              "the byte 8x8 is vxpe_bayer8 scaled by exactly 4");
    }
    /* 2x2 has no historic level table, but it is the same family: 0, 64, 128, 192
     * in rank order, so its four thresholds are the ranks times 64. */
    check(kAsset2[0] == 0 && kAsset2[3] == 64 && kAsset2[1] == 128 && kAsset2[2] == 192,
          "the 2x2 thresholds are the ranks 0..3 times 64");
    /* The 16x16 asset is the one matrix whose step is 1, so its byte threshold and
     * its rank are the same number and level() is the identity. It is still a
     * permutation, not a sorted ramp - cell 1 is 128, not 1. */
    check(vxpe_dither_bayer16[0] == 0 && vxpe_dither_bayer16[1] == 128,
          "the 16x16 stays in Bayer order while its thresholds run 0..255");
    bool identity = true;
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            if (vxpe_dither_pattern_level(&vxpe_dither_pattern_bayer16, x, y)
                != vxpe_dither_pattern_cell(&vxpe_dither_pattern_bayer16, x, y)) {
                identity = false;
            }
        }
    }
    check(identity, "for the 16x16 the level and the byte are the same number");

    /* Every built-in is an exact ordered family: each of its N^2 levels appears
     * once. A repeated cell would flatten part of a ramp and read as a band. */
    bool seen[256];
    for (int i = 0; i < 4; ++i) {
        const VxpeDitherPattern* p = kBuiltins[i];
        const int n = p->size * p->size;
        std::memset(seen, 0, sizeof(seen));
        bool permutation = true;
        for (int c = 0; c < n; ++c) {
            const int level = p->cells[c] >> p->level_shift;
            if (level >= n || seen[level]) {
                permutation = false;
            } else {
                seen[level] = true;
            }
        }
        char label[96];
        std::snprintf(label, sizeof(label), "%s holds each of its %d levels exactly once",
                      p->name, n);
        check(permutation, label);
    }
}

void test_validity() {
    uint8_t scratch[256];
    std::memset(scratch, 3, sizeof(scratch));

    const uint8_t probed[10] = {1, 2, 3, 4, 5, 8, 16, 32, 64, 0};
    for (int i = 0; i < 10; ++i) {
        VxpeDitherPattern p;
        std::memset(&p, 0, sizeof(p));
        const int rc = vxpe_dither_pattern_init(&p, scratch, probed[i], "probe");
        const bool allowed = probed[i] == 2 || probed[i] == 4 || probed[i] == 8
                             || probed[i] == 16;
        char label[96];
        std::snprintf(label, sizeof(label),
                      "init() says yes to size %u only when it is 2, 4, 8 or 16", probed[i]);
        check((rc == 1) == allowed, label);
        std::snprintf(label, sizeof(label),
                      "a size-%u result is usable exactly when init() accepted it",
                      probed[i]);
        check((vxpe_dither_pattern_ok(&p) != 0) == allowed, label);
    }

    VxpeDitherPattern p;
    std::memset(&p, 0xAA, sizeof(p));
    check(vxpe_dither_pattern_init(&p, nullptr, 4, "null") == 0,
          "a table-less pattern is refused");
    check(p.cells == nullptr && p.size == 0,
          "and the rejected struct is cleared rather than left half-filled");
    check(vxpe_dither_pattern_init(nullptr, scratch, 4, "no") == 0,
          "a null output pointer is survived");

    /* A hand-filled struct is trusted only as far as it is self-consistent: the
     * tiling indexes (y & mask) * size, so a mask wider than the size would read
     * past the caller's own table. */
    uint8_t big[1024];
    std::memset(big, 7, sizeof(big));
    VxpeDitherPattern lying;
    lying.cells = big;
    lying.size = 4;
    lying.mask = 31;
    lying.level_shift = 4;
    lying.name = "over-wide mask";
    check(!vxpe_dither_pattern_ok(&lying), "a mask wider than the size is rejected");
    lying.mask = 3;
    lying.level_shift = 0;
    check(!vxpe_dither_pattern_ok(&lying),
          "a level shift that contradicts the size is rejected too");
    lying.level_shift = 4;
    lying.size = 32;
    lying.mask = 31;
    lying.level_shift = 0;
    check(!vxpe_dither_pattern_ok(&lying),
          "and a 32-cell matrix is rejected even when self-consistent - a byte "
          "threshold grid tops out at 16");

    lying.size = 4;
    lying.mask = 3;
    lying.level_shift = 4;
    check(vxpe_dither_pattern_ok(&lying), "a consistent authored pattern is accepted");
    check(vxpe_dither_pattern_cell(&lying, 0, 0) == 7, "and samples the caller's own bytes");
    check(vxpe_dither_pattern_level(&lying, 0, 0) == 0,
          "its level is the byte shifted back down");

    /* NULL and a broken struct both degrade to the built-in 4x4 - the phase the
     * rest of the frame is already on. Screen (5, 6) is tile row 6 & 3 = 2, tile
     * column 5 & 3 = 1, i.e. cell 9 of the table: 176, level 11. */
    check(vxpe_dither_pattern_cell(nullptr, 5, 6) == 176,
          "a null pattern samples the built-in 4x4 at the hand-derived cell");
    check(vxpe_dither_pattern_level(nullptr, 5, 6) == 11,
          "and its level is the historic 0..15 table");
    check(vxpe_dither_pattern_cell(nullptr, 5, 6) == vxpe_dither_bayer4[9],
          "which is the same byte the blitter would read");
    lying.mask = 31;
    check(vxpe_dither_pattern_cell(&lying, 5, 6) == 176,
          "a broken pattern falls back instead of running off the end of its table");
    lying.mask = 3;
    check(vxpe_dither_pattern_cell(&lying, -1, -1) == 7,
          "a valid authored pattern still reads its own table at negative coordinates");
}

void test_phase() {
    for (int i = 0; i < 4; ++i) {
        const VxpeDitherPattern* p = kBuiltins[i];
        const int n = p->size;
        bool stable = true;
        for (int y = -n; y <= 3 * n; ++y) {
            for (int x = -n; x <= 3 * n; ++x) {
                if (vxpe_dither_pattern_cell(p, x, y)
                    != vxpe_dither_pattern_cell(p, x + 4 * n, y - 3 * n)) {
                    stable = false;
                }
            }
        }
        char label[96];
        std::snprintf(label, sizeof(label), "%s tiles with period N on both axes", p->name);
        check(stable, label);

        /* -x maps to N-x, which is the two's-complement mask. A % based
         * implementation would return -N+x and index out of the table. */
        bool negatives = true;
        for (int y = 1; y <= n; ++y) {
            for (int x = 1; x <= n; ++x) {
                if (vxpe_dither_pattern_cell(p, -x, -y)
                    != vxpe_dither_pattern_cell(p, n - x, n - y)) {
                    negatives = false;
                }
            }
        }
        std::snprintf(label, sizeof(label), "%s maps a negative coordinate onto the same cell",
                      p->name);
        check(negatives, label);
    }

    /* One lattice, two APIs: the library's 4x4 level and the blitter's own table
     * pick the same screen cell, which is the whole reason a dithered sprite over
     * a dithered gradient stays a gradient. */
    bool lattice = true;
    for (int y = -4; y < 8; ++y) {
        for (int x = -4; x < 8; ++x) {
            if (vxpe_dither_pattern_level(&vxpe_dither_pattern_bayer4, x, y)
                != vxpe_bayer4[(y & 3) * 4 + (x & 3)]) {
                lattice = false;
            }
        }
    }
    check(lattice, "the 4x4 pattern and the blitter agree on every screen cell");

    /* Posterize builds its two-phase split from the axis parities
     * (src/Shaders/Effects/Posterize.gdshaderinc:17-19); the 2x2 matrix encodes
     * the same four corners, so the gradient tool and the colour-reduction tool
     * put their pixels in the same places. */
    check(vxpe_dither_pattern_cell(&vxpe_dither_pattern_bayer2, 0, 0) == 0,
          "the 2x2 matrix starts at the checkerboard's c = 0 corner");
    check(vxpe_dither_pattern_cell(&vxpe_dither_pattern_bayer2, 1, 0) == 128,
          "and alternates along x");
    check(vxpe_dither_pattern_cell(&vxpe_dither_pattern_bayer2, 0, 1) == 192,
          "and along y, at the other threshold");
    check(vxpe_dither_pattern_cell(&vxpe_dither_pattern_bayer2, 1, 1) == 64,
          "closing the quad");
}

void test_ownership() {
    for (int i = 0; i < 4; ++i) {
        const VxpeDitherPattern* p = kBuiltins[i];
        char label[96];

        bool empty = true, full = true;
        for (int y = 0; y < p->size; ++y) {
            for (int x = 0; x < p->size; ++x) {
                if (vxpe_dither_pattern_owned(p, x, y, 0)) empty = false;
                if (!vxpe_dither_pattern_owned(p, x, y, 255)) full = false;
            }
        }
        std::snprintf(label, sizeof(label), "%s paints nothing at coverage 0", p->name);
        check(empty, label);
        std::snprintf(label, sizeof(label), "%s paints every cell at coverage 255", p->name);
        check(full, label);

        /* The tie belongs to the upper level, one below it does not: exactly
         * `modified_uv < threshold ? 0.0 : 1.0`. The 0-threshold cell is the
         * documented exception - coverage 0 already owns nothing. */
        bool ties = true;
        for (int y = 0; y < p->size; ++y) {
            for (int x = 0; x < p->size; ++x) {
                const uint8_t t = vxpe_dither_pattern_cell(p, x, y);
                if (t == 0) continue;
                if (!vxpe_dither_pattern_owned(p, x, y, t)) ties = false;
                if (t > 1 && vxpe_dither_pattern_owned(p, x, y, static_cast<uint8_t>(t - 1))) {
                    ties = false;
                }
            }
        }
        std::snprintf(label, sizeof(label), "%s owns at its threshold and not one below",
                      p->name);
        check(ties, label);

        /* Monotonic, and linear across an exact ordered family: a tile owns
         * floor(v * N^2 / 256) + 1 cells for every v in 1..255. This is the only
         * reason ordered dithering reads as a ramp instead of as noise, and it is
         * the property that breaks if a cell is duplicated or a threshold scaled
         * wrongly. */
        const int n2 = p->size * p->size;
        bool linear = true;
        int previous = 0;
        for (int v = 1; v <= 255; ++v) {
            const int owned = owned_in_tile(p, static_cast<uint8_t>(v));
            if (owned < previous) linear = false;
            if (owned != (v * n2) / 256 + 1) linear = false;
            previous = owned;
        }
        std::snprintf(label, sizeof(label),
                      "%s owns floor(v*N^2/256)+1 cells - the linear ramp of an exact "
                      "ordered family", p->name);
        check(linear, label);
    }
}

void test_fill() {
    uint16_t fb[W * H];
    const uint16_t base = 0x1234u;
    const uint16_t ink = 0xF800u;

    for (int i = 0; i < W * H; ++i) fb[i] = base;
    for (int i = 0; i < 4; ++i) {
        vxpe2d_fill_rect_dithered(fb, W, H, 0, 0, W, H, ink, 0, kBuiltins[i]);
    }
    bool untouched = true;
    for (int i = 0; i < W * H; ++i) {
        if (fb[i] != base) untouched = false;
    }
    check(untouched, "coverage 0 fills nothing with any pattern");

    for (int i = 0; i < W * H; ++i) fb[i] = base;
    for (int i = 0; i < 4; ++i) {
        vxpe2d_fill_rect_dithered(fb, W, H, 1, 2, W - 2, H - 3, ink, 255, kBuiltins[i]);
    }
    int painted = 0;
    for (int i = 0; i < W * H; ++i) {
        if (fb[i] != base) ++painted;
    }
    check(painted == (W - 2) * (H - 3),
          "coverage 255 fills the whole rectangle - no 1/N^2 hole survives a "
          "fully opaque draw");

    /* Coverage 96 on a 24 x 24 screen: 36 whole 4x4 tiles, and the 4x4 owns 7 of
     * its 16 cells at that value (0, 16, 32, 48, 64, 80, 96). */
    for (int i = 0; i < W * H; ++i) fb[i] = base;
    vxpe2d_fill_rect_dithered(fb, W, H, 0, 0, W, H, ink, 96, &vxpe_dither_pattern_bayer4);
    int owned4 = 0;
    for (int i = 0; i < W * H; ++i) {
        if (fb[i] == ink) ++owned4;
    }
    check(owned4 == 36 * 7, "a 4x4 fill at coverage 96 paints 7 cells in every tile");

    /* The same value on the 16x16 matrix spreads one cell further per rank step:
     * 97 of 256 over exactly one tile. */
    for (int i = 0; i < W * H; ++i) fb[i] = base;
    vxpe2d_fill_rect_dithered(fb, W, H, 0, 0, 16, 16, ink, 96, &vxpe_dither_pattern_bayer16);
    int owned16 = 0;
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            if (fb[y * W + x] == ink) ++owned16;
        }
    }
    check(owned16 == 97, "the 16x16 owns 97 of 256 cells at the same coverage");

    /* Per-pixel identity over a partly off-screen rectangle: what lands on the
     * framebuffer is what the pattern says about that screen cell, so clipping
     * does not re-phase the lattice. This case draws on the guarded plate rather
     * than a bare array on purpose: with the left/top clamp removed the writes go
     * to negative indices, and on a stack buffer that is a crash - the harness
     * would see a non-zero exit with no assertion attached to it, which is not
     * evidence. On the plate the same write lands in sentinel territory and both
     * the identity and the band can report it. */
    int mismatches = 0;
    reset_guarded(SENTINEL);
    vxpe2d_fill_rect_dithered(gfb, W, H, -2, -3, 10, 11, ink, 96,
                              &vxpe_dither_pattern_bayer4);
    for (int dy = 0; dy < 8; ++dy) {
        for (int dx = 0; dx < 8; ++dx) {
            const bool want = vxpe_dither_pattern_owned(&vxpe_dither_pattern_bayer4,
                                                         dx, dy, 96);
            const bool got = gfb[dy * W + dx] == ink;
            if (got != want) ++mismatches;
        }
    }
    check(mismatches == 0, "a clipped fill keeps the screen phase it was clipped at");
    check(!guard_dirty(), "and its left/top clip holds: nothing wrote before the window");
    int corner = 0;
    for (int i = 0; i < W * H; ++i) {
        if (gfb[i] == ink) ++corner;
    }
    check(corner > 0 && corner < 64, "the clipped fill paints part of its window, not all");

    /* Degenerate arguments are survived rather than dereferenced. */
    vxpe2d_fill_rect_dithered(nullptr, W, H, 0, 0, 4, 4, ink, 128, &vxpe_dither_pattern_bayer4);
    vxpe2d_fill_rect_dithered(fb, 0, H, 0, 0, 4, 4, ink, 128, nullptr);
    vxpe2d_fill_rect_dithered(fb, W, H, 0, 0, 0, 4, ink, 128, nullptr);
    vxpe2d_fill_rect_dithered(fb, W, H, 0, 0, 4, 0, ink, 128, nullptr);
    vxpe2d_fill_rect_dithered(fb, W, H, W, H, 4, 4, ink, 128, nullptr);
    vxpe2d_fill_rect_dithered(fb, W, H, 0, 0, 4, 4, ink, 128, nullptr);
    check(true, "degenerate fill arguments are survived");

    /* Guard band: the window is a small plate on a larger sentinel-filled
     * surface, so writing past an edge becomes a fact that can be read back. */
    reset_guarded(SENTINEL);
    vxpe2d_fill_rect_dithered(gfb, W, H, -5, -7, W + 11, H + 13, ink, 200,
                              &vxpe_dither_pattern_bayer8);
    check(!guard_dirty(), "a fill that overruns the window stops at its edge");
    check(painted_in_guarded(ink) > 0, "and still paints inside it");

    reset_guarded(SENTINEL);
    vxpe2d_fill_rect_dithered(gfb, W, H, W + 4, H + 6, 12, 12, ink, 255,
                              &vxpe_dither_pattern_bayer16);
    check(!guard_dirty() && painted_in_guarded(ink) == 0,
          "a fully off-screen fill touches nothing at all");

    reset_guarded(SENTINEL);
    for (int i = 0; i < 4; ++i) {
        vxpe2d_fill_rect_dithered(gfb, W, H, 4, 4, W, H, ink, 96, kBuiltins[i]);
    }
    check(!guard_dirty(), "every built-in respects the clip");
}

void test_blend_hook() {
    /* vxpe2d_blend_rect_pattern: NULL keeps the historic `coverage > level * 17`
     * test, a pattern switches the layer to the editor's byte thresholds and its
     * `value >= threshold` step. Coverage 17 is where the two rules disagree by
     * exactly one rank: the legacy rule owns only the 0-threshold cell, the editor
     * rule owns the 16-threshold cell too. */
    uint16_t fb[W * H];
    uint16_t layer[W * H];
    const uint16_t base = 0x001Fu;
    const uint16_t ink = 0xF800u;
    for (int i = 0; i < W * H; ++i) layer[i] = ink;

    VxpeBlendOp op;
    std::memset(&op, 0, sizeof(op));
    op.mode = VXPE_BLEND_COPY;
    op.coverage = 17;
    op.dither = 1;

    for (int i = 0; i < W * H; ++i) fb[i] = base;
    vxpe2d_blend_rect_pattern(fb, W, H, layer, W, H, 0, 0, 0, &op, nullptr);
    int legacy_owned = 0;
    for (int i = 0; i < W * H; ++i) {
        if (fb[i] == ink) ++legacy_owned;
    }
    check(legacy_owned == 36,
          "the legacy blend dither owns one cell per tile at coverage 17");

    for (int i = 0; i < W * H; ++i) fb[i] = base;
    vxpe2d_blend_rect_pattern(fb, W, H, layer, W, H, 0, 0, 0, &op,
                              &vxpe_dither_pattern_bayer4);
    int editor_owned = 0;
    for (int i = 0; i < W * H; ++i) {
        if (fb[i] == ink) ++editor_owned;
    }
    check(editor_owned == 72,
          "the same layer with the 4x4 pattern owns the 16-threshold cell too");

    /* The patterned form and the plain form are the same function when no matrix
     * is named - otherwise adding the entry point would have changed the old one.
     * Both buffers are drawn from the same base and the owned count is re-counted
     * on the plain one, because two untouched buffers are equal for the wrong
     * reason. */
    uint16_t plain[W * H];
    for (int i = 0; i < W * H; ++i) {
        fb[i] = base;
        plain[i] = base;
    }
    vxpe2d_blend_rect_pattern(fb, W, H, layer, W, H, 0, 0, 0, &op, nullptr);
    vxpe2d_blend_rect(plain, W, H, layer, W, H, 0, 0, 0, &op);
    int plain_owned = 0;
    int diffs = 0;
    for (int i = 0; i < W * H; ++i) {
        if (plain[i] == ink) ++plain_owned;
        if (plain[i] != fb[i]) ++diffs;
    }
    check(plain_owned == legacy_owned, "the plain blend still owns 36 cells at coverage 17");
    check(diffs == 0, "naming no pattern reproduces vxpe2d_blend_rect exactly");

    /* The pattern is only consulted when the layer is dithered at all. */
    op.coverage = 96;
    op.dither = 0;
    for (int i = 0; i < W * H; ++i) fb[i] = base;
    vxpe2d_blend_rect_pattern(fb, W, H, layer, W, H, 0, 0, 0, &op,
                              &vxpe_dither_pattern_bayer16);
    int blended = 0, pure_ink = 0;
    for (int i = 0; i < W * H; ++i) {
        if (fb[i] != base) ++blended;
        if (fb[i] == ink) ++pure_ink;
    }
    check(blended == W * H, "an undithered layer covers the whole target");
    check(pure_ink == 0, "and blends rather than picks cells - the pattern is inert");

    /* An unusable pattern must not move the layer: a struct that contradicts
     * itself is treated as no struct at all. */
    VxpeDitherPattern broken;
    broken.cells = vxpe_dither_bayer4;
    broken.size = 4;
    broken.mask = 31;
    broken.level_shift = 4;
    broken.name = "broken";
    op.coverage = 17;
    op.dither = 1;
    for (int i = 0; i < W * H; ++i) fb[i] = base;
    vxpe2d_blend_rect_pattern(fb, W, H, layer, W, H, 0, 0, 0, &op, &broken);
    int broken_owned = 0;
    for (int i = 0; i < W * H; ++i) {
        if (fb[i] == ink) ++broken_owned;
    }
    check(broken_owned == legacy_owned, "a broken pattern falls back to the legacy rule");

    /* The indexed entry point takes the same matrix, so a re-skinned layer
     * dithers identically: 9 whole 8x8 tiles in 24x24, 25 of 64 cells owned
     * at coverage 96. */
    uint8_t index[W * H];
    std::memset(index, 1, sizeof(index));
    VxpePalette2D pal;
    std::memset(&pal, 0, sizeof(pal));
    pal.count = 2;
    pal.color[0] = base;
    pal.color[1] = ink;
    op.coverage = 96;
    for (int i = 0; i < W * H; ++i) fb[i] = base;
    vxpe2d_blend_rect_pal_pattern(fb, W, H, index, W, H, 0, &pal, 0xFF, 0, 0, &op,
                                  &vxpe_dither_pattern_bayer8);
    int pal_owned = 0;
    for (int i = 0; i < W * H; ++i) {
        if (fb[i] == ink) ++pal_owned;
    }
    check(pal_owned == 9 * 25, "an indexed layer honours the pattern too");
    check(owned_in_tile(&vxpe_dither_pattern_bayer8, 96) == 25,
          "and the 8x8 really does own 25 of its cells at that coverage");

    /* The legacy rule at this coverage owns 6 of 16 cells on the 4x4 lattice, so
     * 216 pixels - a different number from the 8x8 pattern's 225. The plain form
     * must reproduce the legacy count, and must not reproduce the patterned one,
     * or the two paths would be equal because neither drew anything. */
    uint16_t plain_pal[W * H];
    for (int i = 0; i < W * H; ++i) {
        fb[i] = base;
        plain_pal[i] = base;
    }
    vxpe2d_blend_rect_pal_pattern(fb, W, H, index, W, H, 0, &pal, 0xFF, 0, 0, &op, nullptr);
    vxpe2d_blend_rect_pal(plain_pal, W, H, index, W, H, 0, &pal, 0xFF, 0, 0, &op);
    int plain_pal_owned = 0;
    diffs = 0;
    for (int i = 0; i < W * H; ++i) {
        if (plain_pal[i] == ink) ++plain_pal_owned;
        if (plain_pal[i] != fb[i]) ++diffs;
    }
    check(plain_pal_owned == 216, "the plain indexed form owns 6 of 16 cells per 4x4 tile");
    check(plain_pal_owned != pal_owned, "and that is not what the 8x8 pattern did");
    check(diffs == 0, "and the plain indexed form is unchanged by the new argument");
}

} /* namespace */

int main() {
    test_tables();
    test_validity();
    test_phase();
    test_ownership();
    test_fill();
    test_blend_hook();
    if (g_failures == 0) {
        std::printf("PASS_ALL vxpe_dither_pattern_regression\n");
        return 0;
    }
    std::printf("FAILURES %d\n", g_failures);
    return 1;
}
