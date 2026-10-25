/*
 * C99 gate for VxpOutline2D.
 *
 * Compiled as C99, not C++: the default C game template includes
 * graphics/VxpOutline2D.h, puts a VxpeOutlineOp on the stack and fills it field by
 * field before every hero blit. make_op_positional() names all fourteen fields in
 * declaration order, so a header that stops parsing as C, a struct that only
 * assembles under a C++ initialiser, or a field inserted in the middle and silently
 * turning the clip box into the alpha field fails here instead of in someone's
 * release build. The offsetof checks pin the same contract as numbers:
 * sizeof(VxpeOutlineOp) is 22 and clip_x sits at 14, so a widened field is caught
 * even when the order survives.
 *
 * The expectations are a second transcription, deliberately written as different
 * arithmetic from the C++ regression so the two gates can disagree:
 *
 *   - the circle brush is checked by the exact rational identity the header claims -
 *     floor(sqrt(n + 0.25)) is k iff 4*k*k <= 4*n+1 < 4*(k+1)*(k+1) - which uses
 *     neither a float sqrt nor the core's restoring digit-pair loop, and against
 *     hand-evaluated rows of OutlineInline.gdshaderinc:19-24;
 *   - the kernel sample totals are closed forms - (2w+1)^2 for the square,
 *     2w^2+2w+1 for the diamond - and hand sums for the circle (9, 21, 37, 69, 349 at
 *     widths 1, 2, 3, 4, 10), which is what makes the 441-sample worst case in the
 *     header a measured number rather than a guess;
 *   - the neighbour test is a COUNT over the kernel window (opaque samples against
 *     total samples) rather than the core's early-exit scan, so "stops at the first
 *     contrary pixel" and "finds all of them" are two different pieces of code;
 *   - the composite is rebased to (backdrop << 8) + (source - backdrop) * coverage +
 *     128 >> 8 instead of the core's two-product weighted sum - equal for every
 *     in-range field, written so a coverage that rounded the other way would show;
 *   - the mask is rebuilt here with / and % on the bit index, which is the core's
 *     shift form restated, and indexed by the sprite's width while the pixel plane is
 *     indexed by its stride - the one place a padded plane is easy to get wrong;
 *   - the moat of a solid sprite and the ring of one pixel are counted laws (w*h +
 *     2*(w+h) drawn cells at diamond width 1; kernel samples minus one) and the
 *     shadow's paint count is a third formulation read straight off the art strings
 *     rather than off the grid, hand-totalled to eight for a one-pixel shift.
 *
 * Failure codes stay under 256 and identify the LAW, not the arm: a git-bash `$?`
 * masks the exit status to eight bits, and thirty brush-and-width settings times
 * seven laws each do not fit in a byte even if they did not collide with the next
 * section. So the sweeping loops write their setting into g_ctx and o_finish()
 * prints "FAIL code=NN ctx=MM" on stderr, which ctest captures per test. The map:
 *
 *   1..23   the struct surface and the fixture's own discriminating power
 *   30..42  the kernel laws, ctx = brush * 16 + width, or the golden-table index
 *   44..49  init()'s rejections, ctx = the index into the bad-values table
 *   50..52  the RGB565 differential, ctx = ((brush*5 + width)*2 + inside)*4
 *           + border*2 + alpha arm   (51 = guard band, 52 = init refused)
 *   55..57  the indexed differential, same ctx
 *   60      the two forms disagree, ctx = the arm
 *   65..69  the flip identity, ctx = arm * 2 + form
 *   70..79  width 0 and the coverage laws
 *   80..86  one pixel dilated, ctx = brush * 8 + width index
 *   90..99  a solid sprite's moat
 *   100..102 the shadow differential, ctx = (t * 2 + alpha arm) * 2 + form
 *   110..133 the shadow's own three laws, the defaults and its flipped reads
 *   140..146 the indexed-only coverage rules
 *   150..157 positions at and past the frame's edges, ctx = the arm
 *   160..161 the degenerate calls (161 reports the first cell written as ctx)
 *
 * The guard bands matter more here than anywhere else in the suite: the destination
 * rectangle is inflated by the width on all four sides, so an off-by-one in the
 * window walks straight into the sentinel.
 */
#include "graphics/VxpOutline2D.h"

#include "graphics/VxpPalette2D.h"
#include "graphics/VxpRender2D.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define OW 25
#define OH 21
#define OGUARD 64
#define OSENT 0xA5A5u
#define OBACK 0x1234u
#define ORING 0xF81Fu

#define DSTX 8
#define DSTY 10
/* The single-pixel fixture needs the whole 21 x 21 window of the maximum width, so
 * it lands away from the general destination: 12 - 10 >= 0 and 12 + 1 + 10 <= 25,
 * and 10 - 10 == 0 with 10 + 1 + 10 == 21 exactly. That is what makes the ring
 * counts absolute rather than clipped. */
#define ONEX 12
#define ONEY 10

#define SW 6
#define SH 5
/* The pixel and index planes are padded, so the stride differs from the width in
 * every case below and the mask - which the core indexes by width - cannot be
 * satisfied by the same arithmetic by accident. */
#define SPITCH 8

#define OPAD 11
#define OGW (SW + 2 * OPAD)
#define OGH (SH + 2 * OPAD)

/* An art shape asymmetric on both axes: a kernel whose i and j were swapped still
 * produces a plausible ring on a symmetric blob, which is the bug this fixture is
 * here to make impossible. Row 2 holds two interior voids, row 4 ends in one
 * isolated pixel, and no row is a palindrome. Seventeen covered cells. */
static const char* const kArt[SH] = {
    ".##...",
    "#####.",
    "#.#.#.",
    "..###.",
    ".###.#"
};

/* One distinct body colour per covered cell, so a ring or a body pixel that reads
 * the wrong neighbour cannot pass by symmetry. main() asserts they really are all
 * different rather than trusting the formula. */
static uint16_t kBody[SW * SH];

/* The transparent index's colour: if a coverage test ever substituted colour for
 * the index, this would land on screen and nothing else would. */
#define OXPAL 0xFFFFu

uint16_t g_pix[SH * SPITCH];
uint8_t g_idx[SH * SPITCH];
uint8_t g_mask[(SW * SH + 7) / 8];
VxpePalette2D g_pal;
VxpeSprite565 g_s565;
VxpeSpritePal g_spal;

unsigned char g_cov[OGH * OGW];
uint16_t g_col[OGH * OGW];

uint16_t oguarded[OGUARD + OW * OH + OGUARD];
uint16_t* const ofb = oguarded + OGUARD;
uint16_t g_before[OW * OH];
uint16_t g_exp[OW * OH];

/* The arm a sweeping loop was in when its law failed; see the header comment. */
static int g_ctx;

static int o_finish(int code) {
    if (code != 0) {
        /* stdout, because reports/harness_mutation_gate.py reads the first FAIL line
         * out of the run's stdout and records it in mutation.json; the code names the
         * law and this line names the arm that broke. */
        printf("FAIL code=%d ctx=%d\n", code, g_ctx);
        fflush(stdout);
    }
    return code;
}

/* --- small integer helpers, none of them the core's ------------------------- */

static int o_abs(int v) {
    return v < 0 ? -v : v;
}

static void o_channels(uint16_t code, int* r, int* g, int* b) {
    *r = (code >> 11) & 31u;
    *g = (code >> 5) & 63u;
    *b = code & 31u;
}

/* The core's own widening, so a claim about "what the editor asked for" can be
 * read off the 565 code instead of quoted from the shader. */
static int o_widen5(int code) {
    return (code * 255 + 15) / 31;
}

static int o_widen6(int code) {
    return (code * 255 + 31) / 63;
}

/* Source-over, rebased so the arithmetic differs from the core's weighted sum. The
 * two agree for every in-range field because back * (256 - c) + src * c is
 * (back << 8) + (src - back) * c, and the + 128 before the >> 8 is the core's own
 * rounding: at c 0 and 255 this returns the operands outright, which is also what
 * the core's two early returns do. */
static uint16_t o_mix(uint16_t back, uint16_t src, int cov) {
    int br, bg, bb, sr, sg, sb;
    o_channels(back, &br, &bg, &bb);
    o_channels(src, &sr, &sg, &sb);
    return (uint16_t)(
        (((((br << 8) + (sr - br) * cov + 128) >> 8) << 11)
         | ((((bg << 8) + (sg - bg) * cov + 128) >> 8) << 5))
        | (((bb << 8) + (sb - bb) * cov + 128) >> 8));
}

/* The colour the sprite puts on framebuffer cell idx when it is drawn at
 * DSTX,DSTY - or OBACK where the sprite does not reach or the cell is a void. The
 * coverage comes from the art strings, not from the mask, so it is the third
 * reading of the same shape. */
static uint16_t o_body(int idx) {
    const int x = idx % OW;
    const int y = idx / OW;
    const int lx = x - DSTX;
    const int ly = y - DSTY;
    if (lx < 0 || ly < 0 || lx >= SW || ly >= SH) {
        return OBACK;
    }
    if (kArt[ly][lx] != '#') {
        return OBACK;
    }
    return kBody[ly * SW + lx];
}

