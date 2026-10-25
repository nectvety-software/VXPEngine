#include "graphics/VxpSurface2D.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

namespace {

const int W = 64;
const int H = 64;
const uint16_t SENTINEL = 0x1234u;
const uint16_t RED = 0xF800u;
const uint16_t GREEN = 0x07E0u;
const uint16_t BLUE = 0x001Fu;
const uint16_t WHITE = 0xFFFFu;

uint16_t fb[W * H];

void reset() {
    for (int i = 0; i < W * H; ++i) fb[i] = SENTINEL;
}

VxpeSurface565 make_surface(int width = W, int height = H, uint16_t* pixels = fb,
                            int stride = 0) {
    VxpeSurface565 s;
    vxpe2d_surface_init(&s, pixels, width, height, stride);
    return s;
}

uint16_t at(int x, int y) { return fb[y * W + x]; }

void expect(int x, int y, uint16_t color) {
    if (at(x, y) != color) {
        printf("pixel (%d,%d): got %04X expected %04X\n", x, y, at(x, y), color);
        assert(false);
    }
}

uint16_t blend_alpha(uint16_t dst, uint16_t src, uint8_t alpha) {
    if (alpha == 0) return dst;
    if (alpha == 255) return src;
    const unsigned inv = 255u - alpha;
    return static_cast<uint16_t>(
        ((((src >> 11) & 31u) * alpha + ((dst >> 11) & 31u) * inv + 127u) / 255u << 11) |
        ((((src >> 5) & 63u) * alpha + ((dst >> 5) & 63u) * inv + 127u) / 255u << 5) |
        (((src & 31u) * alpha + (dst & 31u) * inv + 127u) / 255u));
}

uint16_t blend_add(uint16_t dst, uint16_t src, uint8_t alpha) {
    unsigned dr = (dst >> 11) & 31u;
    unsigned dg = (dst >> 5) & 63u;
    unsigned db = dst & 31u;
    dr += ((src >> 11) & 31u) * alpha / 255u;
    dg += ((src >> 5) & 63u) * alpha / 255u;
    db += (src & 31u) * alpha / 255u;
    if (dr > 31u) dr = 31u;
    if (dg > 63u) dg = 63u;
    if (db > 31u) db = 31u;
    return static_cast<uint16_t>((dr << 11) | (dg << 5) | db);
}

uint16_t blend_multiply(uint16_t dst, uint16_t src, uint8_t alpha) {
    const unsigned mr = (((dst >> 11) & 31u) * ((src >> 11) & 31u) + 15u) / 31u;
    const unsigned mg = (((dst >> 5) & 63u) * ((src >> 5) & 63u) + 31u) / 63u;
    const unsigned mb = ((dst & 31u) * (src & 31u) + 15u) / 31u;
    const uint16_t multiplied = static_cast<uint16_t>((mr << 11) | (mg << 5) | mb);
    return blend_alpha(dst, multiplied, alpha);
}

void test_init_and_clip() {
    reset();
    VxpeSurface565 s = make_surface();
    assert(s.pixels == fb);
    assert(s.width == W && s.height == H && s.stride == W);
    assert(s.clip.x0 == 0 && s.clip.y0 == 0 && s.clip.x1 == W && s.clip.y1 == H);
    assert(s.alpha == 255 && s.blend == VXPE_BLEND_COPY);

    vxpe2d_surface_set_clip(&s, 10, 10, 8, 6);
    assert(s.clip.x0 == 10 && s.clip.y0 == 10 && s.clip.x1 == 18 && s.clip.y1 == 16);

    vxpe2d_surface_pixel(&s, 9, 9, RED);
    vxpe2d_surface_pixel(&s, 18, 10, RED);
    expect(9, 9, SENTINEL);
    expect(18, 10, SENTINEL);
    vxpe2d_surface_pixel(&s, 10, 10, RED);
    vxpe2d_surface_pixel(&s, 17, 15, BLUE);
    expect(10, 10, RED);
    expect(17, 15, BLUE);

    reset();
    vxpe2d_surface_hline(&s, 5, 11, 20, GREEN);
    expect(9, 11, SENTINEL);
    expect(10, 11, GREEN);
    expect(17, 11, GREEN);
    expect(18, 11, SENTINEL);

    vxpe2d_surface_vline(&s, 12, 5, 20, WHITE);
    expect(12, 9, SENTINEL);
    expect(12, 10, WHITE);
    expect(12, 15, WHITE);
    expect(12, 16, SENTINEL);

    vxpe2d_surface_set_clip(&s, 0, 0, 0, 10);
    assert(s.clip.x1 == s.clip.x0);
    vxpe2d_surface_fill_rect(&s, 0, 0, W, H, RED);
    expect(0, 0, SENTINEL);

    reset();
    VxpeSurface565 nested = make_surface();
    vxpe2d_surface_set_clip(&nested, 5, 5, 20, 20);
    vxpe2d_surface_intersect_clip(&nested, 10, 10, 4, 4);
    assert(nested.clip.x0 == 10 && nested.clip.y0 == 10);
    assert(nested.clip.x1 == 14 && nested.clip.y1 == 14);
    vxpe2d_surface_fill_rect(&nested, 0, 0, W, H, RED);
    expect(9, 9, SENTINEL);
    expect(10, 10, RED);
    expect(13, 13, RED);
    expect(14, 14, SENTINEL);

    vxpe2d_surface_set_clip(&nested, 0, 0, W, H);
    vxpe2d_surface_pixel(&nested, 0, 0, BLUE);
    expect(0, 0, BLUE);

    vxpe2d_surface_reset_clip(&nested);
    vxpe2d_surface_pixel(&nested, 63, 63, GREEN);
    expect(63, 63, GREEN);
}

void test_lines() {
    reset();
    VxpeSurface565 s = make_surface();

    vxpe2d_surface_line(&s, 2, 3, 12, 3, RED);
    for (int x = 2; x <= 12; ++x) expect(x, 3, RED);
    expect(1, 3, SENTINEL);
    expect(13, 3, SENTINEL);

    vxpe2d_surface_line(&s, 5, 2, 5, 10, GREEN);
    for (int y = 2; y <= 10; ++y) expect(5, y, GREEN);

    reset();
    vxpe2d_surface_line(&s, 0, 0, 10, 10, BLUE);
    for (int i = 0; i <= 10; ++i) expect(i, i, BLUE);
    expect(5, 6, SENTINEL);

    /* Reversed endpoints must rasterise the same set. */
    static uint16_t reversed[W * H];
    memcpy(reversed, fb, sizeof(reversed));
    reset();
    vxpe2d_surface_line(&s, 10, 10, 0, 0, BLUE);
    assert(memcmp(reversed, fb, sizeof(fb)) == 0);

    /* Off-screen endpoints are clipped before rasterisation. */
    reset();
    vxpe2d_surface_set_clip(&s, 10, 10, 20, 20);
    vxpe2d_surface_line(&s, -1000, -1000, 1000, 1000, WHITE);
    expect(10, 10, WHITE);
    expect(29, 29, WHITE);
    expect(30, 30, SENTINEL);
    int changed = 0;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if (at(x, y) != SENTINEL) {
                ++changed;
                assert(x >= 10 && x < 30 && y >= 10 && y < 30);
            }
        }
    }
    assert(changed == 20);

    reset();
    vxpe2d_surface_line(&s, -100, -50, 100, -50, RED);
    for (int i = 0; i < W * H; ++i) assert(fb[i] == SENTINEL);

    reset();
    vxpe2d_surface_line(&s, 15, -100, 15, 100, GREEN);
    for (int y = 10; y < 30; ++y) expect(15, y, GREEN);
    expect(15, 9, SENTINEL);
    expect(15, 30, SENTINEL);
}

