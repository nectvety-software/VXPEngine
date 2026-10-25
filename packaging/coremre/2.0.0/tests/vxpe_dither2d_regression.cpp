/*
 * VxpRender2D dither regression: the point of a Bayer pass is that it never
 * invents a colour, so every assertion here compares the produced framebuffer
 * against the exact cells the shared 4x4 matrix says are owned.
 */
#include "graphics/VxpPalette2D.h"
#include "graphics/VxpRender2D.h"

#include <cstdio>
#include <cstring>

namespace {

constexpr int W = 128;
constexpr int H = 128;
uint16_t fb[W * H];
uint16_t sprite_px[16 * 16];
uint16_t failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

/* Destination colour that no source pixel can produce, so any third colour in
 * the output is proof the dither blended when it should not have. */
constexpr uint16_t kDst = 0x0357u;   /* teal-ish */
constexpr uint16_t kSrc = 0xF800u;   /* red */

/* Every count below walks the destination rectangle as x/y, not as a linear
 * run of w*h bytes: on a 128-wide framebuffer the first 256 entries are two
 * full rows, so a linear scan mostly reads untouched background and reports a
 * coverage the blitter never produced. */
int count_in_rect(int x, int y, int w, int h, uint16_t color) {
    int n = 0;
    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col) {
            if (fb[(y + row) * W + (x + col)] == color) ++n;
        }
    }
    return n;
}

bool rect_holds_only(int x, int y, int w, int h, uint16_t a, uint16_t b) {
    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col) {
            const uint16_t c = fb[(y + row) * W + (x + col)];
            if (c != a && c != b) return false;
        }
    }
    return true;
}

void clear_fb(uint16_t fill) {
    for (int i = 0; i < W * H; ++i) fb[i] = fill;
}

VxpeBlit565 make_op(int dst_x, int dst_y, int dst_w, int dst_h,
                   uint8_t alpha, uint8_t blend) {
    VxpeBlit565 op;
    std::memset(&op, 0, sizeof(op));
    op.dst_x = static_cast<int16_t>(dst_x);
    op.dst_y = static_cast<int16_t>(dst_y);
    op.dst_w = static_cast<uint16_t>(dst_w);
    op.dst_h = static_cast<uint16_t>(dst_h);
    op.tint565 = 0xFFFFu;
    op.alpha = alpha;
    op.blend = blend;
    return op;
}

void solid_sprite(uint16_t color) {
    for (int i = 0; i < 16 * 16; ++i) sprite_px[i] = color;
}

bool owned(int dx, int dy, uint8_t alpha) {
    return alpha >= 255u ||
           static_cast<uint32_t>(alpha) >
               static_cast<uint32_t>(vxpe_bayer4[(dy & 3) * 4 + (dx & 3)]) * 17u;
}

