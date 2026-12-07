/*
 * C99 gate for VxpDitherPattern and the two patterned blend entry points.
 *
 * Compiled as C99, not C++: a game written against the default C template
 * includes graphics/VxpDitherPattern.h and graphics/VxpBlend2D.h directly and
 * fills a VxpeDitherPattern by hand on the stack. make_pattern() names every
 * field in declaration order, so a struct that only works because of a C++
 * in-class initialiser, or a header that stops parsing as C, fails here instead
 * of in someone's release build.
 *
 * The byte tables are a second, independent transcription of the four decoded
 * assets recorded in reports/pixelorama-survey/survey.json -> facts.bayer_assets
 * (bayer2 437e8596, bayer4 29505e17, bayer8 1ce86566, bayer16 a68ffa4e). The
 * C++ regression compares the same assets; if the two transcriptions agree with
 * each other and the survey harness agrees with the PNGs, a typo anywhere in the
 * chain is caught by someone.
 *
 * The ownership counts are restated here from the shader rule
 * (src/Shaders/Effects/Gradient.gdshaderinc:78-87) rather than copied from the
 * C++ file, so the two gates can disagree.
 */
#include "graphics/VxpBlend2D.h"
#include "graphics/VxpDitherPattern.h"
#include "graphics/VxpPalette2D.h"
#include "graphics/VxpRender2D.h"

#include <stddef.h>
#include <string.h>

#define PW 24
#define PH 24
#define GUARD 1024
#define SENTINEL 0xA5A5u
#define INK 0xF800u
#define BASE 0x001Fu

static const uint8_t c_bayer2[4] = {
      0, 128,
    192,  64};
static const uint8_t c_bayer4[16] = {
      0, 128,  32, 160,
    192,  64, 224,  96,
     48, 176,  16, 144,
    240, 112, 208,  80};
static const uint8_t c_bayer8[64] = {
      0, 128,  32, 160,   8, 136,  40, 168,
    192,  64, 224,  96, 200,  72, 232, 104,
     48, 176,  16, 144,  56, 184,  24, 152,
    240, 112, 208,  80, 248, 120, 216,  88,
     12, 140,  44, 172,   4, 132,  36, 164,
    204,  76, 236, 108, 196,  68, 228, 100,
     60, 188,  28, 156,  52, 180,  20, 148,
    252, 124, 220,  92, 244, 116, 212,  84};
