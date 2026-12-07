/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * VxpDitherPattern implementation: the editor's four matrices as byte tables and
 * one tiling rule.
 *
 * The tables are transcriptions, not derivations, because the shipped assets are
 * the reference: an artist comparing an in-game dither with the editor's gradient
 * preview is comparing these bytes. reports/pixelorama-survey/survey.json decodes
 * each PNG and checks every cell against rank * (256 / N^2), so a typo here shows
 * up as a survey failure rather than as a slightly different-looking pattern.
 */
#include "graphics/VxpDitherPattern.h"

#include <stddef.h>

/* bayer2.png - 4 cells, thresholds 0/64/128/192. The editor's Posterize effect
 * reaches the same four-way split procedurally
 * (src/Shaders/Effects/Posterize.gdshaderinc:17-19 builds c from the two axis
 * parities), which is why the 2x2 matrix is the one the core already effectively
 * had; the other three are new. */
const uint8_t vxpe_dither_bayer2[4] = {
      0, 128,
    192,  64,
};

/* bayer4.png - matches vxpe_bayer4 * 16 cell for cell. */
const uint8_t vxpe_dither_bayer4[16] = {
      0, 128,  32, 160,
    192,  64, 224,  96,
     48, 176,  16, 144,
    240, 112, 208,  80,
};

/* bayer8.png - matches vxpe_bayer8 * 4. */
const uint8_t vxpe_dither_bayer8[64] = {
      0, 128,  32, 160,   8, 136,  40, 168,
    192,  64, 224,  96, 200,  72, 232, 104,
     48, 176,  16, 144,  56, 184,  24, 152,
    240, 112, 208,  80, 248, 120, 216,  88,
     12, 140,  44, 172,   4, 132,  36, 164,
    204,  76, 236, 108, 196,  68, 228, 100,
     60, 188,  28, 156,  52, 180,  20, 148,
    252, 124, 220,  92, 244, 116, 212,  84,
};

/* bayer16.png - 256 distinct thresholds, so byte and level are the same number. */
const uint8_t vxpe_dither_bayer16[256] = {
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
    255, 127, 223,  95, 247, 119, 215,  87, 253, 125, 221,  93, 245, 117, 213,  85,
};

const VxpeDitherPattern vxpe_dither_pattern_bayer2 = {
    vxpe_dither_bayer2, 2, 1, 6, "Bayer 2x2"};
const VxpeDitherPattern vxpe_dither_pattern_bayer4 = {
    vxpe_dither_bayer4, 4, 3, 4, "Bayer 4x4"};
const VxpeDitherPattern vxpe_dither_pattern_bayer8 = {
    vxpe_dither_bayer8, 8, 7, 2, "Bayer 8x8"};
const VxpeDitherPattern vxpe_dither_pattern_bayer16 = {
    vxpe_dither_bayer16, 16, 15, 0, "Bayer 16x16"};

namespace {

/* The pattern every entry point falls back to: NULL, or a struct whose mask does
 * not agree with its size. Both are the built-in 4x4, because that is the matrix
 * the rest of the core already dithers against, so a bad pointer degrades to the
 * phase the frame is already using instead of inventing a third one. */
const VxpeDitherPattern& fallback() {
    return vxpe_dither_pattern_bayer4;
}

inline int row_of(int size, int mask, int y) {
    return (y & mask) * size;
}

} /* namespace */

int vxpe_dither_pattern_init(VxpeDitherPattern* out, const uint8_t* cells,
                             uint8_t size, const char* name) {
    if (out == nullptr) {
        return 0;
    }
    uint8_t shift;
    switch (size) {
        case 2:  shift = 6; break;
        case 4:  shift = 4; break;
        case 8:  shift = 2; break;
        case 16: shift = 0; break;
        default:
            out->cells = nullptr;
            out->size = 0;
            out->mask = 0;
            out->level_shift = 0;
            out->name = nullptr;
            return 0;
    }
    if (cells == nullptr) {
        out->cells = nullptr;
        out->size = 0;
        out->mask = 0;
        out->level_shift = 0;
        out->name = nullptr;
        return 0;
    }
    out->cells = cells;
    out->size = size;
    out->mask = static_cast<uint8_t>(size - 1);
    out->level_shift = shift;
    out->name = name;
    return 1;
}

