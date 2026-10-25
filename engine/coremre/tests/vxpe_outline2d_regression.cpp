/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * Regression gate for VxpOutline2D - Pixelorama's Outline and Drop Shadow as
 * blits over an RGB565 sprite with a 1-bit mask and over an indexed plane.
 *
 * Evidence: reports/pixelorama-survey/survey.json (upstream commit 4d1c3289) for
 * src/Shaders/Effects/OutlineInline.gdshaderinc:19-24 (the three brush laws),
 * :30 (the neighbour test, out-of-bounds included), :54-65 (the two paint
 * conditions and keep_border_only) and src/Shaders/Effects/DropShadow.gdshaderinc:1,
 * 14, 15, 17, 32 (whole-pixel offset, alpha-only sample, erase under the body,
 * mix by the product).
 *
 * The expectations come from three independent places:
 *
 *   - literal transcriptions of the shader. ref_paints() restates line 30 and
 *     line 54 as two boolean tests over a padded shape array, with the kernel
 *     half-extent from the float formula of line 22 and no early exit, and the
 *     offset running on x where the core runs it on y - the three kernels are all
 *     symmetric, so a core that transposed the table wrongly disagrees here.
 *   - hand-computed numbers. The ring around one covered pixel is the kernel
 *     without its centre, so 4, 8, 8, 12, 20 and 24 pixels for the diamond and
 *     circle and square brushes at width 1 and 2 are arithmetic, not a screenshot;
 *     the eaten border of a solid 5x5 is 16 pixels; the sample kernel sizes are
 *     221, 349 and 441 at width 10.
 *   - invariants that hold whatever the maths is. An all-empty sprite paints
 *     nothing anywhere, the indexed and the RGB565 form of the same art agree
 *     pixel for pixel, and a flipped draw equals the same draw on a mirrored
 *     fixture.
 *
 * The guard band is the part a ring can break silently: the destination rectangle
 * is inflated by the width on all four sides, so an off-by-one on the window reads
 * as corrupted memory two rows away rather than as a wrong pixel.
 */
#include "graphics/VxpOutline2D.h"

#include "graphics/VxpBlend2D.h"
#include "graphics/VxpPalette2D.h"
#include "graphics/VxpRender2D.h"

#include <cmath>
#include <cstdarg>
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

/* A summary line should report only what broke after it was last true. Without
 * the snapshot, one bad kernel table makes every later checkpoint in the run fail
 * too, and the list of complaints stops telling you anything. */
int g_checkpoint = 0;

void checkpoint(const char* what) {
    if (g_failures != g_checkpoint) {
        fail("%s (%d failure(s) above)", what, g_failures - g_checkpoint);
    }
    g_checkpoint = g_failures;
}

int iabs(int v) { return v < 0 ? -v : v; }

/* ---------------------------------------------------------------- framebuffer */

constexpr int FB_W = 48;
constexpr int FB_H = 36;
constexpr int GUARD = 256;
constexpr uint16_t SENTINEL = 0xA5A5u;
constexpr uint16_t BACKDROP = 0x1234u;
constexpr uint16_t RING = 0xF800u;
constexpr uint16_t SHADOW = 0x07E0u;

uint16_t guarded[GUARD + FB_W * FB_H + GUARD];
uint16_t* const gfb = guarded + GUARD;

void reset_fb() {
    for (int i = 0; i < GUARD; ++i) {
        guarded[i] = SENTINEL;
        guarded[GUARD + FB_W * FB_H + i] = SENTINEL;
    }
    for (int i = 0; i < FB_W * FB_H; ++i) {
        gfb[i] = BACKDROP;
    }
}

bool guard_clean() {
    for (int i = 0; i < GUARD; ++i) {
        if (guarded[i] != SENTINEL || guarded[GUARD + FB_W * FB_H + i] != SENTINEL) {
            return false;
        }
    }
    return true;
}

uint16_t at(int x, int y) { return gfb[y * FB_W + x]; }

/* -------------------------------------------------------------------- fixture */

constexpr int MAX_DIM = 16;
constexpr int MAX_BITS = (MAX_DIM * MAX_DIM + 7) / 8;

/* Index 0 is the transparent slot; the three real entries are all distinct and
 * none of them is the ring or the shadow colour, so a pixel that was painted from
 * the wrong source shows up rather than coincidentally matching. */
const uint16_t kBodyPal[4] = {0x0000u, 0x7DBBu, 0x8410u, 0xD69Au};
constexpr uint8_t TRANSPARENT = 0;

uint8_t g_shape[MAX_DIM][MAX_DIM];
uint16_t g_pixels[MAX_DIM][MAX_DIM];
uint8_t g_pal_index[MAX_DIM][MAX_DIM];
uint8_t g_mask[MAX_BITS];
int g_w = 0;
int g_h = 0;
/* The slope pattern below is what makes a wrong-neighbour colour read show up in
 * the differential, but it is not mirror-invariant, so the flip test asks for one
 * body colour instead and keeps comparing framebuffers exactly. */
int g_flat_colour = 0;

VxpeSprite565 g_sprite;
VxpeSpritePal g_pal;
VxpePalette2D g_palette;

void set_shape(const char* const* rows, int h) {
    std::memset(g_shape, 0, sizeof(g_shape));
    g_h = h;
    g_w = 0;
    for (int y = 0; y < h; ++y) {
        const int len = (int)std::strlen(rows[y]);
        if (len > g_w) {
            g_w = len;
        }
        for (int x = 0; x < len; ++x) {
            g_shape[y][x] = (uint8_t)(rows[y][x] == '#' ? 1 : 0);
        }
    }
    /* The index plane carries three body colours cycling on a slope, so a ring
     * pixel that reads the wrong neighbour's colour cannot pass by symmetry. */
    for (int y = 0; y < MAX_DIM; ++y) {
        for (int x = 0; x < MAX_DIM; ++x) {
            const uint8_t idx = (y < h && x < g_w && g_shape[y][x])
                                    ? (uint8_t)(g_flat_colour
                                                     ? 1
                                                     : 1 + ((x + 2 * y) % 3))
                                    : TRANSPARENT;
            g_pal_index[y][x] = idx;
            g_pixels[y][x] = kBodyPal[idx];
        }
    }
    std::memset(g_mask, 0, sizeof(g_mask));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < g_w; ++x) {
            if (g_pal_index[y][x] != TRANSPARENT) {
                const int bit = y * g_w + x;
                g_mask[bit >> 3] = (uint8_t)(g_mask[bit >> 3] | (0x80u >> (bit & 7)));
            }
        }
    }
}

void use_565(int opaque_flag) {
    g_sprite.pixels = &g_pixels[0][0];
    g_sprite.mask = opaque_flag ? nullptr : &g_mask[0];
    g_sprite.width = (uint16_t)g_w;
    g_sprite.height = (uint16_t)g_h;
    /* The fixture arrays are square and padded, so the row pitch really is
     * MAX_DIM; naming it rather than 0 keeps the stride path under test in every
     * case below, and the mask stays indexed by width the way the blit does it. */
    g_sprite.stride = MAX_DIM;
    g_sprite.opaque = (uint8_t)opaque_flag;
}

void use_pal() {
    g_pal.index = &g_pal_index[0][0];
    g_pal.mask = nullptr;
    g_pal.width = (uint16_t)g_w;
    g_pal.height = (uint16_t)g_h;
    g_pal.stride = MAX_DIM;
    g_pal.transparent = TRANSPARENT;
    std::memset(&g_palette, 0, sizeof(g_palette));
    for (int i = 0; i < 4; ++i) {
        g_palette.color[i] = kBodyPal[i];
    }
    g_palette.count = 4;
}

const char* kBlob[] = {
    "....####....",
    "..########..",
    ".##########.",
    ".##.....###.",
    ".##.....###.",
    "..########..",
    "....####....",
};
constexpr int kBLOB_H = 7;

/* A solid block with a 3x3 hole in the middle: the rim of that hole is the case
 * the diamond and the square brushes disagree about. */
const char* kHoley[] = {
    "##############",
    "##############",
    "##############",
    "#####...######",
    "#####...######",
    "#####...######",
    "##############",
    "##############",
};
constexpr int kHOLEY_H = 8;

const char* kFull[] = {
    "#####",
    "#####",
    "#####",
    "#####",
    "#####",
};
constexpr int kFULL_H = 5;

const char* kDot[] = {"#"};
constexpr int kDOT_H = 1;

const char* kNone[] = {"....."};
constexpr int kNONE_H = 1;

uint16_t body_color(int lx, int ly) { return kBodyPal[g_pal_index[ly][lx]]; }

/* ------------------------------------------------- reference (shader, restated) */

bool ref_empty(int lx, int ly) {
    if (lx < 0 || ly < 0 || lx >= g_w || ly >= g_h) {
        return true;
    }
    return g_shape[ly][lx] == 0;
}