static const uint8_t c_bayer16[256] = {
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

/* Every field named, in declaration order. A missing or renamed one is a
 * compile error, which is the point: the struct is public C surface. */
static VxpeDitherPattern make_pattern(const uint8_t* cells, uint8_t size,
                                      uint8_t mask, uint8_t level_shift,
                                      const char* name) {
    VxpeDitherPattern p;
    p.cells = cells;
    p.size = size;
    p.mask = mask;
    p.level_shift = level_shift;
    p.name = name;
    return p;
}

static VxpeBlendOp make_op(uint8_t mode, uint8_t coverage, uint8_t dither,
                           uint8_t opaque, const uint8_t* mask) {
    VxpeBlendOp op;
    op.mode = mode;
    op.coverage = coverage;
    op.dither = dither;
    op.opaque = opaque;
    op.mask = mask;
    return op;
}

/* Contiguous guard band: the pattern APIs index with the pitch they are given,
 * so anything that escapes PW x PH lands in the sentinel padding rather than in
 * the caller's stack. */
static uint16_t guarded[GUARD + PW * PH + GUARD];
static uint16_t* const gfb = guarded + GUARD;

static void reset_guarded(uint16_t base) {
    int i;
    for (i = 0; i < GUARD + PW * PH + GUARD; ++i) {
        guarded[i] = base;
    }
}

static int guard_dirty(void) {
    int i;
    for (i = 0; i < GUARD; ++i) {
        if (guarded[i] != SENTINEL || guarded[GUARD + PW * PH + i] != SENTINEL) {
            return 1;
        }
    }
    return 0;
}

static int painted(uint16_t ink) {
    int n = 0, i;
    for (i = 0; i < PW * PH; ++i) {
        if (gfb[i] == ink) ++n;
    }
    return n;
}

/* Owned cells inside one whole tile of the pattern. */
static int owned_in_tile(const VxpeDitherPattern* p, uint8_t value) {
    int n = 0, x, y;
    for (y = 0; y < p->size; ++y) {
        for (x = 0; x < p->size; ++x) {
            if (vxpe_dither_pattern_owned(p, x, y, value)) ++n;
        }
    }
    return n;
}

int main(void) {
    const VxpeDitherPattern* builtin[4];
    const uint8_t* asset[4];
    int sizes[4];
    int shifts[4];
    int i, x, y, n;

    builtin[0] = &vxpe_dither_pattern_bayer2;
    builtin[1] = &vxpe_dither_pattern_bayer4;
    builtin[2] = &vxpe_dither_pattern_bayer8;
    builtin[3] = &vxpe_dither_pattern_bayer16;
    asset[0] = c_bayer2;
    asset[1] = c_bayer4;
    asset[2] = c_bayer8;
    asset[3] = c_bayer16;
    sizes[0] = 2;
    sizes[1] = 4;
    sizes[2] = 8;
    sizes[3] = 16;
    shifts[0] = 6;
    shifts[1] = 4;
    shifts[2] = 2;
    shifts[3] = 0;

    /* The tables, byte for byte, and the structs that describe them. */
    if (memcmp(vxpe_dither_bayer2, c_bayer2, 4) != 0) return 1;
    if (memcmp(vxpe_dither_bayer4, c_bayer4, 16) != 0) return 2;
    if (memcmp(vxpe_dither_bayer8, c_bayer8, 64) != 0) return 3;
    if (memcmp(vxpe_dither_bayer16, c_bayer16, 256) != 0) return 4;

    /* The transcription checks itself against the editor's law as well, not only
     * against the core: each cell is rank * (256 / N^2) for a distinct rank. C
     * silently zero-pads a short array initialiser, so a dropped row would
     * otherwise repeat threshold 0 twice and only fail once the core disagreed
     * with the survey harness too. */
    for (i = 0; i < 4; ++i) {
        int cells = sizes[i] * sizes[i];
        int step = 256 / cells;
        unsigned char seen[256];
        memset(seen, 0, sizeof(seen));
        for (n = 0; n < cells; ++n) {
            if (asset[i][n] % step != 0) return 70;
            if (asset[i][n] / step >= cells) return 71;
            if (seen[asset[i][n]]) return 72;
            seen[asset[i][n]] = 1;
        }
    }

    for (i = 0; i < 4; ++i) {
        if (builtin[i]->size != (uint8_t)sizes[i]) return 6;
        if (builtin[i]->mask != (uint8_t)(sizes[i] - 1)) return 7;
        if (builtin[i]->level_shift != (uint8_t)shifts[i]) return 8;
    }
    if (strcmp(vxpe_dither_pattern_bayer2.name, "Bayer 2x2") != 0) return 9;
    if (strcmp(vxpe_dither_pattern_bayer4.name, "Bayer 4x4") != 0) return 10;
    if (strcmp(vxpe_dither_pattern_bayer8.name, "Bayer 8x8") != 0) return 11;
    if (strcmp(vxpe_dither_pattern_bayer16.name, "Bayer 16x16") != 0) return 12;

    /* byte == level << level_shift, the identity that makes the two accessors one
     * table rather than two. */
    for (i = 0; i < 4; ++i) {
        const VxpeDitherPattern* p = builtin[i];
        for (y = 0; y < p->size; ++y) {
            for (x = 0; x < p->size; ++x) {
                uint8_t byte = vxpe_dither_pattern_cell(p, x, y);
                uint8_t level = vxpe_dither_pattern_level(p, x, y);
                if (byte != (uint8_t)(level << p->level_shift)) return 13;
                if (byte != p->cells[y * p->size + x]) return 14;
            }
        }
    }

    /* Tiling is a mask over screen coordinates, and negative coordinates land on
     * the same lattice as positive ones. */
    for (i = 0; i < 4; ++i) {
        const VxpeDitherPattern* p = builtin[i];
        for (y = -20; y < 20; ++y) {
            for (x = -20; x < 20; ++x) {
                if (vxpe_dither_pattern_cell(p, x, y)
                    != vxpe_dither_pattern_cell(p, x + p->size, y + p->size)) return 15;
                if (vxpe_dither_pattern_cell(p, x, y)
                    != vxpe_dither_pattern_cell(p, x - p->size, y)
                    || vxpe_dither_pattern_cell(p, x, y)
                           != vxpe_dither_pattern_cell(p, x, y - p->size)) return 16;
            }
        }
        if (vxpe_dither_pattern_cell(p, -1, -1)
            != vxpe_dither_pattern_cell(p, p->size - 1, p->size - 1)) return 17;
    }

    /* The editor's step: a tie takes the upper level, and the two byte corners
     * are pinned to nothing and everything. */
    for (i = 0; i < 4; ++i) {
        const VxpeDitherPattern* p = builtin[i];
        if (owned_in_tile(p, 255) != p->size * p->size) return 18;
        if (owned_in_tile(p, 0) != 0) return 19;
        if (vxpe_dither_pattern_cell(p, 0, 0) != 0) return 20;
        if (vxpe_dither_pattern_owned(p, 0, 0, 1) != 1) return 21;
        if (vxpe_dither_pattern_owned(p, 0, 0, 0) != 0) return 22;
        for (y = 0; y < p->size; ++y) {
            for (x = 0; x < p->size; ++x) {
                uint8_t t = vxpe_dither_pattern_cell(p, x, y);
                if (t == 0 || t == 255) continue;
                /* >=, not >: the cell itself is owned. */
                if (vxpe_dither_pattern_owned(p, x, y, t) != 1) return 23;
                if (vxpe_dither_pattern_owned(p, x, y, (uint8_t)(t - 1)) != 0) return 24;
            }
        }
    }
    /* Measured ownership at a mid coverage: 7 of 16 on the 4x4, 25 of 64 on the
     * 8x8, 97 of 256 on the 16x16 - v*N*N/256 + 1 for a value that is exactly a
     * threshold. */
    if (owned_in_tile(&vxpe_dither_pattern_bayer4, 96) != 7) return 25;
    if (owned_in_tile(&vxpe_dither_pattern_bayer8, 96) != 25) return 26;
    if (owned_in_tile(&vxpe_dither_pattern_bayer16, 96) != 97) return 27;

    /* An authored table is accepted, and behaves like any other pattern. */
    {
        VxpeDitherPattern mine;
        int accepted[4];
        int refused[6];
        int k;
        if (!vxpe_dither_pattern_init(&mine, c_bayer4, 4, "authored")) return 28;
        if (!vxpe_dither_pattern_ok(&mine)) return 29;
        if (mine.mask != 3 || mine.level_shift != 4) return 30;
        if (strcmp(mine.name, "authored") != 0) return 31;
        for (y = 0; y < 4; ++y) {
            for (x = 0; x < 4; ++x) {
                if (vxpe_dither_pattern_cell(&mine, x, y)
                    != vxpe_dither_pattern_cell(&vxpe_dither_pattern_bayer4, x, y)) return 32;
            }
        }
        /* A pattern must be accepted at every size the editor ships and refused
         * outside it: a 3x3 or 32x32 table cannot tile by masking. */
        accepted[0] = 2;
        accepted[1] = 4;
        accepted[2] = 8;
        accepted[3] = 16;
        refused[0] = 3;
        refused[1] = 5;
        refused[2] = 32;
        refused[3] = 64;
        refused[4] = 0;
        refused[5] = 1;
        for (k = 0; k < 4; ++k) {
            if (!vxpe_dither_pattern_init(&mine, c_bayer8, (uint8_t)accepted[k], "a")) {
                return 33;
            }
            if (!vxpe_dither_pattern_ok(&mine)) return 34;
        }
        for (k = 0; k < 6; ++k) {
            if (vxpe_dither_pattern_init(&mine, c_bayer8, (uint8_t)refused[k], "r")) {
                return 35;
            }
            if (vxpe_dither_pattern_ok(&mine)) return 36;
        }
        if (vxpe_dither_pattern_init(&mine, NULL, 4, "n")) return 37;
        if (mine.cells != NULL || mine.size != 0 || mine.name != NULL) return 38;
        if (vxpe_dither_pattern_init(NULL, c_bayer4, 4, "x")) return 39;
    }

    /* ok() is the self-consistency test a hand-filled struct has to pass, because
     * the tiling indexes (y & mask) * size and a lying mask reads past the table. */
    {
        VxpeDitherPattern wide = make_pattern(c_bayer4, 4, 31, 4, "wide mask");
        VxpeDitherPattern wrong_shift = make_pattern(c_bayer4, 4, 3, 2, "wrong shift");
        VxpeDitherPattern odd = make_pattern(c_bayer4, 3, 2, 4, "3x3");
        VxpeDitherPattern empty = make_pattern(NULL, 4, 3, 4, "no cells");
        if (vxpe_dither_pattern_ok(&wide)) return 41;
        if (vxpe_dither_pattern_ok(&wrong_shift)) return 42;
        if (vxpe_dither_pattern_ok(&odd)) return 43;
        if (vxpe_dither_pattern_ok(&empty)) return 44;
        if (vxpe_dither_pattern_ok(NULL)) return 45;
        if (!vxpe_dither_pattern_ok(&vxpe_dither_pattern_bayer16)) return 46;
        /* Every unusable struct degrades to the built-in 4x4 - the phase the rest
         * of the frame is already on - rather than to a third answer. Cell (5, 6)
         * on that lattice is row 6 & 3 = 2, column 5 & 3 = 1, i.e. table index 9:
         * byte 176, level 11. */
        if (vxpe_dither_pattern_cell(&wide, 5, 6) != 176) return 47;
        if (vxpe_dither_pattern_level(&wide, 5, 6) != 11) return 48;
        if (vxpe_dither_pattern_cell(NULL, 5, 6) != 176) return 49;
        if (vxpe_dither_pattern_owned(&wide, 5, 6, 176) != 1) return 50;
        if (vxpe_dither_pattern_owned(&wide, 5, 6, 175) != 0) return 51;
    }

    /* The dithered fill: clipped, screen-anchored, and never outside the band. */
    {
        uint16_t fb[PW * PH];
        uint16_t fb2[PW * PH];
        uint16_t layer[PW * PH];
        uint8_t index_plane[PW * PH];
        VxpePalette2D pal;
        VxpeBlendOp op;
        int diffs, owned_plain;

        reset_guarded(SENTINEL);
        vxpe2d_fill_rect_dithered(gfb, PW, PH, 0, 0, PW, PH, INK, 0,
                                  &vxpe_dither_pattern_bayer4);
        if (painted(INK) != 0 || guard_dirty()) return 52;

        reset_guarded(SENTINEL);
        vxpe2d_fill_rect_dithered(gfb, PW, PH, 2, 3, 11, 7, INK, 255,
                                  &vxpe_dither_pattern_bayer16);
        if (painted(INK) != 11 * 7 || guard_dirty()) return 53;

        reset_guarded(SENTINEL);
        vxpe2d_fill_rect_dithered(gfb, PW, PH, 0, 0, PW, PH, INK, 96,
                                  &vxpe_dither_pattern_bayer4);
        if (painted(INK) != 36 * 7 || guard_dirty()) return 54;

        /* Same coverage, same cell, per pixel - the fill must be owned() and not
         * an approximation of it. */
        reset_guarded(SENTINEL);
        vxpe2d_fill_rect_dithered(gfb, PW, PH, 0, 0, PW, PH, INK, 130,
                                  &vxpe_dither_pattern_bayer8);
        for (y = 0; y < PH; ++y) {
            for (x = 0; x < PW; ++x) {
                int want = vxpe_dither_pattern_owned(&vxpe_dither_pattern_bayer8, x, y, 130);
                int has = gfb[y * PW + x] == INK;
                if (want != has) return 55;
            }
        }
        if (guard_dirty()) return 56;

        /* A rectangle partly off-screen is clipped, not wrapped. */
        reset_guarded(SENTINEL);
        vxpe2d_fill_rect_dithered(gfb, PW, PH, -6, -6, 16, 16, INK, 255,
                                  &vxpe_dither_pattern_bayer2);
        if (painted(INK) != 10 * 10 || guard_dirty()) return 57;

        reset_guarded(SENTINEL);
        vxpe2d_fill_rect_dithered(gfb, PW, PH, PW - 3, PH - 4, 20, 20, INK, 255,
                                  &vxpe_dither_pattern_bayer2);
        if (painted(INK) != 3 * 4 || guard_dirty()) return 58;

        reset_guarded(SENTINEL);
        vxpe2d_fill_rect_dithered(gfb, PW, PH, 4, 4, 0, 12, INK, 255, NULL);
        vxpe2d_fill_rect_dithered(gfb, PW, PH, 4, 4, 12, -3, INK, 255, NULL);
        vxpe2d_fill_rect_dithered(gfb, PW, PH, 4, 4, 12, 12, INK, 255,
                                  &vxpe_dither_pattern_bayer4);
        if (painted(INK) != 144 || guard_dirty()) return 59;

        /* The patterned blend entry points, from C, with the op filled by hand.
         * Coverage 17 is where the editor's >= byte rule and the core's historic
         * > level*17 rule disagree by one rank: 36 cells against 72. */
        for (i = 0; i < PW * PH; ++i) layer[i] = INK;
        op = make_op(VXPE_BLEND_COPY, 17, 1, 0, NULL);
        for (i = 0; i < PW * PH; ++i) fb[i] = BASE;
        vxpe2d_blend_rect_pattern(fb, PW, PH, layer, PW, PH, 0, 0, 0, &op, NULL);
        n = 0;
        for (i = 0; i < PW * PH; ++i) if (fb[i] == INK) ++n;
        if (n != 36) return 60;
        for (i = 0; i < PW * PH; ++i) fb[i] = BASE;
        vxpe2d_blend_rect_pattern(fb, PW, PH, layer, PW, PH, 0, 0, 0, &op,
                                  &vxpe_dither_pattern_bayer4);
        n = 0;
        for (i = 0; i < PW * PH; ++i) if (fb[i] == INK) ++n;
        if (n != 72) return 61;

        /* NULL pattern is bit-identical to the shipped entry point, or adding the
         * argument would have moved an existing game's dither. */
        for (i = 0; i < PW * PH; ++i) fb[i] = BASE;
        vxpe2d_blend_rect(fb, PW, PH, layer, PW, PH, 0, 0, 0, &op);
        owned_plain = 0;
        for (i = 0; i < PW * PH; ++i) {
            if (fb[i] == INK) ++owned_plain;
        }
        if (owned_plain != 36) return 62;
        for (i = 0; i < PW * PH; ++i) fb2[i] = BASE;
        vxpe2d_blend_rect_pattern(fb2, PW, PH, layer, PW, PH, 0, 0, 0, &op, NULL);
        diffs = 0;
        for (i = 0; i < PW * PH; ++i) {
            if (fb2[i] != fb[i]) ++diffs;
        }
        if (diffs != 0) return 63;
        for (i = 0; i < PW * PH; ++i) fb2[i] = BASE;
        vxpe2d_blend_rect_pattern(fb2, PW, PH, layer, PW, PH, 0, 0, 0, &op,
                                  &vxpe_dither_pattern_bayer4);
        diffs = 0;
        for (i = 0; i < PW * PH; ++i) {
            if (fb2[i] != fb[i]) ++diffs;
        }
        if (diffs == 0) return 64; /* the two rules must disagree somewhere */

        /* Indexed, so a re-skinned layer dithers on the same lattice: 9 whole 8x8
         * tiles in 24x24, 25 of 64 cells at coverage 96. */
        memset(index_plane, 1, sizeof(index_plane));
        memset(&pal, 0, sizeof(pal));
        pal.count = 2;
        pal.color[0] = BASE;
        pal.color[1] = INK;
        op = make_op(VXPE_BLEND_COPY, 96, 1, 0, NULL);
        for (i = 0; i < PW * PH; ++i) fb[i] = BASE;
        vxpe2d_blend_rect_pal_pattern(fb, PW, PH, index_plane, PW, PH, 0, &pal, 0xFF,
                                      0, 0, &op, &vxpe_dither_pattern_bayer8);
        n = 0;
        for (i = 0; i < PW * PH; ++i) if (fb[i] == INK) ++n;
        if (n != 9 * 25) return 65;

        /* The legacy rule at this coverage owns 6 of 16 cells per 4x4 tile, 216
         * pixels, so the plain indexed form has to reproduce 216 and not 225. */
        for (i = 0; i < PW * PH; ++i) fb[i] = BASE;
        vxpe2d_blend_rect_pal(fb, PW, PH, index_plane, PW, PH, 0, &pal, 0xFF, 0, 0, &op);
        n = 0;
        for (i = 0; i < PW * PH; ++i) if (fb[i] == INK) ++n;
        if (n != 216) return 66;
        if (n == 9 * 25) return 67;
        for (i = 0; i < PW * PH; ++i) fb2[i] = BASE;
        vxpe2d_blend_rect_pal_pattern(fb2, PW, PH, index_plane, PW, PH, 0, &pal, 0xFF,
                                      0, 0, &op, NULL);
        diffs = 0;
        for (i = 0; i < PW * PH; ++i) {
            if (fb2[i] != fb[i]) ++diffs;
        }
        if (diffs != 0) return 68;

        /* Undithered, the pattern is not consulted at all. */
        op = make_op(VXPE_BLEND_COPY, 96, 0, 0, NULL);
        for (i = 0; i < PW * PH; ++i) fb[i] = BASE;
        vxpe2d_blend_rect_pattern(fb, PW, PH, layer, PW, PH, 0, 0, 0, &op,
                                  &vxpe_dither_pattern_bayer16);
        n = 0;
        for (i = 0; i < PW * PH; ++i) {
            if (fb[i] == INK) ++n;
        }
        if (n != 0) return 69;
    }
    return 0;
}