/* The window law of fx_window, transcribed as min/max pairs rather than the core's
 * clamping chain. A request that ends at or before the surface's near edge, or
 * starts at or past its far edge, leaves left >= right and draws nothing - which is
 * the whole story on offscreen origins. */
static int o_window(int x, int y, int w, int h, int cx, int cy, int cw, int ch,
                    int* x0, int* y0, int* x1, int* y1) {
    int left = x, top = y, right = x + w, bottom = y + h;
    if (w <= 0 || h <= 0) {
        return 0;
    }
    if (cw > 0 && ch > 0) {
        if (cx > left) left = cx;
        if (cy > top) top = cy;
        if (cx + cw < right) right = cx + cw;
        if (cy + ch < bottom) bottom = cy + ch;
    }
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > OW) right = OW;
    if (bottom > OH) bottom = OH;
    if (left >= right || top >= bottom) {
        return 0;
    }
    *x0 = left;
    *y0 = top;
    *x1 = right;
    *y1 = bottom;
    return 1;
}

static int o_guard_dirty(void) {
    int i;
    for (i = 0; i < OGUARD; ++i) {
        if (oguarded[i] != OSENT || oguarded[OGUARD + OW * OH + i] != OSENT) {
            return 1;
        }
    }
    return 0;
}

static void o_fill(uint16_t value) {
    int i;
    for (i = 0; i < OGUARD; ++i) {
        oguarded[i] = OSENT;
        oguarded[OGUARD + OW * OH + i] = OSENT;
    }
    for (i = 0; i < OW * OH; ++i) {
        ofb[i] = value;
    }
    memcpy(g_before, ofb, sizeof(g_before));
}

static int o_changed(void) {
    int i, n = 0;
    for (i = 0; i < OW * OH; ++i) n += ofb[i] != g_before[i];
    return n;
}

static int o_count_covered(void) {
    int i, n = 0;
    for (i = 0; i < SW * SH; ++i) n += kArt[i / SW][i % SW] == '#';
    return n;
}

static void o_build_sprite(void) {
    int x, y, i;
    for (i = 0; i < SW * SH; ++i) {
        /* Three fields moving on three different strides, so a neighbour read off by
         * one row, one column or one field lands on a colour it cannot hide. */
        kBody[i] = (uint16_t)((((i * 13 + 3) & 31) << 11)
                              | (((i * 7 + 1) & 63) << 5)
                              | ((i * 11 + 5) & 31));
    }
    memset(g_pix, 0, sizeof(g_pix));
    memset(g_idx, 0, sizeof(g_idx));
    memset(g_mask, 0, sizeof(g_mask));
    for (y = 0; y < SH; ++y) {
        for (x = 0; x < SW; ++x) {
            const int cell = y * SW + x;
            const int covered = kArt[y][x] == '#';
            g_pix[y * SPITCH + x] = covered ? kBody[cell] : 0x0000u;
            g_idx[y * SPITCH + x] = covered ? (uint8_t)(cell + 1) : 0u;
            if (covered) {
                const int byte = cell / 8;
                const int shift = 7 - (cell % 8);
                g_mask[byte] = (uint8_t)(g_mask[byte] | (1u << shift));
            }
        }
    }
    memset(&g_pal, 0, sizeof(g_pal));
    g_pal.color[0] = OXPAL;
    for (i = 0; i < SW * SH; ++i) {
        g_pal.color[i + 1] = kBody[i];
    }
    g_pal.count = (uint8_t)(SW * SH + 1);

    memset(&g_s565, 0, sizeof(g_s565));
    g_s565.pixels = g_pix;
    g_s565.mask = g_mask;
    g_s565.width = SW;
    g_s565.height = SH;
    g_s565.stride = SPITCH;
    g_s565.opaque = 0;

    memset(&g_spal, 0, sizeof(g_spal));
    g_spal.index = g_idx;
    g_spal.mask = NULL;
    g_spal.width = SW;
    g_spal.height = SH;
    g_spal.stride = SPITCH;
    g_spal.transparent = 0;
}

/* The art as the reference sees it: one padded grid, with the flip folded into the
 * lookup the way the core folds it into its source read, so the reference is the
 * plain algorithm on the art the blit effectively paints. alt_colours reverses the
 * colour assignment - every body colour changes, no coverage does. */
static void o_build_grid(int flip_x, int flip_y, int alt_colours, int from_pal) {
    int x, y;
    memset(g_cov, 0, sizeof(g_cov));
    memset(g_col, 0, sizeof(g_col));
    for (y = 0; y < SH; ++y) {
        for (x = 0; x < SW; ++x) {
            const int sx = flip_x ? (SW - 1 - x) : x;
            const int sy = flip_y ? (SH - 1 - y) : y;
            const int cell = sy * SW + sx;
            const int at = (y + OPAD) * OGW + (x + OPAD);
            if (from_pal) {
                g_cov[at] = (unsigned char)(g_idx[sy * SPITCH + sx] != 0u);
            } else {
                g_cov[at] = (unsigned char)
                    ((g_mask[cell / 8] & (1u << (7 - (cell % 8)))) != 0);
            }
            g_col[at] = kBody[alt_colours ? (SW * SH - 1 - cell) : cell];
        }
    }
}

/* --- the reference ---------------------------------------------------------- */

/* Paint = the body says inside AND the window is contrary, where contrary is counted
 * rather than scanned: at inside 0 any opaque sample, at inside 1 any empty one. Out
 * of bounds is empty in both directions, which is why the inside ring eats in along
 * the sprite's own border while the outside ring never wraps past it. */
static int o_ref_paints(const unsigned char* cov, int lx, int ly, int inside,
                        const VxpeOutlineKernel* k) {
    int opaque = 0, total = 0, r, j;
    if (lx < -OPAD || ly < -OPAD || lx >= SW + OPAD || ly >= SH + OPAD) {
        return 0; /* outside the grid this gate can describe; the sweep never gets here */
    }
    if (cov[(ly + OPAD) * OGW + (lx + OPAD)] != (unsigned char)inside) {
        return 0;
    }
    for (r = 0; r < k->rows; ++r) {
        const int half = k->half[r];
        const int ny = ly + (r - k->radius);
        for (j = -half; j <= half; ++j) {
            const int nx = lx + j;
            if (nx >= 0 && nx < SW && ny >= 0 && ny < SH) {
                opaque += cov[(ny + OPAD) * OGW + (nx + OPAD)];
            }
            ++total;
        }
    }
    return inside ? (opaque < total) : (opaque > 0);
}

static void o_ref_outline(const unsigned char* cov, const uint16_t* col,
                          const VxpeOutlineKernel* k, int inside, int border_only,
                          uint16_t ring, int alpha, int dst_x, int dst_y,
                          int sw, int clip_x, int clip_y, int clip_w, int clip_h) {
    const int inflate = inside ? 0 : k->width;
    int x0, y0, x1, y1, py, px;
    memcpy(g_exp, g_before, sizeof(g_exp));
    if (!o_window(dst_x - inflate, dst_y - inflate, sw + 2 * inflate,
                  SH + 2 * inflate, clip_x, clip_y, clip_w, clip_h,
                  &x0, &y0, &x1, &y1)) {
        return;
    }
    for (py = y0; py < y1; ++py) {
        for (px = x0; px < x1; ++px) {
            const int lx = px - dst_x;
            const int ly = py - dst_y;
            const int at = (ly + OPAD) * OGW + (lx + OPAD);
            if (o_ref_paints(cov, lx, ly, inside, k)) {
                g_exp[py * OW + px] = inside
                    ? o_mix(col[at], ring, alpha)
                    : o_mix(g_before[py * OW + px], ring, alpha);
            } else if (cov[at] && !border_only) {
                g_exp[py * OW + px] = col[at];
            }
        }
    }
}

/* The shifted silhouette with the body's own coverage subtracted - which is the
 * erasure at DropShadow.gdshaderinc:17, and the reason a shadow-only blit leaves the
 * sprite's pixels exactly as the screen had them. */
static void o_ref_shadow(const unsigned char* cov, uint16_t ring, int alpha,
                         int dst_x, int dst_y, int dx, int dy, int sw,
                         int clip_x, int clip_y, int clip_w, int clip_h) {
    int x0, y0, x1, y1, py, px;
    memcpy(g_exp, g_before, sizeof(g_exp));
    if (!o_window(dst_x + dx, dst_y + dy, sw, SH, clip_x, clip_y, clip_w, clip_h,
                  &x0, &y0, &x1, &y1)) {
        return;
    }
    for (py = y0; py < y1; ++py) {
        for (px = x0; px < x1; ++px) {
            const int bx = px - dst_x, by = py - dst_y;
            const int sx = bx - dx, sy = by - dy;
            if (sx < 0 || sy < 0 || sx >= sw || sy >= SH) {
                continue;
            }
            if (!cov[(sy + OPAD) * OGW + (sx + OPAD)]) {
                continue;
            }
            if (bx >= 0 && by >= 0 && bx < sw && by < SH
                && cov[(by + OPAD) * OGW + (bx + OPAD)]) {
                continue;
            }
            g_exp[py * OW + px] = o_mix(g_before[py * OW + px], ring, alpha);
        }
    }
}