/* The float law of OutlineInline.gdshaderinc:19-24, exactly as written. */
int ref_kernel_half(int width, int brush, int i) {
    double off;
    if (brush == VXPE_OUTLINE_DIAMOND) {
        off = (double)(width - iabs(i));
    } else if (brush == VXPE_OUTLINE_CIRCLE) {
        off = std::floor(std::sqrt(std::pow((double)width + 0.5, 2.0) -
                                   (double)(i * i)));
    } else {
        off = (double)width;
    }
    return (int)std::ceil(off);
}

/* Line 30 (the kernel) and line 54 (the body test), with i on x and j on y -
 * the transposed reading of the core's row table, and no early exit. */
bool ref_paints(int lx, int ly, int width, int brush, int inside) {
    const bool body = !ref_empty(lx, ly);
    bool contrary = false;
    for (int i = -width; i <= width; ++i) {
        const int half = ref_kernel_half(width, brush, i);
        for (int j = -half; j <= half; ++j) {
            if (ref_empty(lx + i, ly + j) == (inside != 0)) {
                contrary = true;
            }
        }
    }
    return (body == (inside != 0)) && contrary;
}

/* DropShadow.gdshaderinc:14 (sample the shape at uv - offset) and :17 (erase
 * under the body). Out of bounds is empty on both sides of that: a sample that
 * leaves the sprite casts nothing - the shader's border term - and a destination
 * that leaves it has no body to erase the shadow against, which is what lets the
 * shadow fall past the sprite's own edge at all. */
bool ref_shadow(int lx, int ly, int dx, int dy) {
    return !ref_empty(lx - dx, ly - dy) && ref_empty(lx, ly);
}

VxpeOutlineOp make_op(int dst_x, int dst_y, int width, int brush, int inside,
                      int border_only, int alpha) {
    VxpeOutlineOp op;
    std::memset(&op, 0, sizeof(op));
    op.dst_x = (int16_t)dst_x;
    op.dst_y = (int16_t)dst_y;
    op.color565 = RING;
    op.width = (uint8_t)width;
    op.brush = (uint8_t)brush;
    op.inside = (uint8_t)inside;
    op.border_only = (uint8_t)border_only;
    op.alpha = (uint8_t)alpha;
    return op;
}

VxpeShadowOp make_shadow(int dst_x, int dst_y, int dx, int dy, int alpha) {
    VxpeShadowOp op;
    std::memset(&op, 0, sizeof(op));
    op.dst_x = (int16_t)dst_x;
    op.dst_y = (int16_t)dst_y;
    op.dx = (int16_t)dx;
    op.dy = (int16_t)dy;
    op.color565 = SHADOW;
    op.alpha = (uint8_t)alpha;
    return op;
}

int fb_changed() {
    int n = 0;
    for (int y = 0; y < FB_H; ++y) {
        for (int x = 0; x < FB_W; ++x) {
            if (at(x, y) != BACKDROP) {
                ++n;
            }
        }
    }
    return n;
}

/* ------------------------------------------------------------------- kernels */

void test_kernel_laws() {
    for (int brush = 0; brush <= 2; ++brush) {
        for (int width = 0; width <= VXPE_OUTLINE_MAX_WIDTH; ++width) {
            VxpeOutlineKernel k;
            std::memset(&k, 0x5A, sizeof(k));
            if (!vxpe_outline_kernel_init(&k, width, brush)) {
                fail("kernel %d width %d rejected", brush, width);
                continue;
            }
            if (k.rows != (uint8_t)(2 * width + 1) || k.radius != (int8_t)width ||
                k.width != (uint8_t)width || k.brush != (uint8_t)brush) {
                fail("kernel %d width %d header fields wrong (rows %d radius %d)",
                     brush, width, k.rows, k.radius);
            }
            int samples = 0;
            for (int i = -width; i <= width; ++i) {
                const int want = ref_kernel_half(width, brush, i);
                if (k.half[i + width] != (int8_t)want) {
                    fail("kernel brush %d width %d row %d: got %d want %d", brush,
                         width, i, k.half[i + width], want);
                }
                samples += 2 * want + 1;
                /* The diamond and the square have closed forms with no square
                 * root in them, so those two laws are checked twice. */
                if (brush == VXPE_OUTLINE_DIAMOND && want != width - iabs(i)) {
                    fail("diamond brush width %d row %d breaks width - abs(i)",
                         width, i);
                }
                if (brush == VXPE_OUTLINE_SQUARE && want != width) {
                    fail("square brush width %d row %d is not the full width",
                         width, i);
                }
            }
            if (width == VXPE_OUTLINE_MAX_WIDTH) {
                /* 441 is the number in the header's cost note: 21 rows of 21
                 * samples for a square brush at the maximum width. The other two
                 * are the sums of the same tables. */
                const int want_samples =
                    brush == VXPE_OUTLINE_SQUARE ? 441
                    : (brush == VXPE_OUTLINE_DIAMOND ? 221 : 349);
                if (samples != want_samples) {
                    fail("brush %d at width %d samples %d, not the documented %d",
                         brush, width, samples, want_samples);
                }
            }
        }
    }
    checkpoint("the three brush laws match the shader over every width");
}

void test_kernel_golden_tables() {
    /* Written out by hand from floor(sqrt((w+0.5)^2 - i^2)) and the two closed
     * forms, so a change to the integer law in the core has to disagree with a
     * literal, not only with the float reference in this same file. These are the
     * half-extents: the diamond at width 2 is the 13-cell kernel 1,3,5,3,1 wide,
     * which is halves 0,1,2,1,0. */
    struct Row {
        int brush, width;
        int n;
        int half[21];
    };
    const Row rows[] = {
        {VXPE_OUTLINE_DIAMOND, 1, 3, {0, 1, 0}},
        {VXPE_OUTLINE_DIAMOND, 2, 5, {0, 1, 2, 1, 0}},
        {VXPE_OUTLINE_DIAMOND, 3, 7, {0, 1, 2, 3, 2, 1, 0}},
        {VXPE_OUTLINE_CIRCLE, 1, 3, {1, 1, 1}},
        {VXPE_OUTLINE_CIRCLE, 2, 5, {1, 2, 2, 2, 1}},
        {VXPE_OUTLINE_CIRCLE, 3, 7, {1, 2, 3, 3, 3, 2, 1}},
        {VXPE_OUTLINE_CIRCLE, 4, 9, {2, 3, 4, 4, 4, 4, 4, 3, 2}},
        {VXPE_OUTLINE_CIRCLE, 5, 11, {2, 3, 4, 5, 5, 5, 5, 5, 4, 3, 2}},
        {VXPE_OUTLINE_CIRCLE, 10, 21,
         {3, 5, 6, 7, 8, 9, 9, 10, 10, 10, 10, 10, 10, 10, 9, 9, 8, 7, 6, 5, 3}},
        {VXPE_OUTLINE_SQUARE, 2, 5, {2, 2, 2, 2, 2}},
        {VXPE_OUTLINE_SQUARE, 4, 9, {4, 4, 4, 4, 4, 4, 4, 4, 4}},
    };
    for (const Row& r : rows) {
        VxpeOutlineKernel k;
        if (!vxpe_outline_kernel_init(&k, r.width, r.brush)) {
            fail("golden table row brush %d width %d rejected", r.brush, r.width);
            continue;
        }
        if (k.rows != (uint8_t)r.n) {
            fail("golden table brush %d width %d has %d rows, want %d", r.brush,
                 r.width, k.rows, r.n);
            continue;
        }
        for (int i = 0; i < r.n; ++i) {
            if (k.half[i] != (int8_t)r.half[i]) {
                fail("golden table brush %d width %d row %d: got %d want %d",
                     r.brush, r.width, i - r.width, k.half[i], r.half[i]);
            }
        }
    }
    checkpoint("the half-extent tables are the literals they should be");
}

void test_kernel_rejects() {
    VxpeOutlineKernel k;
    std::memset(&k, 0x5A, sizeof(k));
    if (vxpe_outline_kernel_init(nullptr, 2, 0) != 0) {
        fail("a null kernel table was accepted");
    }
    const int bad_widths[] = {-1, VXPE_OUTLINE_MAX_WIDTH + 1, 200, 1000};
    for (int w : bad_widths) {
        std::memset(&k, 0x5A, sizeof(k));
        if (vxpe_outline_kernel_init(&k, w, VXPE_OUTLINE_DIAMOND) != 0) {
            fail("width %d outside the uniform's range was accepted", w);
        }
        if (k.rows != 0 || k.radius != 0 || k.width != 0 || k.brush != 0) {
            fail("width %d rejected but the table was left uninitialised", w);
        }
        if (k.half[0] != 0) {
            fail("width %d rejected but the row table still holds bytes", w);
        }
    }
    const int bad_brushes[] = {3, 4, 255};
    for (int b : bad_brushes) {
        std::memset(&k, 0x5A, sizeof(k));
        if (vxpe_outline_kernel_init(&k, 3, b) != 0) {
            fail("brush id %d was accepted", b);
        }
        if (k.rows != 0) {
            fail("brush %d rejected but rows survived", b);
        }
    }
    /* A rejected style must make the blit draw nothing, not walk rows 0. */
    set_shape(kBlob, kBLOB_H);
    use_565(0);
    reset_fb();
    const VxpeOutlineOp op = make_op(16, 12, 11, 0, 0, 0, 255);
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &op);
    check(fb_changed() == 0, "a rejected width draws nothing at all");
    check(guard_clean(), "a rejected width leaves the guard band alone");
}