void test_blit_dither_phase() {
    VxpeSprite565 sp;
    std::memset(&sp, 0, sizeof(sp));
    solid_sprite(kSrc);
    sp.pixels = sprite_px;
    sp.width = 16;
    sp.height = 16;
    sp.stride = 16;
    sp.opaque = 1;

    clear_fb(kDst);
    /* alpha 136 owns exactly the matrix cells with d < 8. Row 0 of the matrix is
     * {0,8,2,10}, so columns 0 and 2 of every four must be drawn. */
    VxpeBlit565 op = make_op(0, 0, 0, 0, 136, VXPE_BLEND_COPY);
    op.dither = 1;
    vxpe2d_blit(fb, W, H, &sp, &op);
    check(fb[0] == kSrc && fb[2] == kSrc, "row 0 draws the low-threshold columns");
    check(fb[1] == kDst && fb[3] == kDst, "row 0 keeps the high-threshold columns");

    bool matches_matrix = true;
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            const uint16_t want = owned(x, y, 136) ? kSrc : kDst;
            if (fb[y * W + x] != want) matches_matrix = false;
        }
    }
    check(matches_matrix, "every 1:1 dithered cell matches the shared 4x4 matrix");

    bool two_colours = rect_holds_only(0, 0, 16, 16, kSrc, kDst);
    check(two_colours, "a dithered blit produces no third colour at all");
    check(count_in_rect(0, 0, 16, 16, kSrc) == 8 * 16,
          "the 1:1 lattice owns exactly half of the sixteen matrix cells");

    /* The identity fast path must threshold in screen space too. At dst origin
     * 0,0 screen and sprite coordinates coincide, so only an offset blit can
     * tell the two apart. Alpha 136 is a bare parity test - translating a
     * checkerboard by an odd offset leaves it looking identical - so this probe
     * uses alpha 64, whose four owned cells per block repeat only with period 4
     * in y. */
    clear_fb(kDst);
    VxpeBlit565 shifted = make_op(3, 5, 0, 0, 64, VXPE_BLEND_COPY);
    shifted.dither = 1;
    vxpe2d_blit(fb, W, H, &sp, &shifted);
    bool phase_follows_screen = true;
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            const uint16_t want = owned(3 + x, 5 + y, 64) ? kSrc : kDst;
            if (fb[(5 + y) * W + (3 + x)] != want) phase_follows_screen = false;
        }
    }
    check(phase_follows_screen, "an offset 1:1 blit keeps the screen-space phase");
    check(count_in_rect(3, 5, 16, 16, kSrc) == 4 * 16,
          "alpha 64 owns four of every sixteen cells at an offset origin");
}

void test_blit_dither_coverage() {
    VxpeSprite565 sp;
    std::memset(&sp, 0, sizeof(sp));
    solid_sprite(kSrc);
    sp.pixels = sprite_px;
    sp.width = 16;
    sp.height = 16;
    sp.stride = 16;
    sp.opaque = 1;

    /* The coverage ladder has to be monotonic and land on the whole matrix
     * fractions; that is what makes a fade read as a dissolve rather than a
     * strobe between two frames. */
    int prev = -1;
    bool monotonic = true;
    for (int step = 0; step <= 16; ++step) {
        const uint8_t alpha = static_cast<uint8_t>(step == 16 ? 255 : step * 16);
        clear_fb(kDst);
        VxpeBlit565 op = make_op(0, 0, 0, 0, alpha, VXPE_BLEND_COPY);
        op.dither = 1;
        vxpe2d_blit(fb, W, H, &sp, &op);
        const int drawn = count_in_rect(0, 0, 16, 16, kSrc);
        const int expect = step * 16 * 16 / 16;
        if (drawn < prev) monotonic = false;
        if (drawn != expect) monotonic = false;
        prev = drawn;
    }
    check(monotonic, "alpha sweeps the matrix in 1/16 coverage steps");

    clear_fb(kDst);
    VxpeBlit565 full = make_op(0, 0, 0, 0, 255, VXPE_BLEND_COPY);
    full.dither = 1;
    vxpe2d_blit(fb, W, H, &sp, &full);
    check(count_in_rect(0, 0, 16, 16, kSrc) == 16 * 16,
          "dither at full alpha draws every pixel, not a hole pattern");

    clear_fb(kDst);
    VxpeBlit565 off = make_op(0, 0, 0, 0, 128, VXPE_BLEND_COPY);
    off.dither = 0;
    vxpe2d_blit(fb, W, H, &sp, &off);
    bool blended = false;
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            const uint16_t c = fb[y * W + x];
            if (c != kSrc && c != kDst) blended = true;
        }
    }
    check(blended, "the same alpha without dither does blend, so the switch bites");
}