static VxpeOutlineOp make_op(int dst_x, int dst_y, int width, int brush,
                             int inside, int border_only, int alpha) {
    VxpeOutlineOp op;
    memset(&op, 0, sizeof(op));
    op.dst_x = (int16_t)dst_x;
    op.dst_y = (int16_t)dst_y;
    op.color565 = ORING;
    op.width = (uint8_t)width;
    op.brush = (uint8_t)brush;
    op.inside = (uint8_t)inside;
    op.border_only = (uint8_t)border_only;
    op.alpha = (uint8_t)alpha;
    return op;
}

/* Every field named, in declaration order. The fourteen initialisers are the
 * contract: add a field to the middle of VxpeOutlineOp and the clip box silently
 * becomes the alpha field, and the reads below see it. */
static VxpeOutlineOp make_op_positional(void) {
    VxpeOutlineOp op = {
        3,                    /* dst_x       */
        4,                    /* dst_y       */
        0x8410u,              /* color565    */
        2,                    /* width       */
        VXPE_OUTLINE_CIRCLE,  /* brush       */
        1,                    /* inside      */
        1,                    /* border_only */
        200,                  /* alpha       */
        1,                    /* flip_x      */
        0,                    /* flip_y      */
        1,                    /* clip_x      */
        2,                    /* clip_y      */
        3,                    /* clip_w      */
        4                     /* clip_h      */
    };
    return op;
}

static VxpeShadowOp make_shadow(int dst_x, int dst_y, int dx, int dy, int alpha) {
    VxpeShadowOp op;
    memset(&op, 0, sizeof(op));
    op.dst_x = (int16_t)dst_x;
    op.dst_y = (int16_t)dst_y;
    op.dx = (int16_t)dx;
    op.dy = (int16_t)dy;
    op.color565 = ORING;
    op.alpha = (uint8_t)alpha;
    return op;
}

/* --- sections --------------------------------------------------------------- */

/* The three brush laws, the two closed-form totals and the kernel bookkeeping over
 * the whole range the uniform allows. */
static int o_kernel_laws(void) {
    static const int circle_widths[5] = {1, 2, 3, 4, 10};
    static const int circle_totals[5] = {9, 21, 37, 69, 349};
    static const int8_t gold_circle_10[21] = {
        3, 5, 6, 7, 8, 9, 9, 10, 10, 10, 10, 10, 10, 10, 9, 9, 8, 7, 6, 5, 3
    };
    static const int8_t gold_circle_4[9] = {2, 3, 4, 4, 4, 4, 4, 3, 2};
    static const int8_t gold_diamond_4[9] = {0, 1, 2, 3, 4, 3, 2, 1, 0};
    static const int8_t gold_square_3[7] = {3, 3, 3, 3, 3, 3, 3};
    VxpeOutlineKernel k;
    int brush, width, i, c;

    for (brush = 0; brush <= 2; ++brush) {
        for (width = 0; width <= VXPE_OUTLINE_MAX_WIDTH; ++width) {
            int total = 0;
            g_ctx = brush * 16 + width;
            if (!vxpe_outline_kernel_init(&k, width, brush)) {
                return 30;
            }
            if (k.rows != 2 * width + 1 || k.radius != width) {
                return 31;
            }
            if ((int)k.width != width || (int)k.brush != brush) {
                return 32;
            }
            for (i = 0; i < k.rows; ++i) {
                const int ii = i - width;
                const int h = k.half[i];
                total += 2 * h + 1;
                if (h < 0) return 33;
                if (h > width) return 34;
                if (brush == VXPE_OUTLINE_SQUARE) {
                    if (h != width) return 35;
                } else if (brush == VXPE_OUTLINE_DIAMOND) {
                    if (h != width - o_abs(ii)) return 36;
                } else {
                    /* Both readings of the shader's circle row: the integer square
                     * root of n, and the same k as floor(sqrt(n + 0.25)) proven by
                     * cross multiplication. A float path that rounded n rather than
                     * n + 0.25 fails the second test on exactly the rows where the
                     * two differ, which is why both are here. */
                    const int n = width * width + width - ii * ii;
                    const long four_n_1 = 4L * n + 1;
                    if (h * h > n || (h + 1) * (h + 1) <= n) return 37;
                    if (4L * h * h > four_n_1
                        || 4L * (h + 1) * (h + 1) <= four_n_1) {
                        return 38;
                    }
                }
            }
            if (brush == VXPE_OUTLINE_SQUARE
                && total != (2 * width + 1) * (2 * width + 1)) {
                return 39;
            }
            if (brush == VXPE_OUTLINE_DIAMOND
                && total != 2 * width * width + 2 * width + 1) {
                return 40;
            }
        }
    }
    for (c = 0; c < 5; ++c) {
        int total = 0, j;
        g_ctx = c;
        if (!vxpe_outline_kernel_init(&k, circle_widths[c], VXPE_OUTLINE_CIRCLE)) {
            return 30;
        }
        for (j = 0; j < k.rows; ++j) total += 2 * k.half[j] + 1;
        if (total != circle_totals[c]) return 41;
    }
    /* The four hand-evaluated kernels, emitted from the shader's own rationals and
     * never from the port: the whole table, not a selected cell of it. */
    g_ctx = 10;
    if (!vxpe_outline_kernel_init(&k, 10, VXPE_OUTLINE_CIRCLE)) return 30;
    if (memcmp(k.half, gold_circle_10, 21) != 0) return 42;
    g_ctx = 11;
    if (!vxpe_outline_kernel_init(&k, 4, VXPE_OUTLINE_CIRCLE)) return 30;
    if (memcmp(k.half, gold_circle_4, 9) != 0) return 42;
    g_ctx = 12;
    if (!vxpe_outline_kernel_init(&k, 4, VXPE_OUTLINE_DIAMOND)) return 30;
    if (memcmp(k.half, gold_diamond_4, 9) != 0) return 42;
    g_ctx = 13;
    if (!vxpe_outline_kernel_init(&k, 3, VXPE_OUTLINE_SQUARE)) return 30;
    if (memcmp(k.half, gold_square_3, 7) != 0) return 42;
    /* Width 0 is legal and degenerate: one row, half extent 0, the kernel covering
     * the pixel's own position only - which is why no ring can start. */
    g_ctx = 14;
    if (!vxpe_outline_kernel_init(&k, 0, VXPE_OUTLINE_SQUARE)) return 30;
    if (k.rows != 1 || k.half[0] != 0 || k.radius != 0) return 43;
    return 0;
}

/* init() reports misuse and zeroes the table, so a caller that ignores the return
 * value reads rows == 0 and draws no ring instead of walking an uninitialised
 * kernel. The rejections are every setting the uniform cannot hold, in both
 * directions, and each is followed by a legal call to prove the zeroing did not
 * poison the next init. */
static int o_kernel_rejects(void) {
    static const int bad_w[4] = {-1, 11, 1024, -1024};
    static const int bad_b[4] = {3, 255, -1, 100};
    VxpeOutlineKernel k;
    int i, j;

    for (i = 0; i < 4; ++i) {
        g_ctx = i;
        memset(&k, 0xA5, sizeof(k));
        if (vxpe_outline_kernel_init(&k, bad_w[i], VXPE_OUTLINE_SQUARE)) return 44;
        for (j = 0; j < (int)sizeof(k); ++j) {
            if (((unsigned char*)&k)[j] != 0) return 45;
        }
        g_ctx = 16 + i;
        memset(&k, 0xA5, sizeof(k));
        if (vxpe_outline_kernel_init(&k, 2, bad_b[i])) return 46;
        for (j = 0; j < (int)sizeof(k); ++j) {
            if (((unsigned char*)&k)[j] != 0) return 47;
        }
        if (!vxpe_outline_kernel_init(&k, 1, VXPE_OUTLINE_DIAMOND)) return 48;
    }
    g_ctx = 0;
    if (vxpe_outline_kernel_init(NULL, 2, VXPE_OUTLINE_SQUARE)) return 49;
    return 0;
}

/* The full differential: three brushes, five widths, both modes, both border
 * choices and three coverages, two of them behind a clip box that cuts the ring on
 * two sides. Every cell of the frame is compared, so a ring drawn one pixel out of
 * place, a body pixel the border-only branch forgot to skip, or a composite that
 * rounded the other way all fail here rather than in the picture. */
static int o_diff_565(void) {
    static const int alphas[3] = {255, 64, 0};
    VxpeOutlineKernel k;
    int brush, width, inside, border, aidx;
    for (brush = 0; brush <= 2; ++brush) {
        for (width = 0; width <= 4; ++width) {
            for (inside = 0; inside <= 1; ++inside) {
                const int combo = (brush * 5 + width) * 2 + inside;
                for (border = 0; border <= 1; ++border) {
                    for (aidx = 0; aidx < 3; ++aidx) {
                        VxpeOutlineOp op = make_op(DSTX, DSTY, width, brush,
                                                   inside, border, alphas[aidx]);
                        int i, diff = 0;
                        g_ctx = combo * 4 + border * 2 + aidx;
                        if (aidx != 2) {
                            op.clip_x = 6;
                            op.clip_y = 8;
                            op.clip_w = 7;
                            op.clip_h = 5;
                        }
                        o_build_grid(0, 0, 0, 0);
                        o_fill(OBACK);
                        vxpe2d_blit_outline565(ofb, OW, OH, &g_s565, &op);
                        if (o_guard_dirty()) return 51;
                        if (!vxpe_outline_kernel_init(&k, width, brush)) return 52;
                        o_ref_outline(g_cov, g_col, &k, inside, border, ORING,
                                      alphas[aidx], DSTX, DSTY, SW,
                                      op.clip_x, op.clip_y, op.clip_w, op.clip_h);
                        for (i = 0; i < OW * OH; ++i) diff += ofb[i] != g_exp[i];
                        if (diff) return 50;
                    }
                }
            }
        }
    }
    return 0;
}