/* ------------------------------------------------------------------- geometry */

void test_ring_of_one_pixel() {
    /* One covered pixel: every empty position whose kernel reaches (0,0) paints,
     * the kernel is symmetric, so the ring is the kernel minus its centre. The
     * kernel sizes below are the row tables summed by hand: the diamond at width
     * 3 is 1+3+5+7+5+3+1 cells, the circle 3+5+7+7+7+5+3, the square 49. */
    struct Case {
        int brush, width, want;
    };
    const Case cases[] = {
        {VXPE_OUTLINE_DIAMOND, 1, 1 + 3 + 1 - 1},
        {VXPE_OUTLINE_CIRCLE, 1, 3 + 3 + 3 - 1},
        {VXPE_OUTLINE_SQUARE, 1, 3 * 3 - 1},
        {VXPE_OUTLINE_DIAMOND, 2, 1 + 3 + 5 + 3 + 1 - 1},
        {VXPE_OUTLINE_CIRCLE, 2, 3 + 5 + 5 + 5 + 3 - 1},
        {VXPE_OUTLINE_SQUARE, 2, 5 * 5 - 1},
        {VXPE_OUTLINE_DIAMOND, 3, 1 + 3 + 5 + 7 + 5 + 3 + 1 - 1},
        {VXPE_OUTLINE_CIRCLE, 3, 3 + 5 + 7 + 7 + 7 + 5 + 3 - 1},
        {VXPE_OUTLINE_SQUARE, 3, 7 * 7 - 1},
    };
    set_shape(kDot, kDOT_H);
    use_565(0);
    for (const Case& c : cases) {
        reset_fb();
        const VxpeOutlineOp op = make_op(20, 16, c.width, c.brush, 0, 0, 255);
        vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &op);
        if (fb_changed() != c.want + 1) {
            /* +1: the body pixel itself is drawn, in its own colour. */
            fail("ring of one pixel, brush %d width %d: %d pixels touched, want %d",
                 c.brush, c.width, fb_changed(), c.want + 1);
        }
        int ring = 0;
        for (int y = 0; y < FB_H; ++y) {
            for (int x = 0; x < FB_W; ++x) {
                if (at(x, y) == RING) {
                    ++ring;
                }
            }
        }
        if (ring != c.want) {
            fail("brush %d width %d painted %d ring pixels, want %d", c.brush,
                 c.width, ring, c.want);
        }
        if (at(20, 16) != kBodyPal[1]) {
            fail("brush %d width %d overwrote the body pixel with the ring",
                 c.brush, c.width);
        }
        if (!guard_clean()) {
            fail("brush %d width %d wrote outside the framebuffer", c.brush,
                 c.width);
        }
    }
    checkpoint("the ring around a single pixel is the kernel itself");

    /* And its shape, position by position, for the case a reader can check on
     * one hand: the diamond at width 1 is the four edge neighbours. */
    reset_fb();
    const VxpeOutlineOp op = make_op(20, 16, 1, VXPE_OUTLINE_DIAMOND, 0, 0, 255);
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &op);
    const int ring_x[4] = {19, 21, 20, 20};
    const int ring_y[4] = {16, 16, 15, 17};
    for (int i = 0; i < 4; ++i) {
        if (at(ring_x[i], ring_y[i]) != RING) {
            fail("diamond width 1 is missing a ring pixel at (%d,%d)", ring_x[i],
                 ring_y[i]);
        }
    }
    const int no_x[4] = {19, 21, 19, 21};
    const int no_y[4] = {15, 15, 17, 17};
    for (int i = 0; i < 4; ++i) {
        if (at(no_x[i], no_y[i]) != BACKDROP) {
            fail("diamond width 1 painted the diagonal (%d,%d)", no_x[i], no_y[i]);
        }
    }
}

void test_void_starts_no_ring() {
    /* Fact 2, the half the inside-false mode can be tested on: every position in
     * the inflated window is out of bounds and therefore empty, so the kernel
     * never finds the opaque neighbour the paint needs. An all-empty sprite draws
     * nothing - and a port that read the void as contrary would cover the whole
     * window in ring colour. */
    for (int brush = 0; brush <= 2; ++brush) {
        for (int width = 0; width <= VXPE_OUTLINE_MAX_WIDTH; ++width) {
            set_shape(kNone, kNONE_H);
            use_565(0);
            reset_fb();
            const VxpeOutlineOp op = make_op(20, 16, width, brush, 0, 0, 255);
            vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &op);
            if (fb_changed() != 0) {
                fail("an empty sprite painted %d pixels (brush %d width %d)",
                     fb_changed(), brush, width);
            }
            use_pal();
            reset_fb();
            vxpe2d_blit_outline_pal(gfb, FB_W, FB_H, &g_pal, &g_palette, &op);
            if (fb_changed() != 0) {
                fail("the indexed empty sprite painted %d pixels (brush %d width %d)",
                     fb_changed(), brush, width);
            }
            if (!guard_clean()) {
                fail("empty sprite brush %d width %d escaped the framebuffer",
                     brush, width);
            }
        }
    }
    checkpoint("out of bounds never starts an outside ring");

    /* Fact 2's other half: the same void *does* satisfy the inside-true test, so
     * a solid sprite with no holes still loses a border ring along its own edge. */
    set_shape(kFull, kFULL_H);
    use_565(0);
    reset_fb();
    const VxpeOutlineOp inside = make_op(20, 16, 1, VXPE_OUTLINE_DIAMOND, 1, 0, 255);
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &inside);
    int ring = 0, body = 0;
    for (int y = 0; y < kFULL_H; ++y) {
        for (int x = 0; x < kFULL_H; ++x) {
            if (at(20 + x, 16 + y) == RING) {
                ++ring;
            } else if (at(20 + x, 16 + y) == body_color(x, y)) {
                ++body;
            }
        }
    }
    /* A 5x5 block's outer ring is 16 pixels and the diamond at width 1 reaches
     * only one in, so exactly the 3x3 core stays its own colour. */
    check(ring == 16, "an inside ring on a solid block eats its 16-pixel border");
    check(body == 9, "and leaves its 3x3 core alone");
    int outside_sprite = 0;
    for (int y = 0; y < FB_H; ++y) {
        for (int x = 0; x < FB_W; ++x) {
            const bool in_rect = x >= 20 && x < 25 && y >= 16 && y < 21;
            if (!in_rect && at(x, y) != BACKDROP) {
                ++outside_sprite;
            }
        }
    }
    check(outside_sprite == 0, "an inside ring never paints past the sprite rect");
}

void test_width_zero_and_border_only() {
    set_shape(kBlob, kBLOB_H);
    use_565(0);
    /* width 0: the kernel is the pixel itself, so the two tests contradict each
     * other and nothing paints. The body still lands normally. */
    for (int brush = 0; brush <= 2; ++brush) {
        for (int inside = 0; inside <= 1; ++inside) {
            reset_fb();
            const VxpeOutlineOp op = make_op(16, 12, 0, brush, inside, 0, 255);
            vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &op);
            int ring = 0, body = 0;
            for (int y = 0; y < FB_H; ++y) {
                for (int x = 0; x < FB_W; ++x) {
                    if (at(x, y) == RING) {
                        ++ring;
                    } else if (at(x, y) != BACKDROP) {
                        ++body;
                    }
                }
            }
            if (ring != 0) {
                fail("width 0 brush %d inside %d painted %d ring pixels", brush,
                     inside, ring);
            }
            if (body != 44) {
                fail("width 0 brush %d inside %d drew %d body pixels, want 44",
                     brush, inside, body);
            }
        }
    }
    checkpoint("width 0 draws the sprite and no ring in either mode");

    /* keep_border_only erases the body: the screen stays as it was wherever the
     * outline did not paint. At width 0 that is everywhere, so the sprite is
     * invisible - the shader's own behaviour, not a guard added here. */
    reset_fb();
    const VxpeOutlineOp zero_border = make_op(16, 12, 0, 0, 0, 1, 255);
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &zero_border);
    check(fb_changed() == 0, "a width-0 border-only outline is an invisible sprite");

    reset_fb();
    const VxpeOutlineOp ring_only = make_op(16, 12, 2, VXPE_OUTLINE_DIAMOND, 0, 1, 255);
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &ring_only);
    int ring = 0, body = 0, other = 0;
    for (int y = 0; y < FB_H; ++y) {
        for (int x = 0; x < FB_W; ++x) {
            const uint16_t v = at(x, y);
            if (v == RING) {
                ++ring;
            } else if (v != BACKDROP) {
                ++other;
            }
        }
    }
    for (int y = 0; y < kBLOB_H; ++y) {
        for (int x = 0; x < g_w; ++x) {
            if (g_shape[y][x] && at(16 + x, 12 + y) != BACKDROP) {
                ++body;
            }
        }
    }
    check(other == 0, "border-only leaves only ring colour and the old screen");
    check(body == 0, "border-only erases the body everywhere");
    /* The ring has to be there: an implementation that skipped the whole
     * rectangle would pass both of the assertions above. */
    check(ring > 40, "border-only still paints a full ring");
}