void test_rectangles() {
    reset();
    VxpeSurface565 s = make_surface();
    vxpe2d_surface_rect(&s, 5, 5, 10, 8, RED);
    for (int x = 5; x < 15; ++x) {
        expect(x, 5, RED);
        expect(x, 12, RED);
    }
    for (int y = 6; y < 12; ++y) {
        expect(5, y, RED);
        expect(14, y, RED);
    }
    expect(10, 8, SENTINEL);
    expect(4, 5, SENTINEL);
    expect(15, 5, SENTINEL);

    reset();
    vxpe2d_surface_fill_rect(&s, 5, 5, 10, 8, GREEN);
    for (int y = 5; y < 13; ++y) {
        for (int x = 5; x < 15; ++x) expect(x, y, GREEN);
    }
    expect(4, 5, SENTINEL);
    expect(15, 5, SENTINEL);
    expect(5, 4, SENTINEL);
    expect(5, 13, SENTINEL);

    reset();
    vxpe2d_surface_rect(&s, 3, 3, 1, 1, BLUE);
    expect(3, 3, BLUE);
    int changed = 0;
    for (int i = 0; i < W * H; ++i) if (fb[i] != SENTINEL) ++changed;
    assert(changed == 1);
}

void test_circles() {
    reset();
    VxpeSurface565 s = make_surface();
    const int cx = 20, cy = 20, r = 7;
    vxpe2d_surface_fill_circle(&s, cx, cy, r, RED);
    for (int y = cy - r; y <= cy + r; ++y) {
        for (int x = cx - r; x <= cx + r; ++x) {
            const int dx = x - cx, dy = y - cy;
            const bool inside = dx * dx + dy * dy <= r * r;
            expect(x, y, inside ? RED : SENTINEL);
        }
    }
    expect(cx - r - 1, cy, SENTINEL);
    expect(cx + r + 1, cy, SENTINEL);

    reset();
    vxpe2d_surface_circle(&s, cx, cy, r, GREEN);
    expect(cx - r, cy, GREEN);
    expect(cx + r, cy, GREEN);
    expect(cx, cy - r, GREEN);
    expect(cx, cy + r, GREEN);
    expect(cx, cy, SENTINEL);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if (at(x, y) != GREEN) continue;
            expect(2 * cx - x, y, GREEN);
            expect(x, 2 * cy - y, GREEN);
        }
    }

    reset();
    vxpe2d_surface_circle(&s, 8, 8, 0, BLUE);
    expect(8, 8, BLUE);
    reset();
    vxpe2d_surface_circle(&s, 8, 8, -2, BLUE);
    for (int i = 0; i < W * H; ++i) assert(fb[i] == SENTINEL);
}