static int o_diff_pal(void) {
    static const int alphas[3] = {255, 64, 0};
    VxpeOutlineKernel k;
    int brush, width, inside, border, aidx;
    for (brush = 0; brush <= 2; ++brush) {
        for (width = 0; width <= 4; ++width) {
            for (inside = 0; inside <= 1; ++inside) {
                const int combo = (brush * 5 + width) * 2 + inside;
                for (border = 0; border <= 1; ++border) {
                    for (aidx = 0; aidx < 3; ++aidx) {
                        VxpeOutlineOp op = make_op(DSTX, DSTY, width, brush,
                                                   inside, border, alphas[aidx]);
                        int i, diff = 0;
                        g_ctx = combo * 4 + border * 2 + aidx;
                        if (aidx != 2) {
                            op.clip_x = 7;
                            op.clip_y = 9;
                            op.clip_w = 8;
                            op.clip_h = 4;
                        }
                        o_build_grid(0, 0, 0, 1);
                        o_fill(OBACK);
                        vxpe2d_blit_outline_pal(ofb, OW, OH, &g_spal, &g_pal, &op);
                        if (o_guard_dirty()) return 56;
                        if (!vxpe_outline_kernel_init(&k, width, brush)) return 57;
                        o_ref_outline(g_cov, g_col, &k, inside, border, ORING,
                                      alphas[aidx], DSTX, DSTY, SW,
                                      op.clip_x, op.clip_y, op.clip_w, op.clip_h);
                        for (i = 0; i < OW * OH; ++i) diff += ofb[i] != g_exp[i];
                        if (diff) return 55;
                    }
                }
            }
        }
    }
    return 0;
}

/* One picture, two planes: the indexed blit must put the same colour on the same
 * cell as the RGB565 blit, because both read the same shape and the palette holds
 * the same thirty colours. */
static int o_forms_agree(void) {
    static const int brush[5] = {VXPE_OUTLINE_DIAMOND, VXPE_OUTLINE_CIRCLE,
                                 VXPE_OUTLINE_SQUARE, VXPE_OUTLINE_CIRCLE,
                                 VXPE_OUTLINE_DIAMOND};
    static const int width[5] = {1, 2, 3, 0, 4};
    static const int inside[5] = {0, 1, 0, 0, 1};
    static const int alpha[5] = {64, 255, 64, 255, 191};
    static uint16_t a[OW * OH];
    static uint16_t second[OW * OH];
    int t;
    for (t = 0; t < 5; ++t) {
        const VxpeOutlineOp op = make_op(DSTX, DSTY, width[t], brush[t],
                                         inside[t], 0, alpha[t]);
        int i, diff = 0;
        g_ctx = t;
        memset(a, 0x5A, sizeof(a));
        memset(second, 0x5A, sizeof(second));
        vxpe2d_blit_outline565(a, OW, OH, &g_s565, &op);
        vxpe2d_blit_outline_pal(second, OW, OH, &g_spal, &g_pal, &op);
        for (i = 0; i < OW * OH; ++i) diff += a[i] != second[i];
        if (diff) return 60;
    }
    return 0;
}

/* Flipping the destination mirrors the base lookup and leaves the kernel offsets
 * alone, so the flipped blit is the plain algorithm on the mirrored art. */
static int o_flip(void) {
    static const int fx[4] = {1, 0, 1, 0};
    static const int fy[4] = {0, 1, 1, 0};
    VxpeOutlineKernel k;
    int t;
    if (!vxpe_outline_kernel_init(&k, 2, VXPE_OUTLINE_CIRCLE)) return 65;
    for (t = 0; t < 4; ++t) {
        VxpeOutlineOp op = make_op(DSTX, DSTY, 2, VXPE_OUTLINE_CIRCLE, 0, 0, 255);
        int i, diff = 0;
        op.flip_x = (uint8_t)fx[t];
        op.flip_y = (uint8_t)fy[t];
        g_ctx = t * 2;
        o_build_grid(fx[t], fy[t], 0, 0);
        o_fill(OBACK);
        vxpe2d_blit_outline565(ofb, OW, OH, &g_s565, &op);
        if (o_guard_dirty()) return 66;
        o_ref_outline(g_cov, g_col, &k, 0, 0, ORING, 255, DSTX, DSTY, SW, 0, 0, 0, 0);
        for (i = 0; i < OW * OH; ++i) diff += ofb[i] != g_exp[i];
        if (diff) return 67;
        /* And the indexed plane, where the wrong source row shows up as the wrong
         * colour rather than as the wrong cell - so this arm also uses the inside
         * mode, whose ring mixes the body's own colour. */
        g_ctx = t * 2 + 1;
        op.inside = 1;
        o_build_grid(fx[t], fy[t], 0, 1);
        o_fill(OBACK);
        vxpe2d_blit_outline_pal(ofb, OW, OH, &g_spal, &g_pal, &op);
        if (o_guard_dirty()) return 68;
        o_ref_outline(g_cov, g_col, &k, 1, 0, ORING, 255, DSTX, DSTY, SW, 0, 0, 0, 0);
        for (i = 0, diff = 0; i < OW * OH; ++i) diff += ofb[i] != g_exp[i];
        if (diff) return 69;
    }
    return 0;
}

/* Fact 3: width 0 draws no ring in either mode, and with keep_border_only it draws
 * nothing at all - an invisible sprite, which is what the shader's line 63-64 branch
 * really produces rather than a no-op. */
static int o_width_zero(void) {
    const int covered = o_count_covered();
    VxpeOutlineOp op;

    op = make_op(DSTX, DSTY, 0, VXPE_OUTLINE_SQUARE, 0, 0, 255);
    o_fill(OBACK);
    vxpe2d_blit_outline565(ofb, OW, OH, &g_s565, &op);
    if (o_guard_dirty()) return 70;
    if (o_changed() != covered) return 71;
    op.border_only = 1;
    o_fill(OBACK);
    vxpe2d_blit_outline565(ofb, OW, OH, &g_s565, &op);
    if (o_changed() != 0) return 72;
    /* Inside mode at width 0 is the same story on the shape's own pixels: the kernel
     * holds only the pixel itself, so the paint test contradicts the body test and
     * only the body lands. */
    op = make_op(DSTX, DSTY, 0, VXPE_OUTLINE_DIAMOND, 1, 0, 255);
    o_fill(OBACK);
    vxpe2d_blit_outline565(ofb, OW, OH, &g_s565, &op);
    if (o_changed() != covered) return 73;
    op.border_only = 1;
    o_fill(OBACK);
    vxpe2d_blit_outline565(ofb, OW, OH, &g_s565, &op);
    if (o_changed() != 0) return 74;
    /* A coverage of 0 makes the ring nothing on an opaque target, but the body still
     * draws: coverage belongs to the ring, not to the sprite. */
    op = make_op(DSTX, DSTY, 2, VXPE_OUTLINE_CIRCLE, 0, 0, 0);
    o_fill(OBACK);
    vxpe2d_blit_outline565(ofb, OW, OH, &g_s565, &op);
    if (o_changed() != covered) return 75;
    /* And a coverage of 255 lands the ring colour outright rather than a mix - the
     * two early returns in the core's composite, seen from the other side. Then the
     * picture has to be made of exactly three kinds of cell: untouched backdrop, the
     * flat ring, or a body colour. A ring pixel that read the wrong neighbour, or a
     * body pixel painted with the ring, is the case this counts. */
    op = make_op(DSTX, DSTY, 2, VXPE_OUTLINE_CIRCLE, 0, 0, 255);
    o_fill(OBACK);
    vxpe2d_blit_outline565(ofb, OW, OH, &g_s565, &op);
    {
        int ring_cells = 0, i;
        for (i = 0; i < OW * OH; ++i) {
            if (ofb[i] == ORING) {
                ++ring_cells;
            } else if (ofb[i] != o_body(i)) {
                return 76;
            }
        }
        if (ring_cells == 0) return 77;
        /* Nothing at partial coverage may land on the flat ring colour: 64 of 255 on
         * the backdrop mixes a third colour, which is the pixel-art reason the core
         * uses its own rounding rather than a shift. */
        op.alpha = 64;
        o_fill(OBACK);
        vxpe2d_blit_outline565(ofb, OW, OH, &g_s565, &op);
        for (i = 0; i < OW * OH; ++i) {
            if (ofb[i] == ORING) return 78;
        }
    }
    return 0;
}

/* One covered pixel, dilated. The ring is the kernel minus its centre, so the counts
 * are the closed forms above less one - and the diagonal cells are painted by the
 * square and the circle but not by the diamond, which is the whole reason the editor
 * has three brushes. */