void test_a_hole_gets_a_ring() {
    /* The part of fact 1 a picture of an outline hides: a hole is empty space, so
     * the outside ring lines its rim. A 3x3 hole is entirely rim for a width-1
     * diamond and entirely rim-and-diagonals for a square, and its centre pixel
     * (3,3)-relative is only reached once the kernel is 2 wide. */
    set_shape(kHoley, kHOLEY_H);
    use_565(0);
    struct Case {
        const char* what;
        int brush, width, x, y, want_ring;
    };
    /* Hole is at x 5..7, y 3..5 of a 14x8 block, sprite at dst (10,8). */
    const Case cases[] = {
        {"rim pixel, diamond 1", VXPE_OUTLINE_DIAMOND, 1, 5, 3, 1},
        {"centre pixel, diamond 1", VXPE_OUTLINE_DIAMOND, 1, 6, 4, 0},
        {"centre pixel, square 1", VXPE_OUTLINE_SQUARE, 1, 6, 4, 0},
        {"centre pixel, circle 1", VXPE_OUTLINE_CIRCLE, 1, 6, 4, 0},
        {"centre pixel, diamond 2", VXPE_OUTLINE_DIAMOND, 2, 6, 4, 1},
        {"centre pixel, square 2", VXPE_OUTLINE_SQUARE, 2, 6, 4, 1},
        {"deep centre, square 3", VXPE_OUTLINE_SQUARE, 3, 6, 4, 1},
    };
    for (const Case& c : cases) {
        reset_fb();
        const VxpeOutlineOp op = make_op(10, 8, c.width, c.brush, 0, 0, 255);
        vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &op);
        const uint16_t v = at(10 + c.x, 8 + c.y);
        const bool is_ring = (v == RING);
        if (is_ring != (c.want_ring != 0)) {
            fail("%s: sprite pixel (%d,%d) is %s", c.what, c.x, c.y,
                 is_ring ? "ring" : "not ring");
        }
        if (v != RING && v != BACKDROP && c.want_ring) {
            fail("%s: sprite pixel (%d,%d) holds neither ring nor backdrop", c.what,
                 c.x, c.y);
        }
    }
    checkpoint("the ring lines a hole from the rim inward");

    /* And in the inside mode the same hole recolours the art around it, while the
     * void in the middle stays the screen's. */
    reset_fb();
    const VxpeOutlineOp inside = make_op(10, 8, 1, VXPE_OUTLINE_SQUARE, 1, 0, 255);
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &inside);
    check(at(10 + 6, 8 + 4) == BACKDROP, "an inside outline never fills the hole");
    check(at(10 + 4, 8 + 3) == RING, "but it eats the art on the hole's rim");
    check(at(10 + 0, 8 + 0) == RING, "plus the art along the sprite's own corner");
}

void test_coverage_agrees_with_the_blit() {
    /* The ring must not see holes the blit does not draw, or vice versa. The same
     * 5x5 art is drawn through every combination of the three inputs that decide
     * coverage - the index plane or colour plane, the 1-bit mask, and the opaque
     * flag - plus a mask with one bit cleared and an index past the palette. Each
     * combination is a different rule, and the last two below only bite because
     * the flag and the mask are compared against each other. */
    set_shape(kFull, kFULL_H);
    use_565(0);
    const uint8_t saved = g_mask[0];
    int painted_with_hole = 0;
    {
        /* Clear the mask bit for local (1,0): that pixel is now a hole, so its
         * four neighbours keep an opaque neighbour and ring, but the pixel itself
         * is empty and joins the ring. */
        const int bit = 0 * kFULL_H + 1;
        g_mask[bit >> 3] = (uint8_t)(g_mask[bit >> 3] & (uint8_t)~(0x80u >> (bit & 7)));
        reset_fb();
        const VxpeOutlineOp op = make_op(20, 16, 1, VXPE_OUTLINE_DIAMOND, 0, 0, 255);
        vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &op);
        painted_with_hole = fb_changed();
        check(at(21, 16) == RING, "a hole the mask opens gets ringed");
        check(at(20, 16) == body_color(0, 0), "and its neighbour keeps its own body");
        /* Inside mode on the same hole: the hole is void, so the ring is eaten
         * into the art around it and the hole itself stays the screen's. */
        reset_fb();
        const VxpeOutlineOp ins = make_op(20, 16, 1, VXPE_OUTLINE_DIAMOND, 1, 0, 255);
        vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &ins);
        check(at(21, 16) == BACKDROP, "an inside ring does not fill the hole");
        check(at(20, 16) == RING, "but it does eat the art beside it");
        g_mask[bit >> 3] = saved;
    }
    reset_fb();
    const VxpeOutlineOp op = make_op(20, 16, 1, VXPE_OUTLINE_DIAMOND, 0, 0, 255);
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &op);
    if (fb_changed() != painted_with_hole + 1) {
        fail("the mask bit that was a hole changes the picture by %d pixels, want 1",
             painted_with_hole + 1 - fb_changed());
    }
    /* opaque 1, no mask: the whole rectangle is body, so the picture is the solid
     * 5x5 (25 pixels) plus the diamond-1 moat around it - four sides of five,
     * corners excluded because the diamond kernel has no diagonal. */
    use_565(1);
    reset_fb();
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &op);
    check(fb_changed() == 25 + 20, "an opaque flag with no mask means every pixel");
    check(guard_clean(), "and the inflated window stays inside the framebuffer");

    /* An index at or above the palette count cannot be drawn, so it is a hole.
     * Without that rule a stale byte in a legal plane grows a ring around a
     * pixel that would read the colour table past its end. */
    set_shape(kFull, kFULL_H);
    use_pal();
    const uint8_t saved_idx = g_pal_index[2][2];
    g_pal_index[2][2] = 200;
    reset_fb();
    vxpe2d_blit_outline_pal(gfb, FB_W, FB_H, &g_pal, &g_palette, &op);
    check(at(22, 18) == RING, "an index outside the palette is a hole, and rings");
    reset_fb();
    const VxpeOutlineOp ins2 = make_op(20, 16, 1, VXPE_OUTLINE_DIAMOND, 1, 0, 255);
    vxpe2d_blit_outline_pal(gfb, FB_W, FB_H, &g_pal, &g_palette, &ins2);
    check(at(22, 18) == BACKDROP,
          "and the inside mode treats it as void rather than reading its colour");
    g_pal_index[2][2] = saved_idx;
    reset_fb();
    vxpe2d_blit_outline_pal(gfb, FB_W, FB_H, &g_pal, &g_palette, &op);
    check(at(22, 18) != RING, "put the byte back and the ring goes away");

    /* The flag and the mask are two inputs on one pixel, and the blit's rule is
     * that the flag wins: a sprite that says it is solid fills its whole
     * rectangle even while it still carries a holed mask. Every case above is
     * blind to that, because the opaque sprite it draws has no mask at all - a
     * coverage test that dropped the flag and kept only the null check would pass
     * all of them and then ring a hole the blit paints over. */
    use_565(1);
    uint16_t solid[FB_W * FB_H];
    reset_fb();
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &op);
    check(fb_changed() == 25 + 20, "the opaque sprite still paints the solid picture");
    std::memcpy(solid, gfb, sizeof(solid));
    {
        const int bit = 0 * g_w + 1;
        g_mask[bit >> 3] = (uint8_t)(g_mask[bit >> 3] & (uint8_t)~(0x80u >> (bit & 7)));
        g_sprite.mask = &g_mask[0];
        reset_fb();
        vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &op);
        int ignored = 0;
        for (int i = 0; i < FB_W * FB_H; ++i) {
            ignored += solid[i] != gfb[i];
        }
        check(ignored == 0, "and a mask it carries cannot punch a hole in it");
        /* The same plane with the flag off must ring that very cell, or the
         * comparison above only shows two dead paths agreeing. */
        g_sprite.opaque = 0;
        reset_fb();
        vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &op);
        int honoured = 0;
        for (int i = 0; i < FB_W * FB_H; ++i) {
            honoured += solid[i] != gfb[i];
        }
        check(honoured > 0, "and the mask does veto the moment the flag is off");
        check(at(21, 16) == RING, "in the cell whose bit was cleared");
        g_mask[bit >> 3] = saved;
        g_sprite.opaque = 1;
        g_sprite.mask = nullptr;
    }

    /* The indexed form reads the same two conditions - the index byte and the 1-bit
     * mask - so a mask that vetoes nothing has to leave the picture exactly as the
     * no-mask draw, and a cleared bit has to open a hole where the 565 form opens
     * one. */
    set_shape(kFull, kFULL_H);
    use_pal();
    reset_fb();
    vxpe2d_blit_outline_pal(gfb, FB_W, FB_H, &g_pal, &g_palette, &op);
    std::memcpy(solid, gfb, sizeof(solid));
    const int painted_indexed = fb_changed();
    check(painted_indexed > 0, "the indexed sprite paints a picture to compare");
    g_pal.mask = &g_mask[0];
    reset_fb();
    vxpe2d_blit_outline_pal(gfb, FB_W, FB_H, &g_pal, &g_palette, &op);
    int full_mask_diff = 0;
    for (int i = 0; i < FB_W * FB_H; ++i) {
        full_mask_diff += solid[i] != gfb[i];
    }
    check(full_mask_diff == 0, "a mask set wherever the shape is changes nothing");
    const int ibit = 2 * g_w + 2;
    g_mask[ibit >> 3] = (uint8_t)(g_mask[ibit >> 3] & (uint8_t)~(0x80u >> (ibit & 7)));
    reset_fb();
    vxpe2d_blit_outline_pal(gfb, FB_W, FB_H, &g_pal, &g_palette, &op);
    int vetoed_diff = 0;
    for (int i = 0; i < FB_W * FB_H; ++i) {
        vetoed_diff += solid[i] != gfb[i];
    }
    check(vetoed_diff > 0, "a cleared indexed mask bit changes the picture");
    check(at(22, 18) == RING, "and the cell it clears rings like a hole would");
    g_pal.mask = nullptr;
    checkpoint("coverage agrees with the blit on flag, mask and index");
}