int vxpe_dither_pattern_ok(const VxpeDitherPattern* pattern) {
    if (pattern == nullptr) {
        return 0;
    }
    if (pattern->cells == nullptr) {
        return 0;
    }
    /* A hand-filled struct is trusted only as far as it is self-consistent: the
     * tiling below indexes (y & mask) * size, so a mask wider than the size would
     * read past the caller's table. */
    if (pattern->mask != static_cast<uint8_t>(pattern->size - 1)) {
        return 0;
    }
    switch (pattern->size) {
        case 2:
            return pattern->level_shift == 6;
        case 4:
            return pattern->level_shift == 4;
        case 8:
            return pattern->level_shift == 2;
        case 16:
            return pattern->level_shift == 0;
        default:
            return 0;
    }
}

uint8_t vxpe_dither_pattern_cell(const VxpeDitherPattern* pattern, int x, int y) {
    const VxpeDitherPattern& p =
        (pattern != nullptr && vxpe_dither_pattern_ok(pattern)) ? *pattern : fallback();
    return p.cells[row_of(p.size, p.mask, y) + (x & p.mask)];
}

uint8_t vxpe_dither_pattern_level(const VxpeDitherPattern* pattern, int x, int y) {
    const VxpeDitherPattern& p =
        (pattern != nullptr && vxpe_dither_pattern_ok(pattern)) ? *pattern : fallback();
    return static_cast<uint8_t>(p.cells[row_of(p.size, p.mask, y) + (x & p.mask)]
                                >> p.level_shift);
}

int vxpe_dither_pattern_owned(const VxpeDitherPattern* pattern, int x, int y,
                              uint8_t value) {
    /* The two corners the editor's rule would get wrong on a framebuffer: an
     * empty draw must paint nothing even in the 0-threshold cell, and a full one
     * must paint everything even in the highest. */
    if (value >= 255u) {
        return 1;
    }
    if (value == 0u) {
        return 0;
    }
    return value >= vxpe_dither_pattern_cell(pattern, x, y);
}

void vxpe2d_fill_rect_dithered(uint16_t* fb, int fb_w, int fb_h,
                               int x, int y, int w, int h, uint16_t color,
                               uint8_t coverage,
                               const VxpeDitherPattern* pattern) {
    if (fb == nullptr || fb_w <= 0 || fb_h <= 0 || w <= 0 || h <= 0) {
        return;
    }
    const VxpeDitherPattern& p =
        (pattern != nullptr && vxpe_dither_pattern_ok(pattern)) ? *pattern : fallback();

    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w;
    int y1 = y + h;
    if (x1 > fb_w) {
        x1 = fb_w;
    }
    if (y1 > fb_h) {
        y1 = fb_h;
    }
    if (x0 >= x1 || y0 >= y1) {
        return;
    }

    /* Screen-anchored, so this fill lands on the same lattice as a dithered blit
     * or blend layer drawn over it in the same frame. */
    if (coverage >= 255u) {
        for (int dy = y0; dy < y1; ++dy) {
            uint16_t* row = fb + static_cast<size_t>(dy) * fb_w;
            for (int dx = x0; dx < x1; ++dx) {
                row[dx] = color;
            }
        }
        return;
    }
    if (coverage == 0u) {
        return;
    }
    for (int dy = y0; dy < y1; ++dy) {
        uint16_t* row = fb + static_cast<size_t>(dy) * fb_w;
        const int base = (dy & p.mask) * p.size;
        for (int dx = x0; dx < x1; ++dx) {
            if (coverage >= p.cells[base + (dx & p.mask)]) {
                row[dx] = color;
            }
        }
    }
}