static int o_ring_of_one_pixel(void) {
    static const int widths[4] = {1, 2, 3, 10};
    /* Kernel samples less the centre. The diamond row is the closed form
     * 2w^2 + 2w + 1 less one, so w 3 is 25 - 1 = 24, not the circle's 21 at w 2;
     * the two tables disagreeing by one cell at neighbouring widths is the trap. */
    static const int square_ring[4] = {8, 24, 48, 440};
    static const int diamond_ring[4] = {4, 12, 24, 220};
    static const int circle_ring[4] = {8, 20, 36, 348};
    static uint16_t one_pix[SPITCH];
    static uint8_t one_mask[1] = {0x80u};
    static uint8_t one_idx[SPITCH] = {1u};
    VxpeSprite565 s;
    VxpeSpritePal sp;
    VxpePalette2D pal;
    VxpeOutlineOp op;
    int brush, w, i;

    memset(one_pix, 0, sizeof(one_pix));
    one_pix[0] = 0x0841u;
    memset(&s, 0, sizeof(s));
    s.pixels = one_pix;
    s.mask = one_mask;
    s.width = 1;
    s.height = 1;
    s.stride = SPITCH;
    memset(&sp, 0, sizeof(sp));
    sp.index = one_idx;
    sp.width = 1;
    sp.height = 1;
    sp.stride = SPITCH;
    memset(&pal, 0, sizeof(pal));
    pal.color[0] = OXPAL;
    pal.color[1] = 0x0841u;
    pal.count = 2;

    for (w = 0; w < 4; ++w) {
        for (brush = 0; brush <= 2; ++brush) {
            const int want = brush == VXPE_OUTLINE_SQUARE ? square_ring[w]
                         : brush == VXPE_OUTLINE_DIAMOND ? diamond_ring[w]
                                                          : circle_ring[w];
            g_ctx = brush * 8 + w;
            /* The closed form re-derived from the same arithmetic, so a table typed
             * wrong in two places at once is still caught by the third. */
            if (brush == VXPE_OUTLINE_SQUARE
                && want != (2 * widths[w] + 1) * (2 * widths[w] + 1) - 1) {
                return 80;
            }
            if (brush == VXPE_OUTLINE_DIAMOND
                && want != 2 * widths[w] * widths[w] + 2 * widths[w]) {
                return 80;
            }
            op = make_op(ONEX, ONEY, widths[w], brush, 0, 0, 255);
            o_fill(OBACK);
            vxpe2d_blit_outline565(ofb, OW, OH, &s, &op);
            if (o_guard_dirty()) return 81;
            /* Body plus ring: the centre is drawn too, and it is not in `want`. */
            if (o_changed() != want + 1) return 82;
            /* Border-only drops the centre and keeps the ring, so every painted cell
             * carries the ring colour and none of them the body's. */
            op.border_only = 1;
            o_fill(OBACK);
            vxpe2d_blit_outline565(ofb, OW, OH, &s, &op);
            if (o_changed() != want) return 83;
            for (i = 0; i < OW * OH; ++i) {
                if (ofb[i] == 0x0841u) return 84;
            }
            /* And the indexed plane has the same shape: same counts. */
            op = make_op(ONEX, ONEY, widths[w], brush, 0, 0, 255);
            o_fill(OBACK);
            vxpe2d_blit_outline_pal(ofb, OW, OH, &sp, &pal, &op);
            if (o_changed() != want + 1) return 85;
        }
    }
    /* Inside mode on one pixel: the whole shape is a border, so the eaten ring is
     * exactly the body pixel itself, tinted - and nothing outside the rectangle is
     * touched, because an outside neighbour reads as empty and satisfies the test. */
    g_ctx = 0;
    op = make_op(ONEX, ONEY, 3, VXPE_OUTLINE_SQUARE, 1, 0, 255);
    o_fill(OBACK);
    vxpe2d_blit_outline565(ofb, OW, OH, &s, &op);
    if (o_changed() != 1) return 86;
    if (ofb[ONEY * OW + ONEX] != ORING) return 87;
    return 0;
}

/* A solid sprite is the case the header's fact 2 is about: beyond its own edge there
 * is nothing to read, so an outside ring grows a moat into the void while a void
 * never starts one on the far side. The moat of a fully covered rectangle at diamond
 * width 1 is exactly the four-adjacent cells - the diagonals are outside the diamond
 * - so the drawn count is w*h + 2*(w+h). */
static int o_solid_sprite(void) {
    static uint16_t pix[3 * SPITCH];
    VxpeSprite565 s;
    VxpeOutlineOp op;
    int i;

    memset(&s, 0, sizeof(s));
    s.pixels = pix;
    s.mask = NULL;
    s.width = 4;
    s.height = 3;
    s.stride = SPITCH;
    s.opaque = 1;
    for (i = 0; i < 3 * SPITCH; ++i) pix[i] = (uint16_t)(0x0841u + i * 3u);

    g_ctx = 0;
    op = make_op(DSTX, DSTY, 1, VXPE_OUTLINE_DIAMOND, 0, 0, 255);
    o_fill(OBACK);
    vxpe2d_blit_outline565(ofb, OW, OH, &s, &op);
    if (o_guard_dirty()) return 90;
    if (o_changed() != 4 * 3 + 2 * (4 + 3)) return 91;
    /* Border-only keeps the moat and drops the body: 14 cells, and not one of them
     * inside the sprite's own rectangle. */
    g_ctx = 1;
    op.border_only = 1;
    o_fill(OBACK);
    vxpe2d_blit_outline565(ofb, OW, OH, &s, &op);
    if (o_changed() != 2 * (4 + 3)) return 92;
    for (i = 0; i < 3; ++i) {
        int x;
        for (x = 0; x < 4; ++x) {
            if (ofb[(DSTY + i) * OW + DSTX + x] != OBACK) return 93;
        }
    }
    /* Inside mode on a solid sprite eats the border in and grows nothing out: the
     * void is on all four sides, so every border pixel is contrary and the interior
     * is not. */
    g_ctx = 2;
    op = make_op(DSTX, DSTY, 1, VXPE_OUTLINE_SQUARE, 1, 0, 255);
    o_fill(OBACK);
    vxpe2d_blit_outline565(ofb, OW, OH, &s, &op);
    if (o_changed() != 4 * 3) return 94;
    if (ofb[DSTY * OW + DSTX] != ORING) return 95;
    if (ofb[DSTY * OW + DSTX + 4] != OBACK) return 96; /* no growth outward */
    if (ofb[(DSTY + 1) * OW + DSTX + 1] != pix[1 * SPITCH + 1]) return 97;
    /* The mask is ignored while the opaque flag is set, which is VxpRender2D's hole
     * test and the outline has to share it or a ring disagrees with the body it
     * surrounds. With the flag cleared the same mask becomes the shape. */
    g_ctx = 3;
    s.mask = g_mask;
    s.opaque = 1;
    op = make_op(DSTX, DSTY, 0, VXPE_OUTLINE_SQUARE, 0, 0, 255);
    o_fill(OBACK);
    vxpe2d_blit_outline565(ofb, OW, OH, &s, &op);
    if (o_changed() != 4 * 3) return 98;
    s.opaque = 0;
    o_fill(OBACK);
    vxpe2d_blit_outline565(ofb, OW, OH, &s, &op);
    {
        int covered = 0;
        for (i = 0; i < 3; ++i) {
            int x;
            for (x = 0; x < 4; ++x) {
                const int cell = i * 4 + x;
                covered += (g_mask[cell / 8] & (1u << (7 - (cell % 8)))) != 0;
            }
        }
        if (o_changed() != covered) return 99;
        if (covered == 12) return 103; /* the mask must actually be cutting cells */
    }
    return 0;
}

/* --- the shadow ------------------------------------------------------------- */

/* Both forms, over the offsets a game actually uses, compared cell by cell against
 * the reference. The offsets include the editor's default (5, 5), a zero offset -
 * where the erasure leaves nothing - and negatives, which put the light source on
 * the other side. */
static int o_diff_shadow(void) {
    static const int dx[8] = {5, 1, 0, -2, 0, 3, -1, 6};
    static const int dy[8] = {5, 0, 1, -3, 0, -2, 4, -7};
    static const int alphas[2] = {161, 64};
    int t, aidx;
    for (t = 0; t < 8; ++t) {
        for (aidx = 0; aidx < 2; ++aidx) {
            VxpeShadowOp op = make_shadow(DSTX, DSTY, dx[t], dy[t], alphas[aidx]);
            VxpeShadowOp pop;
            int i, diff = 0;
            g_ctx = (t * 2 + aidx) * 2;
            o_build_grid(0, 0, 0, 0);
            o_fill(OBACK);
            vxpe2d_blit_shadow565(ofb, OW, OH, &g_s565, &op);
            if (o_guard_dirty()) return 102;
            o_ref_shadow(g_cov, ORING, alphas[aidx], DSTX, DSTY, dx[t], dy[t], SW,
                         0, 0, 0, 0);
            for (i = 0; i < OW * OH; ++i) diff += ofb[i] != g_exp[i];
            if (diff) return 100;
            /* The indexed plane, behind a clip box that cuts the shifted rect. */
            g_ctx = (t * 2 + aidx) * 2 + 1;
            pop = op;
            pop.clip_x = 7;
            pop.clip_y = 9;
            pop.clip_w = 9;
            pop.clip_h = 4;
            o_build_grid(0, 0, 0, 1);
            o_fill(OBACK);
            vxpe2d_blit_shadow_pal(ofb, OW, OH, &g_spal, &g_pal, &pop);
            if (o_guard_dirty()) return 102;
            o_ref_shadow(g_cov, ORING, alphas[aidx], DSTX, DSTY, dx[t], dy[t], SW,
                         pop.clip_x, pop.clip_y, pop.clip_w, pop.clip_h);
            for (i = 0, diff = 0; i < OW * OH; ++i) diff += ofb[i] != g_exp[i];
            if (diff) return 101;
        }
    }
    return 0;
}