void test_ellipses() {
    reset();
    VxpeSurface565 s = make_surface();
    const int cx = 32, cy = 32, rx = 10, ry = 5;
    vxpe2d_surface_fill_ellipse(&s, cx, cy, rx, ry, RED);
    expect(cx, cy, RED);
    expect(cx - rx, cy, RED);
    expect(cx + rx, cy, RED);
    expect(cx, cy - ry, RED);
    expect(cx, cy + ry, RED);
    expect(cx - rx, cy - ry, SENTINEL);
    expect(cx + rx, cy - ry, SENTINEL);
    expect(cx - rx - 1, cy, SENTINEL);
    expect(cx + rx + 1, cy, SENTINEL);
    expect(cx, cy - ry - 1, SENTINEL);
    expect(cx, cy + ry + 1, SENTINEL);

    /* Every filled row is a centred, symmetric span. */
    for (int y = cy - ry; y <= cy + ry; ++y) {
        int left = -1, right = -1;
        for (int x = cx - rx; x <= cx + rx; ++x) {
            if (at(x, y) == RED) {
                if (left < 0) left = x;
                right = x;
            }
        }
        assert(left >= 0 && right >= 0);
        assert(left - cx == cx - right);
        for (int x = left; x <= right; ++x) expect(x, y, RED);
    }

    reset();
    vxpe2d_surface_ellipse(&s, cx, cy, rx, ry, GREEN);
    expect(cx - rx, cy, GREEN);
    expect(cx + rx, cy, GREEN);
    expect(cx, cy - ry, GREEN);
    expect(cx, cy + ry, GREEN);
    expect(cx, cy, SENTINEL);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if (at(x, y) != GREEN) continue;
            expect(cx - (x - cx), y, GREEN);
            expect(x, cy - (y - cy), GREEN);
        }
    }

    reset();
    vxpe2d_surface_ellipse(&s, 10, 10, 0, 4, BLUE);
    for (int y = 6; y <= 14; ++y) expect(10, y, BLUE);
    reset();
    vxpe2d_surface_fill_ellipse(&s, 10, 10, 4, 0, BLUE);
    for (int x = 6; x <= 14; ++x) expect(x, 10, BLUE);
}