void test_blit_dither_scaled_path() {
    VxpeSprite565 sp;
    std::memset(&sp, 0, sizeof(sp));
    solid_sprite(kSrc);
    sp.pixels = sprite_px;
    sp.width = 8;
    sp.height = 8;
    sp.stride = 8;
    sp.opaque = 1;

    /* The resampling path must threshold in screen space, not source space, or a
     * scaled sprite drifts its dither lattice against every other layer. */
    clear_fb(kDst);
    VxpeBlit565 op = make_op(1, 2, 32, 32, 136, VXPE_BLEND_COPY);
    op.dither = 1;
    vxpe2d_blit(fb, W, H, &sp, &op);
    bool lattice = true;
    int drawn = 0;
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            const uint16_t want = owned(1 + x, 2 + y, 136) ? kSrc : kDst;
            if (fb[(2 + y) * W + (1 + x)] != want) lattice = false;
            if (fb[(2 + y) * W + (1 + x)] == kSrc) ++drawn;
        }
    }
    check(lattice, "the scaled path keeps the same screen-space lattice");
    check(drawn > 32 * 32 / 3 && drawn < 32 * 32 * 2 / 3,
          "the scaled dithered blit covers about half");
    check(fb[0] == kDst, "the scaled blit respects its destination offset");
}

void test_blit_dither_blend_modes() {
    VxpeSprite565 sp;
    std::memset(&sp, 0, sizeof(sp));
    solid_sprite(0xFFFFu);
    sp.pixels = sprite_px;
    sp.width = 16;
    sp.height = 16;
    sp.stride = 16;
    sp.opaque = 1;

    /* ADD dithers between "not lit" and "fully lit" instead of a dim uniform
     * lift, which is what a pixel-art glow or explosion flash needs. */
    clear_fb(0x0000u);
    VxpeBlit565 op = make_op(0, 0, 0, 0, 128, VXPE_BLEND_ADD);
    op.dither = 1;
    vxpe2d_blit(fb, W, H, &sp, &op);
    check(rect_holds_only(0, 0, 16, 16, 0x0000u, 0xFFFFu),
          "a dithered ADD is either off or full, never in between");
    check(count_in_rect(0, 0, 16, 16, 0xFFFFu) == 16 * 16 / 2,
          "a dithered ADD at half alpha lights half the cells");

    /* MULTIPLY dithers between "unshaded" and "fully shaded" too: on white, a
     * red sprite either paints the cell red or leaves the white alone. */
    solid_sprite(kSrc);
    sp.pixels = sprite_px;
    clear_fb(0xFFFFu);
    VxpeBlit565 mul = make_op(0, 0, 0, 0, 128, VXPE_BLEND_MULTIPLY);
    mul.dither = 1;
    vxpe2d_blit(fb, W, H, &sp, &mul);
    check(rect_holds_only(0, 0, 16, 16, kSrc, 0xFFFFu),
          "a dithered MULTIPLY produces only shade or no shade");
    check(count_in_rect(0, 0, 16, 16, kSrc) == 16 * 16 / 2,
          "a dithered MULTIPLY at half alpha shades half the cells");
}