/* The three laws the header says change the picture, each stated a third way. */
static int o_shadow_laws(void) {
    static uint16_t first[OW * OH];
    static uint16_t saved[SH * SPITCH];
    VxpeShadowOp op;
    int i, k, y, bx, diff;

    memcpy(saved, g_pix, sizeof(saved));

    /* 1. Only the shape is read, never the colour (line 14). Two colour sets over
     * one mask must give one framebuffer - and the inside outline of the same pair
     * must NOT, because there the body's colour is an operand. */
    g_ctx = 0;
    op = make_shadow(DSTX, DSTY, 2, 3, 161);
    o_build_grid(0, 0, 0, 0);
    o_fill(OBACK);
    vxpe2d_blit_shadow565(ofb, OW, OH, &g_s565, &op);
    memcpy(first, ofb, sizeof(first));
    for (i = 0; i < SH * SPITCH; ++i) g_pix[i] = 0x0000u;
    o_fill(OBACK);
    vxpe2d_blit_shadow565(ofb, OW, OH, &g_s565, &op);
    for (i = 0, k = 0; i < OW * OH; ++i) k += first[i] != ofb[i];
    if (k != 0) return 110;
    g_ctx = 1;
    {
        const VxpeOutlineOp in = make_op(DSTX, DSTY, 1, VXPE_OUTLINE_SQUARE, 1, 0,
                                         64);
        o_fill(OBACK);
        vxpe2d_blit_outline565(ofb, OW, OH, &g_s565, &in);
        memcpy(first, ofb, sizeof(first));
        for (i = 0; i < SH * SPITCH; ++i) g_pix[i] = saved[i];
        o_fill(OBACK);
        vxpe2d_blit_outline565(ofb, OW, OH, &g_s565, &in);
        for (i = 0, k = 0; i < OW * OH; ++i) k += first[i] != ofb[i];
        /* The inside ring mixes the body's own colour, so a fixture that could not
         * tell two colour sets apart would not be testing that at all. */
        if (k == 0) return 111;
    }

    /* 2. The mask is erased wherever the body already is (line 17), counted straight
     * off the art strings: at a one-pixel shift this fixture paints eight cells, and
     * no body pixel is touched anywhere. */
    g_ctx = 2;
    {
        const int dx = 1, dy = 0;
        int counted = 0;
        for (y = 0; y < SH; ++y) {
            for (bx = dx; bx < dx + SW; ++bx) {
                const int sx = bx - dx;
                const int src_cov = sx >= 0 && sx < SW && kArt[y][sx] == '#';
                const int body_cov = bx >= 0 && bx < SW && kArt[y][bx] == '#';
                counted += src_cov && !body_cov;
            }
        }
        if (counted != 8) return 112;
        o_build_grid(0, 0, 0, 0);
        op = make_shadow(DSTX, DSTY, dx, dy, 255);
        o_fill(OBACK);
        vxpe2d_blit_shadow565(ofb, OW, OH, &g_s565, &op);
        if (o_guard_dirty()) return 113;
        if (o_changed() != counted) return 114;
        for (y = 0; y < SH; ++y) {
            for (k = 0; k < SW; ++k) {
                if (kArt[y][k] == '#'
                    && ofb[(DSTY + y) * OW + DSTX + k] != OBACK) {
                    return 115;
                }
            }
        }
    }

    /* 3. Coverage is the shader's shadow_color.a: 0 draws nothing outright, and 161
     * is a real mix rather than the flat colour landing. */
    g_ctx = 3;
    o_build_grid(0, 0, 0, 0);
    op = make_shadow(DSTX, DSTY, 2, 3, 0);
    o_fill(OBACK);
    vxpe2d_blit_shadow565(ofb, OW, OH, &g_s565, &op);
    if (o_changed() != 0) return 116;
    g_ctx = 4;
    op.alpha = 161;
    o_fill(OBACK);
    vxpe2d_blit_shadow565(ofb, OW, OH, &g_s565, &op);
    {
        int flat = 0, exact = 0;
        for (i = 0; i < OW * OH; ++i) {
            flat += ofb[i] == ORING;
            exact += ofb[i] == o_mix(OBACK, ORING, 161);
        }
        if (exact == 0) return 117;
        if (flat != 0) return 118; /* 161 of 255 may not land on the colour */
        if (o_changed() != exact) return 119;
    }

    /* The defaults, decoded rather than quoted: vec4(0.08, 0.08, 0.08, 0.63) is
     * 20.4 -> 20 per channel and 160.65 -> 161, and RGB565 can only hold 16 in a
     * 5-bit red field - which is why the widened read is (16, 20, 16) and not the 20
     * the editor asked for. */
    g_ctx = 5;
    if (VXPE_SHADOW_DEFAULT_COLOR565 != 0x10A2u) return 120;
    if (VXPE_SHADOW_DEFAULT_ALPHA != 161u) return 121;
    if (VXPE_SHADOW_DEFAULT_DX != 5 || VXPE_SHADOW_DEFAULT_DY != 5) return 122;
    {
        int fr, fg, fb, r, g, b;
        o_channels(VXPE_SHADOW_DEFAULT_COLOR565, &fr, &fg, &fb);
        r = o_widen5(fr);
        g = o_widen6(fg);
        b = o_widen5(fb);
        if (r != 16 || g != 20 || b != 16) return 123;
    }
    if (vxpe2d_rgb565(20, 20, 20) != VXPE_SHADOW_DEFAULT_COLOR565) return 124;
    /* A fully covered sprite with a zero offset has nowhere to put a shadow, and at
     * one pixel right the shifted rect escapes by exactly one column. */
    g_ctx = 6;
    {
        static uint16_t pix[2 * SPITCH];
        VxpeSprite565 s;
        int j;
        memset(&s, 0, sizeof(s));
        s.pixels = pix;
        s.width = 4;
        s.height = 2;
        s.stride = SPITCH;
        s.opaque = 1;
        for (j = 0; j < 2 * SPITCH; ++j) pix[j] = (uint16_t)(0x2100u + j);
        o_fill(OBACK);
        op = make_shadow(DSTX, DSTY, 0, 0, 255);
        vxpe2d_blit_shadow565(ofb, OW, OH, &s, &op);
        if (o_changed() != 0) return 125;
        g_ctx = 7;
        o_fill(OBACK);
        op = make_shadow(DSTX, DSTY, 1, 0, 255);
        vxpe2d_blit_shadow565(ofb, OW, OH, &s, &op);
        if (o_changed() != 2) return 126;
        if (ofb[DSTY * OW + DSTX + 4] != ORING) return 127;
        if (ofb[(DSTY + 1) * OW + DSTX + 4] != ORING) return 128;
        /* Flipping the sprite moves the shape it silhouettes, and the shadow with it,
         * while the offset stays put: the light source is the destination frame's, not
         * the art's. Both axes, because the two flipped reads are separate lines. */
        for (k = 0; k < 2; ++k) {
            g_ctx = 8 + k;
            o_build_grid(k ? 0 : 1, k ? 1 : 0, 0, 0);
            op = make_shadow(DSTX, DSTY, 2, 1, 255);
            op.flip_x = (uint8_t)(k ? 0 : 1);
            op.flip_y = (uint8_t)(k ? 1 : 0);
            o_fill(OBACK);
            vxpe2d_blit_shadow565(ofb, OW, OH, &g_s565, &op);
            o_ref_shadow(g_cov, ORING, 255, DSTX, DSTY, 2, 1, SW, 0, 0, 0, 0);
            for (i = 0, diff = 0; i < OW * OH; ++i) diff += ofb[i] != g_exp[i];
            if (diff) return 129;
            /* and the indexed plane, where the same two flips run on the index read */
            g_ctx = 10 + k;
            o_build_grid(k ? 0 : 1, k ? 1 : 0, 0, 1);
            o_fill(OBACK);
            vxpe2d_blit_shadow_pal(ofb, OW, OH, &g_spal, &g_pal, &op);
            o_ref_shadow(g_cov, ORING, 255, DSTX, DSTY, 2, 1, SW, 0, 0, 0, 0);
            for (i = 0, diff = 0; i < OW * OH; ++i) diff += ofb[i] != g_exp[i];
            if (diff) return 130;
        }
    }
    return 0;
}

/* --- degenerate calls ------------------------------------------------------- */

/* Every NULL the API can be handed, every empty geometry it can be pointed at, and
 * the offscreen forms: past the far edge and straddling the near one. None of them
 * may write a cell, and none may trip the guard band - which is where an inflated
 * window with an unclamped right edge would show up. */