void test_rounded_rectangles() {
    reset();
    VxpeSurface565 s = make_surface();
    vxpe2d_surface_fill_round_rect(&s, 5, 5, 30, 20, 6, RED);
    for (int x = 11; x <= 28; ++x) expect(x, 5, RED);
    expect(10, 5, SENTINEL);
    expect(29, 5, SENTINEL);
    expect(5, 5, SENTINEL);
    expect(34, 5, SENTINEL);
    expect(20, 15, RED);
    for (int x = 5; x <= 34; ++x) expect(x, 15, RED);
    for (int x = 11; x <= 28; ++x) expect(x, 24, RED);
    expect(5, 24, SENTINEL);
    expect(34, 24, SENTINEL);

    reset();
    vxpe2d_surface_round_rect(&s, 5, 5, 30, 20, 6, GREEN);
    for (int x = 11; x <= 28; ++x) expect(x, 5, GREEN);
    expect(20, 15, SENTINEL);
    expect(5, 11, GREEN);
    expect(5, 18, GREEN);
    for (int y = 12; y <= 17; ++y) expect(5, y, GREEN);
    expect(4, 15, SENTINEL);

    reset();
    vxpe2d_surface_fill_round_rect(&s, 5, 5, 20, 20, 100, BLUE);
    expect(15, 5, BLUE);
    expect(15, 15, BLUE);
    expect(5, 5, SENTINEL);
    expect(24, 5, SENTINEL);
    expect(5, 24, SENTINEL);
    expect(24, 24, SENTINEL);
}

void test_polygons() {
    reset();
    VxpeSurface565 s = make_surface();
    vxpe2d_surface_fill_triangle(&s, 2, 2, 20, 2, 11, 18, RED);
    expect(2, 2, RED);
    expect(20, 2, RED);
    expect(11, 7, RED);
    expect(11, 17, RED);
    expect(1, 9, SENTINEL);
    expect(21, 9, SENTINEL);
    expect(11, 19, SENTINEL);

    reset();
    vxpe2d_surface_triangle(&s, 2, 2, 20, 2, 11, 18, GREEN);
    expect(2, 2, GREEN);
    expect(20, 2, GREEN);
    expect(11, 18, GREEN);
    expect(11, 7, SENTINEL);
    expect(20, 10, SENTINEL);

    /* Concave L-shape: the notch must stay empty. */
    reset();
    const int16_t l_shape[12] = {
        2, 2, 15, 2, 15, 8, 8, 8, 8, 15, 2, 15};
    vxpe2d_surface_fill_polygon(&s, l_shape, 6, BLUE);
    expect(5, 5, BLUE);
    expect(12, 5, BLUE);
    expect(5, 12, BLUE);
    expect(12, 12, SENTINEL);
    expect(16, 5, SENTINEL);
    expect(4, 16, SENTINEL);

    reset();
    vxpe2d_surface_polygon(&s, l_shape, 6, WHITE);
    expect(2, 2, WHITE);
    expect(15, 2, WHITE);
    expect(8, 8, WHITE);
    expect(5, 5, SENTINEL);

    /* A flat polygon becomes a single span; an over-capacity polygon is a no-op. */
    reset();
    const int16_t flat[6] = {2, 3, 10, 3, 6, 3};
    vxpe2d_surface_fill_polygon(&s, flat, 3, RED);
    for (int x = 2; x <= 10; ++x) expect(x, 3, RED);

    reset();
    int16_t too_many[VXPE2D_POLYGON_MAX_VERTICES * 2 + 4];
    for (int i = 0; i < VXPE2D_POLYGON_MAX_VERTICES + 2; ++i) {
        too_many[i * 2] = static_cast<int16_t>(i);
        too_many[i * 2 + 1] = 20;
    }
    vxpe2d_surface_fill_polygon(&s, too_many, VXPE2D_POLYGON_MAX_VERTICES + 2, RED);
    for (int i = 0; i < W * H; ++i) assert(fb[i] == SENTINEL);
}