/* ------------------------------------------------------------------ blending */

void test_alpha_of_the_ring() {
    set_shape(kBlob, kBLOB_H);
    use_565(0);
    const VxpeOutlineOp off = make_op(16, 12, 2, VXPE_OUTLINE_DIAMOND, 0, 0, 0);
    reset_fb();
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &off);
    /* coverage 0 over the backdrop is the backdrop, so only the body is drawn. */
    int body = 0;
    for (int y = 0; y < kBLOB_H; ++y) {
        for (int x = 0; x < g_w; ++x) {
            if (g_shape[y][x]) {
                if (at(16 + x, 12 + y) == body_color(x, y)) {
                    ++body;
                }
            } else if (at(16 + x, 12 + y) != BACKDROP) {
                fail("a zero-coverage ring painted the empty pixel (%d,%d)", x, y);
            }
        }
    }
    check(body == 44, "coverage 0 leaves the ring invisible and the body intact");
    check(fb_changed() == 44, "and paints nowhere else in the inflated window");

    /* Half coverage. Graded against the core's own composite step on the pair the
     * mode *should* name, so an argument swap is caught only if the two orders
     * really do differ - which is asserted first. */
    /* Not 128: the half coverage is the midpoint, and a 50% mix is symmetric in
     * its two arguments, so this probe would pass on a swapped call. 64 is not. */
    const uint16_t one = vxpe_blend_cover565(BACKDROP, RING, VXPE_BLEND_ALPHA, 64);
    const uint16_t two = vxpe_blend_cover565(RING, BACKDROP, VXPE_BLEND_ALPHA, 64);
    check(one != two, "the composite is asymmetric, so an argument swap shows");
    check(one != BACKDROP && one != RING, "and the step is neither end");

    reset_fb();
    const VxpeOutlineOp half = make_op(16, 12, 2, VXPE_OUTLINE_DIAMOND, 0, 0, 64);
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &half);
    int half_ring = 0;
    for (int y = 0; y < FB_H; ++y) {
        for (int x = 0; x < FB_W; ++x) {
            if (at(x, y) == one) {
                ++half_ring;
            }
        }
    }
    reset_fb();
    const VxpeOutlineOp full = make_op(16, 12, 2, VXPE_OUTLINE_DIAMOND, 0, 0, 255);
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &full);
    int full_ring = 0;
    for (int y = 0; y < FB_H; ++y) {
        for (int x = 0; x < FB_W; ++x) {
            if (at(x, y) == RING) {
                ++full_ring;
            }
        }
    }
    if (half_ring == 0 || half_ring != full_ring) {
        fail("a half-coverage ring covers %d pixels, the full one %d", half_ring,
             full_ring);
    }
    checkpoint("the ring's coverage scales the composite, not the shape");

    /* Inside mode with half coverage: the body pixel is the backdrop, so the
     * result is the body mixed toward the ring - a different pair from the
     * outside case, and the two must not come out the same. Width 1 on the blob
     * leaves at least (5,1) and (6,1) untouched: a shape this thin loses its
     * whole interior to a width-2 square kernel, and then plain would be 0 and
     * the assertion would only be proving the mix happened everywhere. */
    reset_fb();
    const VxpeOutlineOp inside = make_op(16, 12, 1, VXPE_OUTLINE_SQUARE, 1, 0, 64);
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &inside);
    int mixed = 0, plain = 0;
    for (int y = 0; y < kBLOB_H; ++y) {
        for (int x = 0; x < g_w; ++x) {
            if (!g_shape[y][x]) {
                continue;
            }
            const uint16_t want = vxpe_blend_cover565(body_color(x, y), RING,
                                                      VXPE_BLEND_ALPHA, 64);
            const uint16_t got = at(16 + x, 12 + y);
            if (got == want) {
                ++mixed;
            } else if (got == body_color(x, y)) {
                ++plain;
            }
        }
    }
    check(mixed > 0, "an inside ring mixes the body toward its colour");
    check(plain > 0, "and the art it does not reach keeps its own colour");
}

/* --------------------------------------------------------------- differential */

int run_differential(const char* label, const VxpeOutlineOp& op, int use_pal_form) {
    reset_fb();
    if (use_pal_form) {
        vxpe2d_blit_outline_pal(gfb, FB_W, FB_H, &g_pal, &g_palette, &op);
    } else {
        vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &op);
    }
    if (!guard_clean()) {
        fail("%s wrote outside the framebuffer", label);
        return -1;
    }
    int mismatches = 0, painted = 0;
    uint16_t first_got = 0, first_want = 0;
    int first_x = 0, first_y = 0;
    for (int y = 0; y < FB_H; ++y) {
        for (int x = 0; x < FB_W; ++x) {
            const int lx = x - op.dst_x;
            const int ly = y - op.dst_y;
            const bool body = !ref_empty(lx, ly);
            uint16_t want = BACKDROP;
            if (ref_paints(lx, ly, op.width, op.brush, op.inside)) {
                want = RING;
            } else if (body && !op.border_only) {
                want = body_color(lx, ly);
            }
            const uint16_t got = at(x, y);
            if (want != BACKDROP) {
                ++painted;
            }
            if (got != want) {
                if (mismatches == 0) {
                    first_x = x;
                    first_y = y;
                    first_got = got;
                    first_want = want;
                }
                ++mismatches;
            }
        }
    }
    if (mismatches != 0) {
        fail("%s: %d pixels differ, first at (%d,%d) got %04X want %04X", label,
             mismatches, first_x, first_y, first_got, first_want);
    } else if (painted == 0) {
        fail("%s drew nothing, so the reference proved nothing", label);
    }
    return mismatches;
}