static int o_degenerate(void) {
    VxpeOutlineOp op;
    VxpeShadowOp sop;
    VxpeSprite565 s;
    VxpeSpritePal sp;
    static uint16_t pix[SH * SPITCH];
    static uint8_t idx[SH * SPITCH];
    int i;

    memcpy(pix, g_pix, sizeof(pix));
    memcpy(idx, g_idx, sizeof(idx));
    memset(&s, 0, sizeof(s));
    s.pixels = pix;
    s.mask = g_mask;
    s.width = SW;
    s.height = SH;
    s.stride = SPITCH;
    memset(&sp, 0, sizeof(sp));
    sp.index = idx;
    sp.width = SW;
    sp.height = SH;
    sp.stride = SPITCH;

    op = make_op(DSTX, DSTY, 3, VXPE_OUTLINE_SQUARE, 0, 0, 255);
    sop = make_shadow(DSTX, DSTY, 3, 3, 255);

    o_fill(OBACK);
    g_ctx = 0;
    vxpe2d_blit_outline565(NULL, OW, OH, &s, &op);
    vxpe2d_blit_outline565(ofb, OW, OH, NULL, &op);
    vxpe2d_blit_outline565(ofb, OW, OH, &s, NULL);
    {
        VxpeSprite565 broken = s;
        broken.pixels = NULL;
        vxpe2d_blit_outline565(ofb, OW, OH, &broken, &op);
        broken = s;
        broken.width = 0;
        vxpe2d_blit_outline565(ofb, OW, OH, &broken, &op);
        broken = s;
        broken.height = 0;
        vxpe2d_blit_outline565(ofb, OW, OH, &broken, &op);
    }
    g_ctx = 1;
    vxpe2d_blit_outline_pal(NULL, OW, OH, &sp, &g_pal, &op);
    vxpe2d_blit_outline_pal(ofb, OW, OH, &sp, NULL, &op);
    vxpe2d_blit_outline_pal(ofb, OW, OH, NULL, &g_pal, &op);
    {
        VxpeSpritePal broken = sp;
        broken.index = NULL;
        vxpe2d_blit_outline_pal(ofb, OW, OH, &broken, &g_pal, &op);
        broken = sp;
        broken.width = 0;
        vxpe2d_blit_outline_pal(ofb, OW, OH, &broken, &g_pal, &op);
    }
    g_ctx = 2;
    vxpe2d_blit_shadow565(NULL, OW, OH, &s, &sop);
    vxpe2d_blit_shadow565(ofb, OW, OH, NULL, &sop);
    vxpe2d_blit_shadow565(ofb, OW, OH, &s, NULL);
    vxpe2d_blit_shadow_pal(ofb, OW, OH, &sp, NULL, &sop);
    vxpe2d_blit_shadow_pal(ofb, OW, OH, &sp, &g_pal, NULL);
    /* A surface with no cells at all. */
    g_ctx = 3;
    vxpe2d_blit_outline565(ofb, 0, OH, &s, &op);
    vxpe2d_blit_outline565(ofb, OW, 0, &s, &op);
    vxpe2d_blit_shadow565(ofb, 0, OH, &s, &sop);
    /* Past the far edge by more than any effect can reach, and far past the near
     * one. The int16_t fields cap the magnitude at 32767, so the widest inflate the
     * type can express is 10 on a sprite at -30000: still nowhere on the surface.
     * Anything closer than width + sprite size to an edge is NOT here, because it
     * legitimately draws: o_offscreen_arms() covers that. */
    {
        static const int ox[6][2] = {{28, 0}, {0, 24}, {-40, -40},
                                     {30000, 30000}, {-30000, 4}, {-9, -30}};
        int k;
        for (k = 0; k < 6; ++k) {
            VxpeOutlineOp xop = op;
            VxpeShadowOp xsop = sop;
            g_ctx = 4 + k;
            xop.dst_x = (int16_t)ox[k][0];
            xop.dst_y = (int16_t)ox[k][1];
            xsop.dst_x = (int16_t)ox[k][0];
            xsop.dst_y = (int16_t)ox[k][1];
            vxpe2d_blit_outline565(ofb, OW, OH, &s, &xop);
            vxpe2d_blit_outline_pal(ofb, OW, OH, &sp, &g_pal, &xop);
            vxpe2d_blit_shadow565(ofb, OW, OH, &s, &xsop);
            vxpe2d_blit_shadow_pal(ofb, OW, OH, &sp, &g_pal, &xsop);
        }
    }
    /* A rejected width or brush leaves the whole call undone rather than drawing with
     * a zeroed kernel. */
    g_ctx = 10;
    {
        VxpeOutlineOp bad = make_op(DSTX, DSTY, 11, VXPE_OUTLINE_CIRCLE, 0, 0, 255);
        vxpe2d_blit_outline565(ofb, OW, OH, &s, &bad);
        bad.width = 2;
        bad.brush = 7;
        vxpe2d_blit_outline_pal(ofb, OW, OH, &sp, &g_pal, &bad);
    }
    if (o_guard_dirty()) return 160;
    for (i = 0; i < OW * OH; ++i) {
        if (ofb[i] != OBACK) {
            g_ctx = i; /* the first cell any of the above wrote */
            return 161;
        }
    }
    return 0;
}

/* A sprite pushed past an edge does not lose its outline. The ring reaches width
 * pixels back into the frame, so a body that is entirely off screen still draws a
 * sliver of itself - which is what the shader does, because the effect is defined on
 * the sprite and the framebuffer only clips. An "offscreen draws nothing" assertion
 * would be wrong at these positions, so each one is compared cell by cell against the
 * reference, and the four near-edge arms are additionally required to have drawn
 * something while the three far ones are required not to have. */
static int o_offscreen_arms(void) {
    static const int dst[9][2] = {
        {OW, DSTY},      /* body past the right edge: the ring reaches x = OW - 3 */
        {DSTX, OH},      /* and the bottom edge */
        {-SW, DSTY},     /* body past the left edge */
        {DSTX, -SH},     /* and the top */
        {OW + 3, DSTY},  /* one ring-reach further: nothing left on screen */
        {-SW - 3, DSTY},
        {DSTX, -SH - 3},
        {-2, -1},        /* straddling the near corner: draws its inside part */
        {OW - 2, OH - 2} /* straddling the far corner */
    };
    int t;
    for (t = 0; t < 9; ++t) {
        VxpeOutlineKernel k;
        const VxpeOutlineOp op = make_op(dst[t][0], dst[t][1], 3,
                                         VXPE_OUTLINE_CIRCLE, 0, 0, 255);
        const VxpeShadowOp sop = make_shadow(dst[t][0], dst[t][1], 3, 3, 161);
        int i, diff = 0, drawn;
        g_ctx = t;
        if (!vxpe_outline_kernel_init(&k, 3, VXPE_OUTLINE_CIRCLE)) return 155;

        o_build_grid(0, 0, 0, 0);
        o_fill(OBACK);
        vxpe2d_blit_outline565(ofb, OW, OH, &g_s565, &op);
        if (o_guard_dirty()) return 154;
        o_ref_outline(g_cov, g_col, &k, 0, 0, ORING, 255, dst[t][0], dst[t][1],
                      SW, 0, 0, 0, 0);
        for (i = 0; i < OW * OH; ++i) diff += ofb[i] != g_exp[i];
        if (diff) return 150;
        drawn = o_changed();

        /* The indexed plane and the shadow use the same window law, so the same
         * position must give the same nothing-or-something. */
        o_build_grid(0, 0, 0, 1);
        o_fill(OBACK);
        vxpe2d_blit_outline_pal(ofb, OW, OH, &g_spal, &g_pal, &op);
        if (o_guard_dirty()) return 154;
        o_ref_outline(g_cov, g_col, &k, 0, 0, ORING, 255, dst[t][0], dst[t][1],
                      SW, 0, 0, 0, 0);
        for (i = 0, diff = 0; i < OW * OH; ++i) diff += ofb[i] != g_exp[i];
        if (diff) return 151;
        if (o_changed() != drawn) return 151;

        o_build_grid(0, 0, 0, 0);
        o_fill(OBACK);
        vxpe2d_blit_shadow565(ofb, OW, OH, &g_s565, &sop);
        if (o_guard_dirty()) return 154;
        o_ref_shadow(g_cov, ORING, 161, dst[t][0], dst[t][1], 3, 3, SW, 0, 0, 0, 0);
        for (i = 0, diff = 0; i < OW * OH; ++i) diff += ofb[i] != g_exp[i];
        if (diff) return 152;

        o_build_grid(0, 0, 0, 1);
        o_fill(OBACK);
        vxpe2d_blit_shadow_pal(ofb, OW, OH, &g_spal, &g_pal, &sop);
        if (o_guard_dirty()) return 154;
        o_ref_shadow(g_cov, ORING, 161, dst[t][0], dst[t][1], 3, 3, SW, 0, 0, 0, 0);
        for (i = 0, diff = 0; i < OW * OH; ++i) diff += ofb[i] != g_exp[i];
        if (diff) return 153;

        /* The four near-edge arms must have put ring pixels on screen; the three far
         * ones must not have touched a cell. The two straddling arms are only
         * checked against the reference above, because how much they draw depends on
         * which of the art's covered cells happens to face the frame. */
        if (t < 4 && drawn == 0) return 156;
        if (t >= 4 && t < 7 && drawn != 0) return 157;
    }
    return 0;
}