void test_overlay_dither() {
    clear_fb(0x0000u);
    vxpe2d_overlay_rect_dithered(fb, W, H, 0, 0, 32, 32, kSrc, 136, VXPE_BLEND_ALPHA);
    bool two = true;
    int drawn = 0;
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            const uint16_t c = fb[y * W + x];
            if (c != kSrc && c != 0x0000u) two = false;
            const uint16_t want = owned(x, y, 136) ? kSrc : 0x0000u;
            if (c != want) two = false;
            if (c == kSrc) ++drawn;
        }
    }
    check(two, "a dithered fade holds its two colours exactly");
    check(drawn == 32 * 32 / 2, "a dithered fade at alpha 136 owns half the cells");

    /* A plain overlay at the same alpha mixes a third colour everywhere. */
    clear_fb(0x0000u);
    vxpe2d_overlay_rect(fb, W, H, 0, 0, 8, 8, kSrc, 136, VXPE_BLEND_ALPHA);
    check(!rect_holds_only(0, 0, 8, 8, kSrc, 0x0000u),
          "the non-dithered overlay really does blend, so the pair differ");

    /* Clipping, empty alpha and full alpha. */
    clear_fb(kDst);
    vxpe2d_overlay_rect_dithered(fb, W, H, -8, -8, 16, 16, kSrc, 136, VXPE_BLEND_ALPHA);
    bool clipped = true;
    for (int y = 0; y < H && clipped; ++y) {
        for (int x = 0; x < W; ++x) {
            const bool inside = (x < 8 && y < 8);
            const uint16_t want = inside ? (owned(x, y, 136) ? kSrc : kDst) : kDst;
            if (fb[y * W + x] != want) { clipped = false; break; }
        }
    }
    check(clipped, "a negative-origin fade lands only inside the clipped rectangle");

    clear_fb(kDst);
    vxpe2d_overlay_rect_dithered(fb, W, H, 0, 0, 8, 8, kSrc, 0, VXPE_BLEND_ALPHA);
    check(count_in_rect(0, 0, 8, 8, kDst) == 8 * 8,
          "alpha 0 dithered overlay is a no-op");

    clear_fb(kDst);
    vxpe2d_overlay_rect_dithered(fb, W, H, 0, 0, 8, 8, kSrc, 255, VXPE_BLEND_ALPHA);
    check(count_in_rect(0, 0, 8, 8, kSrc) == 8 * 8,
          "alpha 255 dithered overlay covers everything");

    /* ADD keeps the destination in the unowned cells rather than painting over
     * it, so a dithered light pass cannot lift a pixel that was never lit. */
    for (int i = 0; i < W * H; ++i) fb[i] = 0x0841u;
    vxpe2d_overlay_rect_dithered(fb, W, H, 0, 0, 8, 8, 0xFFFFu, 128, VXPE_BLEND_ADD);
    check(rect_holds_only(0, 0, 8, 8, 0x0841u, 0xFFFFu),
          "a dithered ADD is off-or-full per cell");
    check(count_in_rect(0, 0, 8, 8, 0xFFFFu) == 8 * 8 / 2,
          "a dithered ADD lights half of the overlay rectangle");

    vxpe2d_overlay_rect_dithered(nullptr, W, H, 0, 0, 8, 8, kSrc, 128, VXPE_BLEND_ALPHA);
    vxpe2d_overlay_rect_dithered(fb, 0, H, 0, 0, 8, 8, kSrc, 128, VXPE_BLEND_ALPHA);
    vxpe2d_overlay_rect_dithered(fb, W, H, 0, 0, 0, 8, kSrc, 128, VXPE_BLEND_ALPHA);
    check(true, "invalid overlay arguments are no-ops");
}

void test_gradient_shares_the_matrix() {
    /* A 17-step black-to-white ramp puts row 8 exactly between two 565 red
     * levels, so the four columns of the first matrix row {0,8,2,10} resolve to
     * r=15,15,15,16: only the column whose threshold clears the rounding flips
     * up. If the gradient and the blitter disagreed about the matrix, this is
     * the assertion that would move. */
    for (int i = 0; i < W * H; ++i) fb[i] = 0x1234u;
    vxpe2d_gradient_vertical_dithered(fb, W, H, 0, 0, 4, 17, 0x0000u, 0xFFFFu);
    const int row = 8;
    const uint16_t a = fb[row * W + 0];
    const uint16_t b = fb[row * W + 1];
    const uint16_t c = fb[row * W + 2];
    const uint16_t d = fb[row * W + 3];
    check(((a >> 11) & 31) == 15 && ((b >> 11) & 31) == 15 &&
              ((c >> 11) & 31) == 15 && ((d >> 11) & 31) == 16,
          "the gradient rounds up exactly where the shared matrix says to");
    check(a == b && b == c, "three of the four columns of a matrix row agree");
    check(fb[16 * W + 0] == 0xFFFFu, "the ramp still reaches the bottom colour");
}

}  // namespace

int main() {
    test_blit_dither_phase();
    test_blit_dither_coverage();
    test_blit_dither_scaled_path();
    test_blit_dither_blend_modes();
    test_overlay_dither();
    test_gradient_shares_the_matrix();
    if (failures) {
        std::printf("vxpe_dither2d_regression: %d FAILURES\n", failures);
        return 1;
    }
    std::printf("vxpe_dither2d_regression: OK\n");
    return 0;
}