void test_differential() {
    set_shape(kBlob, kBLOB_H);
    use_565(0);
    use_pal();
    /* The blob is not mirror-symmetric in either axis and its hole is not a
     * square, so every brush, both modes and both border choices are exercised
     * against the transcription - in both sprite forms, at every width the
     * diamond and circle tables really differ at. */
    for (int brush = 0; brush <= 2; ++brush) {
        for (int width = 0; width <= 4; ++width) {
            for (int inside = 0; inside <= 1; ++inside) {
                for (int border = 0; border <= 1; ++border) {
                    if (width == 0 && border) {
                        /* The invisible-sprite case, asserted on its own rather
                         * than through a differential that would report it as a
                         * probe that observed nothing. */
                        continue;
                    }
                    char label[96];
                    std::snprintf(label, sizeof(label),
                                  "blob %04X w%d %s%s 565", brush, width,
                                  inside ? "in" : "out", border ? "/border" : "    ");
                    const VxpeOutlineOp op = make_op(16, 12, width, brush, inside,
                                                     border, 255);
                    run_differential(label, op, 0);
                    std::snprintf(label, sizeof(label),
                                  "blob %04X w%d %s%s pal", brush, width,
                                  inside ? "in" : "out", border ? "/border" : "    ");
                    run_differential(label, op, 1);
                }
            }
        }
    }
    /* Wide settings on a shape that reaches the window's edges. */
    for (int brush = 0; brush <= 2; ++brush) {
        const VxpeOutlineOp wide = make_op(4, 2, VXPE_OUTLINE_MAX_WIDTH, brush, 0,
                                           0, 255);
        char label[64];
        std::snprintf(label, sizeof(label), "blob brush %d at the maximum width",
                      brush);
        run_differential(label, wide, 0);
        const VxpeOutlineOp wide_in = make_op(4, 2, VXPE_OUTLINE_MAX_WIDTH, brush,
                                              1, 0, 255);
        std::snprintf(label, sizeof(label), "blob brush %d max width inside", brush);
        run_differential(label, wide_in, 0);
    }
    set_shape(kHoley, kHOLEY_H);
    use_565(0);
    use_pal();
    for (int brush = 0; brush <= 2; ++brush) {
        for (int width = 1; width <= 3; ++width) {
            char label[64];
            std::snprintf(label, sizeof(label), "holey brush %d width %d out",
                          brush, width);
            run_differential(label, make_op(10, 8, width, brush, 0, 0, 255), 0);
            std::snprintf(label, sizeof(label), "holey brush %d width %d in",
                          brush, width);
            run_differential(label, make_op(10, 8, width, brush, 1, 0, 255), 0);
            std::snprintf(label, sizeof(label), "holey brush %d width %d pal",
                          brush, width);
            run_differential(label, make_op(10, 8, width, brush, 0, 0, 255), 1);
        }
    }
    checkpoint("every brush, mode and form matches the transcription");
}

void test_both_forms_agree() {
    set_shape(kBlob, kBLOB_H);
    use_565(0);
    use_pal();
    for (int brush = 0; brush <= 2; ++brush) {
        for (int width = 1; width <= 3; ++width) {
            for (int inside = 0; inside <= 1; ++inside) {
                const VxpeOutlineOp op = make_op(16, 12, width, brush, inside, 0,
                                                 255);
                reset_fb();
                vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &op);
                uint16_t first[FB_W * FB_H];
                std::memcpy(first, gfb, sizeof(first));
                reset_fb();
                vxpe2d_blit_outline_pal(gfb, FB_W, FB_H, &g_pal, &g_palette, &op);
                int diff = 0;
                for (int i = 0; i < FB_W * FB_H; ++i) {
                    diff += first[i] != gfb[i];
                }
                if (diff != 0) {
                    fail("brush %d width %d inside %d: the two sprite forms differ "
                         "on %d pixels", brush, width, inside, diff);
                }
            }
        }
    }
    checkpoint("the indexed and RGB565 outlines are the same picture");
}

void test_flip_mirrors_the_base_position() {
    /* The flipped draw of a sprite must be the mirror of that same sprite's plain
     * draw - body, ring and untouched backdrop all together. The identity holds
     * because the kernel is symmetric: the reflected draw reads the reflected
     * source pixel at the reflected position and tests the reflected neighbours,
     * which is the same set. It is only true if the core applies the flip to the
     * source lookup and leaves the kernel offsets alone, so it is the gate that
     * catches the transposed-kernel reading, and it needs the off-centre hole in
     * kBlob to bite: a test that only looked at the outer silhouette would pass.
     *
     * Compared against "draw the mirrored art at the same position" this is the
     * stronger claim and the cheaper one - one fixture, no mirrored row arrays. */
    const struct {
        const char* name;
        int fx, fy;
    } flips[] = {{"flip_x", 1, 0}, {"flip_y", 0, 1}, {"flip both", 1, 1}};
    /* The slope pattern in set_shape is not mirror-invariant, and the inside case
     * mixes each pixel's own colour into the ring, so both draws have to be graded
     * with one flat body colour for the framebuffer comparison to be exact. */
    g_flat_colour = 1;
    set_shape(kBlob, kBLOB_H);
    use_565(0);
    use_pal();
    const int dst_x = 16, dst_y = 12;
    /* The mirror axis is the sprite rectangle's centre, not the frame's: both
     * draws land the art at the same dst, so screen x maps to
     * 2*dst_x + (w-1) - x. The drawn window is symmetric about that axis - the
     * sprite rect, inflated by the width on every side in the outside case and
     * unchanged in the inside case - so a partner outside the frame can only be
     * mirrored by a position the draw never touched, which is BACKDROP both
     * ways. */
    const int axis_x = 2 * dst_x + g_w - 1;
    const int axis_y = 2 * dst_y + g_h - 1;
    for (const auto& f : flips) {
        for (int inside = 0; inside <= 1; ++inside) {
            for (int border = 0; border <= 1; ++border) {
                for (int form = 0; form <= 1; ++form) {
                    VxpeOutlineOp op = make_op(dst_x, dst_y, 2, VXPE_OUTLINE_CIRCLE,
                                               inside, border, 255);
                    reset_fb();
                    if (form) {
                        vxpe2d_blit_outline_pal(gfb, FB_W, FB_H, &g_pal, &g_palette,
                                                &op);
                    } else {
                        vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &op);
                    }
                    uint16_t plain[FB_W * FB_H];
                    std::memcpy(plain, gfb, sizeof(plain));

                    op.flip_x = (uint8_t)f.fx;
                    op.flip_y = (uint8_t)f.fy;
                    reset_fb();
                    if (form) {
                        vxpe2d_blit_outline_pal(gfb, FB_W, FB_H, &g_pal, &g_palette,
                                                &op);
                    } else {
                        vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &op);
                    }

                    int diff = 0;
                    for (int y = 0; y < FB_H; ++y) {
                        for (int x = 0; x < FB_W; ++x) {
                            const int mx = f.fx ? (axis_x - x) : x;
                            const int my = f.fy ? (axis_y - y) : y;
                            const bool in_frame =
                                mx >= 0 && mx < FB_W && my >= 0 && my < FB_H;
                            const uint16_t want =
                                in_frame ? plain[my * FB_W + mx] : BACKDROP;
                            if (gfb[y * FB_W + x] == want) {
                                continue;
                            }
                            if (diff < 6) {
                                fail("  %s w2 %s%s %s: (%d,%d) local (%d,%d) mirror "
                                     "(%d,%d): got %04X want %04X",
                                     f.name, inside ? "in" : "out",
                                     border ? "/border" : "", form ? "pal" : "565",
                                     x, y, x - dst_x, y - dst_y, mx, my,
                                     gfb[y * FB_W + x], want);
                            }
                            ++diff;
                        }
                    }
                    if (diff != 0) {
                        fail("%s of the %s w2 %s%s outline is not the mirror of the "
                             "plain draw (%d px)",
                             f.name, form ? "indexed" : "RGB565",
                             inside ? "inside" : "outside",
                             border ? "/border-only" : "", diff);
                    }
                }
            }
        }
    }
    checkpoint("flipping the sprite mirrors its outline");
    g_flat_colour = 0;
}

void test_clip_and_offscreen() {
    set_shape(kBlob, kBLOB_H);
    use_565(0);
    use_pal();
    /* A clip box that covers only the top-left quadrant of the ring: everything
     * outside it stays as the screen had it, including body pixels. */
    VxpeOutlineOp op = make_op(16, 12, 3, VXPE_OUTLINE_SQUARE, 0, 0, 255);
    op.clip_x = 14;
    op.clip_y = 10;
    op.clip_w = 6;
    op.clip_h = 5;
    reset_fb();
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &op);
    int drawn = 0, outside = 0;
    for (int y = 0; y < FB_H; ++y) {
        for (int x = 0; x < FB_W; ++x) {
            const bool in_clip = x >= 14 && x < 20 && y >= 10 && y < 15;
            if (at(x, y) != BACKDROP) {
                if (in_clip) {
                    ++drawn;
                } else {
                    ++outside;
                }
            }
        }
    }
    check(drawn > 0, "a clipped outline draws inside its box");
    check(outside == 0, "and nothing outside it");
    reset_fb();
    vxpe2d_blit_outline_pal(gfb, FB_W, FB_H, &g_pal, &g_palette, &op);
    check(fb_changed() == drawn, "the indexed form clips to the same pixels");

    /* Fully off-screen origins, in both modes, plus a clip box that is off the
     * surface: no write, no crash, guard intact. */
    const struct {
        int dst_x, dst_y, inside;
    } off[] = {{-200, 12, 0}, {16, 300, 0},   {-200, -200, 1},
               {-4000, -4000, 0}, {4000, 4000, 1}};
    for (int i = 0; i < 5; ++i) {
        const VxpeOutlineOp o = make_op(off[i].dst_x, off[i].dst_y, 4,
                                       VXPE_OUTLINE_DIAMOND, off[i].inside, 0, 255);
        reset_fb();
        vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &o);
        if (fb_changed() != 0) {
            fail("offscreen outline case %d drew %d pixels", i, fb_changed());
        }
        if (!guard_clean()) {
            fail("offscreen outline case %d escaped the framebuffer", i);
        }
    }
    VxpeOutlineOp offclip = make_op(16, 12, 4, VXPE_OUTLINE_DIAMOND, 0, 0, 255);
    offclip.clip_x = 60;
    offclip.clip_y = 50;
    offclip.clip_w = 8;
    offclip.clip_h = 8;
    reset_fb();
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &offclip);
    check(fb_changed() == 0, "a clip box off the surface draws nothing");
    offclip.clip_x = -40;
    offclip.clip_y = -40;
    reset_fb();
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &offclip);
    check(fb_changed() == 0, "and a clip box off the other corner too");
    checkpoint("the outline clips and rejects offscreen draws");
}