/* The two coverage rules that only the indexed form has.
 *
 * A stale index - one at or above palette->count - is not a colour, it is a read past
 * the table. vxpe_pal_blit does not guard it; the outline does, because a ring around
 * nothing would be worse than a hole. And the mask, when present, is a second veto
 * over the same pixel. */
static int o_indexed_rules(void) {
    static uint8_t stale[SH * SPITCH];
    static uint8_t mmask[(SW * SH + 7) / 8];
    VxpeSpritePal sp;
    VxpeOutlineOp op;
    VxpeShadowOp sop;
    int i, j, painted;

    memset(&sp, 0, sizeof(sp));
    sp.width = SW;
    sp.height = SH;
    sp.stride = SPITCH;

    /* Every byte 200, over a 31-entry palette: nothing is covered, so nothing is
     * drawn in either mode - and the blit must not read palette entry 200. */
    g_ctx = 0;
    for (i = 0; i < SH * SPITCH; ++i) stale[i] = 200u;
    sp.index = stale;
    op = make_op(DSTX, DSTY, 2, VXPE_OUTLINE_CIRCLE, 0, 0, 255);
    o_fill(OBACK);
    vxpe2d_blit_outline_pal(ofb, OW, OH, &sp, &g_pal, &op);
    if (o_changed() != 0) return 140;
    op.inside = 1;
    o_fill(OBACK);
    vxpe2d_blit_outline_pal(ofb, OW, OH, &sp, &g_pal, &op);
    if (o_changed() != 0) return 141;
    sop = make_shadow(DSTX, DSTY, 2, 2, 255);
    o_fill(OBACK);
    vxpe2d_blit_shadow_pal(ofb, OW, OH, &sp, &g_pal, &sop);
    if (o_changed() != 0) return 142;

    /* The palette's own top entry is legal, and one past it is not: the boundary is
     * count, not count - 1. */
    g_ctx = 1;
    for (i = 0; i < SH * SPITCH; ++i) stale[i] = (uint8_t)(g_pal.count - 1u);
    o_fill(OBACK);
    op = make_op(DSTX, DSTY, 0, VXPE_OUTLINE_SQUARE, 0, 0, 255);
    vxpe2d_blit_outline_pal(ofb, OW, OH, &sp, &g_pal, &op);
    if (o_changed() != SW * SH) return 143;
    g_ctx = 2;
    for (i = 0; i < SH * SPITCH; ++i) stale[i] = (uint8_t)g_pal.count;
    o_fill(OBACK);
    vxpe2d_blit_outline_pal(ofb, OW, OH, &sp, &g_pal, &op);
    if (o_changed() != 0) return 144;

    /* The mask is a veto: void one covered pixel and the shape loses it entirely,
     * even though its index is still a legal colour. Cell (1,0) is the art's second
     * covered pixel, so bit 1 of mask byte 0 is the one to clear. */
    g_ctx = 3;
    memset(mmask, 0, sizeof(mmask));
    for (i = 0; i < SH; ++i) {
        for (j = 0; j < SW; ++j) {
            if (kArt[i][j] == '#') {
                const int cell = i * SW + j;
                mmask[cell / 8] = (uint8_t)
                    (mmask[cell / 8] | (1u << (7 - (cell % 8))));
            }
        }
    }
    mmask[0] &= (uint8_t)~0x40u;
    sp.mask = mmask;
    sp.index = g_idx;
    op = make_op(DSTX, DSTY, 1, VXPE_OUTLINE_SQUARE, 0, 0, 255);
    o_fill(OBACK);
    vxpe2d_blit_outline_pal(ofb, OW, OH, &sp, &g_pal, &op);
    for (i = 0, painted = 0; i < SH; ++i) {
        for (j = 0; j < SW; ++j) {
            const int cell = i * SW + j;
            painted += kArt[i][j] == '#'
                       && (mmask[cell / 8] & (1u << (7 - (cell % 8)))) != 0;
        }
    }
    if (painted != 16) return 145; /* 17 covered cells, one voided by the mask */
    {
        VxpeOutlineKernel k;
        int diff = 0;
        g_ctx = 4;
        o_build_grid(0, 0, 0, 1);
        g_cov[OPAD * OGW + (1 + OPAD)] = 0u;
        if (!vxpe_outline_kernel_init(&k, 1, VXPE_OUTLINE_SQUARE)) return 147;
        o_ref_outline(g_cov, g_col, &k, 0, 0, ORING, 255, DSTX, DSTY, SW, 0, 0, 0, 0);
        for (i = 0; i < OW * OH; ++i) diff += ofb[i] != g_exp[i];
        if (diff) return 146;
    }
    return 0;
}

/* --- main ------------------------------------------------------------------ */

int main(void) {
    int i, j, code, r, g, b, rr, gg, bb;
    int covered;

    o_build_sprite();

    /* ---- the struct surface ------------------------------------------------- */

    /* 25 bytes of kernel - twenty-one int8_t half extents plus four one-byte fields -
     * and 22 for each op. A widened field or one added to the middle moves these, and
     * the packaged core that hands the header to a game moves with it. */
    if (sizeof(VxpeOutlineKernel) != 25u) return o_finish(1);
    if (sizeof(((VxpeOutlineKernel*)0)->half) != 21u) return o_finish(2);
    if (sizeof(VxpeOutlineOp) != 22u) return o_finish(3);
    if (sizeof(VxpeShadowOp) != 22u) return o_finish(4);
    if (offsetof(VxpeOutlineKernel, radius) != 21u) return o_finish(5);
    if (offsetof(VxpeOutlineKernel, rows) != 24u) return o_finish(6);
    if (offsetof(VxpeOutlineOp, alpha) != 10u) return o_finish(7);
    if (offsetof(VxpeOutlineOp, flip_x) != 11u) return o_finish(8);
    if (offsetof(VxpeOutlineOp, clip_x) != 14u) return o_finish(9);
    if (offsetof(VxpeShadowOp, dy) != 6u) return o_finish(10);
    if (offsetof(VxpeShadowOp, clip_w) != 18u) return o_finish(11);
    if (VXPE_OUTLINE_MAX_WIDTH != 10) return o_finish(12);
    if (VXPE_OUTLINE_DIAMOND != 0 || VXPE_OUTLINE_CIRCLE != 1
        || VXPE_OUTLINE_SQUARE != 2) {
        return o_finish(13);
    }

    {
        const VxpeOutlineOp op = make_op_positional();
        if (op.dst_x != 3 || op.dst_y != 4 || op.color565 != 0x8410u) return o_finish(14);
        if (op.width != 2 || op.brush != VXPE_OUTLINE_CIRCLE) return o_finish(15);
        if (op.inside != 1 || op.border_only != 1 || op.alpha != 200) return o_finish(16);
        if (op.flip_x != 1 || op.flip_y != 0) return o_finish(17);
        if (op.clip_x != 1 || op.clip_y != 2 || op.clip_w != 3 || op.clip_h != 4) {
            return o_finish(18);
        }
    }

    /* The fixture's own discriminating power, asserted rather than assumed: thirty
     * distinct body colours, none of them the backdrop, the ring or the transparent
     * index's colour, and neither the ring nor the backdrop fully black. */
    covered = o_count_covered();
    for (i = 0; i < SW * SH; ++i) {
        for (j = i + 1; j < SW * SH; ++j) {
            if (kBody[i] == kBody[j]) return o_finish(19);
        }
        if (kBody[i] == OBACK || kBody[i] == ORING || kBody[i] == OXPAL) {
            return o_finish(20);
        }
    }
    o_channels(ORING, &r, &g, &b);
    o_channels(OBACK, &rr, &gg, &bb);
    if ((r | g | b) == 0 || (rr | gg | bb) == 0) return o_finish(21);
    if (g_pal.count != (uint8_t)(SW * SH + 1)) return o_finish(22);
    if (covered != 17) return o_finish(23);

    /* ---- the kernel --------------------------------------------------------- */

    code = o_kernel_laws();
    if (code) return o_finish(code);
    code = o_kernel_rejects();
    if (code) return o_finish(code);

    /* ---- the outline -------------------------------------------------------- */

    code = o_diff_565();
    if (code) return o_finish(code);
    code = o_diff_pal();
    if (code) return o_finish(code);
    code = o_forms_agree();
    if (code) return o_finish(code);
    code = o_flip();
    if (code) return o_finish(code);
    code = o_width_zero();
    if (code) return o_finish(code);
    code = o_ring_of_one_pixel();
    if (code) return o_finish(code);
    code = o_solid_sprite();
    if (code) return o_finish(code);

    /* ---- the shadow --------------------------------------------------------- */

    code = o_diff_shadow();
    if (code) return o_finish(code);
    code = o_shadow_laws();
    if (code) return o_finish(code);

    /* ---- the edges ---------------------------------------------------------- */

    code = o_degenerate();
    if (code) return o_finish(code);
    code = o_offscreen_arms();
    if (code) return o_finish(code);
    code = o_indexed_rules();
    if (code) return o_finish(code);

    return 0;
}