void test_alpha_and_blend() {
    const uint16_t background = 0x8410u;
    for (int i = 0; i < W * H; ++i) fb[i] = background;

    VxpeSurface565 s = make_surface();
    vxpe2d_surface_set_alpha(&s, 128);
    vxpe2d_surface_fill_rect(&s, 1, 1, 1, 1, RED);
    expect(1, 1, blend_alpha(background, RED, 128));
    expect(0, 1, background);

    vxpe2d_surface_set_alpha(&s, 0);
    vxpe2d_surface_fill_rect(&s, 2, 2, 2, 2, BLUE);
    for (int y = 2; y < 4; ++y) for (int x = 2; x < 4; ++x) expect(x, y, background);

    reset();
    for (int i = 0; i < W * H; ++i) fb[i] = background;
    vxpe2d_surface_set_alpha(&s, 255);
    vxpe2d_surface_set_blend(&s, VXPE_BLEND_ADD);
    vxpe2d_surface_pixel(&s, 4, 4, GREEN);
    expect(4, 4, blend_add(background, GREEN, 255));

    vxpe2d_surface_set_blend(&s, VXPE_BLEND_MULTIPLY);
    vxpe2d_surface_pixel(&s, 5, 4, RED);
    expect(5, 4, blend_multiply(background, RED, 255));

    /* 3x3 outline touches each border pixel once, not twice, under alpha. */
    reset();
    for (int i = 0; i < W * H; ++i) fb[i] = background;
    vxpe2d_surface_set_alpha(&s, 128);
    vxpe2d_surface_set_blend(&s, VXPE_BLEND_ALPHA);
    vxpe2d_surface_rect(&s, 10, 10, 3, 3, WHITE);
    const uint16_t once = blend_alpha(background, WHITE, 128);
    for (int x = 10; x <= 12; ++x) {
        expect(x, 10, once);
        expect(x, 12, once);
    }
    expect(10, 11, once);
    expect(12, 11, once);
    expect(11, 11, background);

    /* Fill circle shares no span rows, so its centre is blended once. */
    reset();
    for (int i = 0; i < W * H; ++i) fb[i] = background;
    vxpe2d_surface_fill_circle(&s, 20, 20, 5, GREEN);
    expect(20, 20, blend_alpha(background, GREEN, 128));
}

void test_stride() {
    uint16_t padded[20 * 10];
    for (int i = 0; i < 20 * 10; ++i) padded[i] = SENTINEL;

    VxpeSurface565 s;
    vxpe2d_surface_init(&s, padded, 10, 5, 20);
    assert(s.stride == 20);
    vxpe2d_surface_fill_rect(&s, 0, 0, 10, 5, RED);
    for (int y = 0; y < 5; ++y) {
        for (int x = 0; x < 20; ++x) {
            assert(padded[y * 20 + x] == (x < 10 ? RED : SENTINEL));
        }
    }
    for (int i = 5 * 20; i < 10 * 20; ++i) assert(padded[i] == SENTINEL);

    VxpeSurface565 zero_stride;
    vxpe2d_surface_init(&zero_stride, padded, 10, 5, 0);
    assert(zero_stride.stride == 10);
}

} // namespace

int main() {
    test_init_and_clip();
    test_lines();
    test_rectangles();
    test_circles();
    test_ellipses();
    test_rounded_rectangles();
    test_polygons();
    test_alpha_and_blend();
    test_stride();
    puts("PASS: VxpSurface2D clip, span, vector primitives, alpha/blend and stride");
    return 0;
}