/* --------------------------------------------------------------------- shadow */

void test_shadow_of_one_pixel() {
    set_shape(kDot, kDOT_H);
    use_565(0);
    const struct {
        int dx, dy;
    } offsets[] = {{2, 1}, {-3, 0}, {0, -4}, {5, 5}, {-2, 3}};
    for (const auto& o : offsets) {
        reset_fb();
        const VxpeShadowOp op = make_shadow(20, 16, o.dx, o.dy, 255);
        vxpe2d_blit_shadow565(gfb, FB_W, FB_H, &g_sprite, &op);
        int touched = fb_changed();
        if (touched != 1) {
            /* The body pixel is drawn by the sprite's own blit, never here, and
             * the pixel under the shadow is erased: one cell is the whole picture
             * a single pixel can cast, so anything else means the erase or the
             * window is wrong. */
            fail("a single pixel with offset (%d,%d) painted %d pixels, want 1",
                 o.dx, o.dy, touched);
        }
        if (at(20, 16) != BACKDROP) {
            fail("the shadow blit drew the body pixel itself");
        }
        if (at(20 + o.dx, 16 + o.dy) != SHADOW) {
            fail("no shadow at the offset (%d,%d)", o.dx, o.dy);
        }
        if (!guard_clean()) {
            fail("offset (%d,%d) escaped the framebuffer", o.dx, o.dy);
        }
    }
    checkpoint("one pixel casts exactly one shadow pixel");

    /* Erase under the body: with a 2x1 sprite and offset (1,0), the shadow of the
     * left pixel lands on the right one and must not show through it. */
    const char* bar[] = {"##"};
    set_shape(bar, 1);
    use_565(0);
    reset_fb();
    const VxpeShadowOp op = make_shadow(20, 16, 1, 0, 255);
    vxpe2d_blit_shadow565(gfb, FB_W, FB_H, &g_sprite, &op);
    check(at(20, 16) == BACKDROP, "the shadow does not land on the body's own pixel");
    check(at(21, 16) == BACKDROP, "the second body pixel erases it too");
    check(at(22, 16) == SHADOW, "and the shadow only appears past the shape");
    check(fb_changed() == 1, "so a 2x1 bar at offset 1 casts one shadow pixel");
}

void test_shadow_reads_shape_not_colour() {
    set_shape(kBlob, kBLOB_H);
    use_565(0);
    use_pal();
    const VxpeShadowOp op = make_shadow(16, 12, 2, -3, 255);
    reset_fb();
    vxpe2d_blit_shadow565(gfb, FB_W, FB_H, &g_sprite, &op);
    int shadow = 0, cast = 0, other = 0;
    int first_x = 0, first_y = 0, first_at = 0;
    for (int y = 0; y < FB_H; ++y) {
        for (int x = 0; x < FB_W; ++x) {
            const int lx = x - op.dst_x;
            const int ly = y - op.dst_y;
            const bool want = ref_shadow(lx, ly, op.dx, op.dy);
            const uint16_t v = at(x, y);
            if (want) {
                ++cast;
            }
            if (want != (v == SHADOW)) {
                if (other == 0) {
                    first_x = x;
                    first_y = y;
                    first_at = (v == SHADOW) ? 1 : (v == BACKDROP ? 0 : 2);
                }
                ++other;
            }
            if (v == SHADOW) {
                ++shadow;
            }
        }
    }
    if (other != 0) {
        fail("the shadow disagrees with the transcription on %d cells, first at "
             "(%d,%d) local (%d,%d) holding %s", other, first_x, first_y,
             first_x - op.dst_x, first_y - op.dst_y,
             first_at == 0 ? "backdrop" : (first_at == 1 ? "shadow" : "a colour"));
    } else {
        check(shadow == cast && cast > 0,
              "the shadow covers the shifted silhouette minus the body, exactly");
    }
    int body_pixels = 0;
    for (int y = 0; y < FB_H; ++y) {
        for (int x = 0; x < FB_W; ++x) {
            if (at(x, y) != BACKDROP && at(x, y) != SHADOW) {
                ++body_pixels;
            }
        }
    }
    check(body_pixels == 0, "a shadow-only blit never paints the body colour");

    reset_fb();
    vxpe2d_blit_shadow_pal(gfb, FB_W, FB_H, &g_pal, &g_palette, &op);
    int disagree = 0;
    for (int y = 0; y < FB_H; ++y) {
        for (int x = 0; x < FB_W; ++x) {
            const int lx = x - op.dst_x;
            const int ly = y - op.dst_y;
            const bool want = ref_shadow(lx, ly, op.dx, op.dy);
            if ((at(x, y) == SHADOW) != want) {
                ++disagree;
            }
        }
    }
    check(disagree == 0, "the indexed shadow is the same silhouette");
}

void test_shadow_defaults_and_coverage() {
    /* vec4(0.08, 0.08, 0.08, 0.63): 0.08 * 255 = 20.4 -> 20 per channel, which
     * the core's truncating packer holds as r5 2, g6 5, b5 2, and 0.63 * 255 =
     * 160.65 -> 161. Widened back to eight bits the channels are (16, 20, 16):
     * RGB565 cannot keep 20 in a 5-bit field, and that gap is the point. */
    check(VXPE_SHADOW_DEFAULT_COLOR565 == 0x10A2u, "the default colour is 0x10A2");
    check((VXPE_SHADOW_DEFAULT_COLOR565 >> 11) == 2u, "with red field 2");
    check(((VXPE_SHADOW_DEFAULT_COLOR565 >> 5) & 63u) == 5u, "green 5");
    check((VXPE_SHADOW_DEFAULT_COLOR565 & 31u) == 2u, "blue 2");
    check(((VXPE_SHADOW_DEFAULT_COLOR565 >> 11) * 255 + 15) / 31 == 16,
          "which widens to 16, not the 20 the editor asked for");
    check(VXPE_SHADOW_DEFAULT_ALPHA == 161u, "the default coverage is 161");
    check(VXPE_SHADOW_DEFAULT_DX == 5 && VXPE_SHADOW_DEFAULT_DY == 5,
          "and the default offset is (5, 5)");

    set_shape(kBlob, kBLOB_H);
    use_565(0);
    VxpeShadowOp op = make_shadow(16, 12, 2, 2, 0);
    reset_fb();
    vxpe2d_blit_shadow565(gfb, FB_W, FB_H, &g_sprite, &op);
    check(fb_changed() == 0, "coverage 0 casts no shadow at all");

    op = make_shadow(16, 12, 2, 2, 161);
    op.color565 = VXPE_SHADOW_DEFAULT_COLOR565;
    const uint16_t want = vxpe_blend_cover565(BACKDROP, VXPE_SHADOW_DEFAULT_COLOR565,
                                              VXPE_BLEND_ALPHA, 161);
    reset_fb();
    vxpe2d_blit_shadow565(gfb, FB_W, FB_H, &g_sprite, &op);
    int half_step = 0, wrong = 0, cast = 0;
    for (int y = 0; y < FB_H; ++y) {
        for (int x = 0; x < FB_W; ++x) {
            const int lx = x - op.dst_x;
            const int ly = y - op.dst_y;
            if (!ref_shadow(lx, ly, op.dx, op.dy)) {
                continue;
            }
            ++cast;
            if (at(x, y) == want) {
                ++half_step;
            } else {
                ++wrong;
            }
        }
    }
    check(wrong == 0, "the default coverage blends the default colour everywhere");
    check(half_step == cast && cast > 0, "on every cell of the shifted silhouette");
    check(want != BACKDROP && want != VXPE_SHADOW_DEFAULT_COLOR565,
          "and the mid coverage is a genuine in-between");
}

void test_shadow_flips_and_clips() {
    set_shape(kBlob, kBLOB_H);
    use_565(0);
    /* A fixed light source: the shadow of a mirrored sprite still falls the same
     * way on screen, because the flip mirrors the silhouette, not the offset. The
     * mirrored-fixture construction below is what pins that. */
    reset_fb();
    VxpeShadowOp op = make_shadow(16, 12, 3, 2, 255);
    op.flip_x = 1;
    vxpe2d_blit_shadow565(gfb, FB_W, FB_H, &g_sprite, &op);
    uint16_t flipped[FB_W * FB_H];
    std::memcpy(flipped, gfb, sizeof(flipped));

    char rows[kBLOB_H][MAX_DIM + 1];
    const char* mirrored[kBLOB_H];
    for (int y = 0; y < kBLOB_H; ++y) {
        const int len = (int)std::strlen(kBlob[y]);
        for (int x = 0; x < len; ++x) {
            rows[y][x] = kBlob[y][len - 1 - x];
        }
        rows[y][len] = '\0';
        mirrored[y] = rows[y];
    }
    set_shape(mirrored, kBLOB_H);
    use_565(0);
    reset_fb();
    const VxpeShadowOp plain = make_shadow(16, 12, 3, 2, 255);
    vxpe2d_blit_shadow565(gfb, FB_W, FB_H, &g_sprite, &plain);
    int diff = 0;
    for (int i = 0; i < FB_W * FB_H; ++i) {
        diff += flipped[i] != gfb[i];
    }
    check(diff == 0, "a flipped shadow equals the mirrored art's shadow");

    set_shape(kBlob, kBLOB_H);
    use_565(0);
    use_pal();
    VxpeShadowOp clip = make_shadow(16, 12, 4, 4, 255);
    clip.clip_x = 22;
    clip.clip_y = 18;
    clip.clip_w = 3;
    clip.clip_h = 3;
    reset_fb();
    vxpe2d_blit_shadow565(gfb, FB_W, FB_H, &g_sprite, &clip);
    int drawn = 0, outside = 0;
    for (int y = 0; y < FB_H; ++y) {
        for (int x = 0; x < FB_W; ++x) {
            if (at(x, y) != BACKDROP) {
                if (x >= 22 && x < 25 && y >= 18 && y < 21) {
                    ++drawn;
                } else {
                    ++outside;
                }
            }
        }
    }
    check(drawn > 0, "a clipped shadow draws inside its box");
    check(outside == 0, "and nowhere else");

    reset_fb();
    vxpe2d_blit_shadow_pal(gfb, FB_W, FB_H, &g_pal, &g_palette, &clip);
    int pal_drawn = 0;
    for (int y = 0; y < FB_H; ++y) {
        for (int x = 0; x < FB_W; ++x) {
            if (at(x, y) != BACKDROP) {
                ++pal_drawn;
            }
        }
    }
    check(pal_drawn == drawn, "the indexed shadow clips to the same pixels");

    /* Offscreen: the window is the shifted rectangle, and a negative origin plus
     * an offset must not overflow into a positive bound. */
    const struct {
        int dst_x, dst_y, dx, dy;
    } far[] = {{-4000, -4000, 5, 5}, {FB_W + 100, 4, -5, -5}, {4, 4, 4000, 4000},
               {-200, 12, 0, 0}, {16, 300, 0, 0}};
    for (int i = 0; i < 5; ++i) {
        reset_fb();
        const VxpeShadowOp o = make_shadow(far[i].dst_x, far[i].dst_y, far[i].dx,
                                           far[i].dy, 255);
        vxpe2d_blit_shadow565(gfb, FB_W, FB_H, &g_sprite, &o);
        if (fb_changed() != 0) {
            fail("offscreen shadow case %d painted %d pixels", i, fb_changed());
        }
        if (!guard_clean()) {
            fail("offscreen shadow case %d escaped the framebuffer", i);
        }
    }
    checkpoint("offscreen and huge-offset shadows draw nothing");
}

/* ----------------------------------------------------------------- bad input */

void test_bad_arguments() {
    set_shape(kBlob, kBLOB_H);
    use_565(0);
    use_pal();
    const VxpeOutlineOp op = make_op(16, 12, 2, 0, 0, 0, 255);
    const VxpeShadowOp sop = make_shadow(16, 12, 2, 2, 255);
    reset_fb();
    vxpe2d_blit_outline565(nullptr, FB_W, FB_H, &g_sprite, &op);
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, nullptr, &op);
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, nullptr);
    vxpe2d_blit_outline_pal(gfb, FB_W, FB_H, nullptr, &g_palette, &op);
    vxpe2d_blit_outline_pal(gfb, FB_W, FB_H, &g_pal, nullptr, &op);
    vxpe2d_blit_outline_pal(nullptr, FB_W, FB_H, &g_pal, &g_palette, &op);
    vxpe2d_blit_shadow565(nullptr, FB_W, FB_H, &g_sprite, &sop);
    vxpe2d_blit_shadow565(gfb, FB_W, FB_H, nullptr, &sop);
    vxpe2d_blit_shadow565(gfb, FB_W, FB_H, &g_sprite, nullptr);
    vxpe2d_blit_shadow_pal(gfb, FB_W, FB_H, nullptr, &g_palette, &sop);
    vxpe2d_blit_shadow_pal(gfb, FB_W, FB_H, &g_pal, nullptr, &sop);
    check(fb_changed() == 0, "null arguments draw nothing rather than crash");

    /* Degenerate surfaces and sprites. */
    const int bad_dims[][2] = {{0, FB_H}, {FB_W, 0}, {-1, FB_H}, {FB_W, -5}};
    for (const auto& d : bad_dims) {
        reset_fb();
        vxpe2d_blit_outline565(gfb, d[0], d[1], &g_sprite, &op);
        vxpe2d_blit_shadow565(gfb, d[0], d[1], &g_sprite, &sop);
        vxpe2d_blit_outline_pal(gfb, d[0], d[1], &g_pal, &g_palette, &op);
        vxpe2d_blit_shadow_pal(gfb, d[0], d[1], &g_pal, &g_palette, &sop);
    }
    check(fb_changed() == 0 && guard_clean(),
          "a zero or negative sized framebuffer is refused");

    VxpeSprite565 no_pixels = g_sprite;
    no_pixels.pixels = nullptr;
    VxpeSpritePal no_index = g_pal;
    no_index.index = nullptr;
    reset_fb();
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &no_pixels, &op);
    vxpe2d_blit_shadow565(gfb, FB_W, FB_H, &no_pixels, &sop);
    vxpe2d_blit_outline_pal(gfb, FB_W, FB_H, &no_index, &g_palette, &op);
    vxpe2d_blit_shadow_pal(gfb, FB_W, FB_H, &no_index, &g_palette, &sop);
    VxpeSprite565 zero_size = g_sprite;
    zero_size.width = 0;
    zero_size.height = 0;
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &zero_size, &op);
    vxpe2d_blit_shadow565(gfb, FB_W, FB_H, &zero_size, &sop);
    check(fb_changed() == 0 && guard_clean(),
          "a sprite with no pixels or no size draws nothing");

    /* A stride wider than the plane: the pixels are laid out on the stride, so
     * the outline has to read them there too or every row shifts. */
    set_shape(kFull, kFULL_H);
    use_565(0);
    static uint16_t padded[8 * 16];
    for (int y = 0; y < kFULL_H; ++y) {
        for (int x = 0; x < kFULL_H; ++x) {
            padded[y * 8 + x] = g_pixels[y][x];
        }
    }
    VxpeSprite565 strided = g_sprite;
    strided.pixels = &padded[0];
    strided.stride = 8;
    reset_fb();
    const VxpeOutlineOp plain = make_op(20, 16, 1, VXPE_OUTLINE_DIAMOND, 0, 0, 255);
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &strided, &plain);
    int stride_drawn = fb_changed();
    use_565(0);
    reset_fb();
    vxpe2d_blit_outline565(gfb, FB_W, FB_H, &g_sprite, &plain);
    check(stride_drawn == fb_changed(),
          "a stride wider than the plane draws the same picture");
}

} /* namespace */

int main() {
    test_kernel_laws();
    test_kernel_golden_tables();
    test_kernel_rejects();
    test_ring_of_one_pixel();
    test_void_starts_no_ring();
    test_width_zero_and_border_only();
    test_a_hole_gets_a_ring();
    test_coverage_agrees_with_the_blit();
    test_alpha_of_the_ring();
    test_differential();
    test_both_forms_agree();
    test_flip_mirrors_the_base_position();
    test_clip_and_offscreen();
    test_shadow_of_one_pixel();
    test_shadow_reads_shape_not_colour();
    test_shadow_defaults_and_coverage();
    test_shadow_flips_and_clips();
    test_bad_arguments();
    if (g_failures == 0) {
        std::printf("PASS_ALL vxpe_outline2d_regression\n");
        return 0;
    }
    std::printf("FAILURES %d\n", g_failures);
    return 1;
}
