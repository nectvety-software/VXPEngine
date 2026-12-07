/*
 * VxpBlend2D regression: the module claims to be Pixelorama's blend cases at
 * RGB565 depth, so the gate is "the integer result is the shader's result,
 * rounded to the channel it fits in" - measured against the float formulas for
 * every pair of channel values, not against a hand-picked sample. It also pins
 * the four legacy modes to the blitter's historic bit patterns, because a shared
 * module that quietly changes an existing game's output is worse than no module.
 */
#include "graphics/VxpBlend2D.h"
#include "graphics/VxpPalette2D.h"
#include "graphics/VxpRender2D.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

constexpr int W = 240;
constexpr int H = 320;
constexpr int BIG = 400;      /* oversized layer, deliberately bigger than QVGA */
uint16_t fb[W * H];
uint16_t big[BIG * BIG];
uint16_t via_blit[W * H];
int failures = 0;
int worst_channel_error = 0;
int reported_channel_failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

int ch_r(uint16_t c) { return (c >> 11) & 31; }
int ch_g(uint16_t c) { return (c >> 5) & 63; }
int ch_b(uint16_t c) { return c & 31; }

uint16_t mk(int r, int g, int b) {
    return static_cast<uint16_t>(((r & 31) << 11) | ((g & 63) << 5) | (b & 31));
}

/* Fill a w x h block of the oversized buffer the way the renderer reads it: one
 * row per stride. Filling the first w*h entries densely instead leaves every
 * row past the first made of whatever an earlier test parked at that offset,
 * which then fails for reasons that have nothing to do with the mode. */
void fill_big(int w, int h, int stride, uint16_t color) {
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) big[y * stride + x] = color;
    }
}

/* Pixelorama's shader, in double, at normalised depth. The reference exists only
 * to grade the integer path; nothing in the core calls it. */
double ref_norm(int mode, double x, double y) {
    switch (mode) {
        case VXPE_BLEND_DARKEN: return x < y ? x : y;
        case VXPE_BLEND_LIGHTEN: return x > y ? x : y;
        case VXPE_BLEND_MULTIPLY: return x * y;
        case VXPE_BLEND_ADD: return x + y;
        case VXPE_BLEND_LINEAR_BURN: return x + y - 1.0;
        case VXPE_BLEND_SCREEN: return 1.0 - (1.0 - x) * (1.0 - y);
        case VXPE_BLEND_SUBTRACT: return x - y;
        case VXPE_BLEND_DIFFERENCE: return std::fabs(x - y);
        case VXPE_BLEND_EXCLUSION: return x + y - 2.0 * x * y;
        case VXPE_BLEND_COLOR_BURN: return y <= 0.0 ? 0.0 : 1.0 - (1.0 - x) / y;
        case VXPE_BLEND_COLOR_DODGE:
            return y >= 1.0 ? (x > 0.0 ? 1.0 : 0.0) : x / (1.0 - y);
        case VXPE_BLEND_DIVIDE:
            return y <= 0.0 ? (x > 0.0 ? 1.0 : 0.0) : x / y;
        case VXPE_BLEND_OVERLAY:
            return (std::round(x) == 0.0) ? 2.0 * x * y
                                          : 1.0 - 2.0 * (1.0 - y) * (1.0 - x);
        case VXPE_BLEND_HARD_LIGHT:
            return (std::round(y) == 0.0) ? 2.0 * x * y
                                          : 1.0 - 2.0 * (1.0 - y) * (1.0 - x);
        case VXPE_BLEND_SOFT_LIGHT:
            if (std::round(x) == 0.0) return 2.0 * x * y + x * x * (1.0 - 2.0 * y);
            return std::sqrt(x) * (2.0 * y - 1.0) + 2.0 * x * (1.0 - y);
        default: return y;  /* COPY / ALPHA */
    }
}

const char* mode_label(int mode) {
    switch (mode) {
        case VXPE_BLEND_DARKEN: return "darken";
        case VXPE_BLEND_LIGHTEN: return "lighten";
        case VXPE_BLEND_MULTIPLY: return "multiply";
        case VXPE_BLEND_ADD: return "add";
        case VXPE_BLEND_LINEAR_BURN: return "linear burn";
        case VXPE_BLEND_SCREEN: return "screen";
        case VXPE_BLEND_SUBTRACT: return "subtract";
        case VXPE_BLEND_DIFFERENCE: return "difference";
        case VXPE_BLEND_EXCLUSION: return "exclusion";
        case VXPE_BLEND_COLOR_BURN: return "color burn";
        case VXPE_BLEND_COLOR_DODGE: return "color dodge";
        case VXPE_BLEND_DIVIDE: return "divide";
        case VXPE_BLEND_OVERLAY: return "overlay";
        case VXPE_BLEND_HARD_LIGHT: return "hard light";
        case VXPE_BLEND_SOFT_LIGHT: return "soft light";
        default: return "copy";
    }
}

void note_err(int mode, int M, int b, int s, int got) {
    const double want_norm = ref_norm(mode, static_cast<double>(b) / M,
                                      static_cast<double>(s) / M);
    const int want = static_cast<int>(std::lround(want_norm * M));
    const int clamped = want < 0 ? 0 : (want > M ? M : want);
    const int d = got > clamped ? got - clamped : clamped - got;
    if (d > worst_channel_error) worst_channel_error = d;
    if (d > 1 && reported_channel_failures < 8) {
        std::printf("FAIL: %s (M=%d) base %d blend %d -> %d, float formula gives %d\n",
                    mode_label(mode), M, b, s, got, clamped);
        ++reported_channel_failures;
        ++failures;
    }
}

/* Exhaustive over each channel's own domain: 32x32 for R and B, 64x64 for G, so
 * every reciprocal and sqrt table entry is exercised, including the s == 0 and
 * s == M corners where the shader divides by zero and clamps. */
void test_separable_exact() {
    static const int modes[] = {
        VXPE_BLEND_COPY, VXPE_BLEND_ALPHA, VXPE_BLEND_DARKEN, VXPE_BLEND_MULTIPLY,
        VXPE_BLEND_COLOR_BURN, VXPE_BLEND_LINEAR_BURN, VXPE_BLEND_LIGHTEN,
        VXPE_BLEND_SCREEN, VXPE_BLEND_COLOR_DODGE, VXPE_BLEND_ADD,
        VXPE_BLEND_OVERLAY, VXPE_BLEND_SOFT_LIGHT, VXPE_BLEND_HARD_LIGHT,
        VXPE_BLEND_DIFFERENCE, VXPE_BLEND_EXCLUSION, VXPE_BLEND_SUBTRACT,
        VXPE_BLEND_DIVIDE
    };
    const int mode_count = static_cast<int>(sizeof(modes) / sizeof(modes[0]));
    int pairs = 0;
    for (int m = 0; m < mode_count; ++m) {
        const int mode = modes[m];
        for (int M = 31; M <= 63; M += 32) {
            for (int b = 0; b <= M; ++b) {
                for (int s = 0; s <= M; ++s) {
                    const uint16_t backdrop = mk(M == 31 ? b : 0, M == 63 ? b : 0, 0);
                    const uint16_t blend = mk(M == 31 ? s : 0, M == 63 ? s : 0, 0);
                    const uint16_t got = vxpe_blend565(backdrop, blend,
                                                       static_cast<uint8_t>(mode));
                    note_err(mode, M, b, s, M == 31 ? ch_r(got) : ch_g(got));
                    ++pairs;
                }
            }
        }
    }
    check(worst_channel_error <= 1,
          "every separable mode is within 1 LSB of the float formula");
    std::printf("  separable sweep: %d channel pairs, worst error %d LSB\n",
                pairs, worst_channel_error);
}

void test_named_values() {
    /* Hand-checked against the shader text, so two modes that were implemented
     * by swapping their arguments cannot pass the sweep by agreeing with each
     * other. */
    check(vxpe_blend565(mk(21, 42, 21), mk(10, 0, 0), VXPE_BLEND_DARKEN) == mk(10, 0, 0),
          "darken keeps the darker of each channel");
    check(vxpe_blend565(mk(21, 42, 21), mk(10, 0, 0), VXPE_BLEND_LIGHTEN) == mk(21, 42, 21),
          "lighten keeps the lighter of each channel");
    check(vxpe_blend565(mk(31, 63, 31), mk(10, 20, 10), VXPE_BLEND_MULTIPLY) == mk(10, 20, 10),
          "multiply by white is the identity");
    check(vxpe_blend565(mk(0, 0, 0), mk(10, 20, 10), VXPE_BLEND_SCREEN) == mk(10, 20, 10),
          "screen over black is the identity");
    check(vxpe_blend565(mk(16, 32, 16), mk(31, 63, 31), VXPE_BLEND_SCREEN) == mk(31, 63, 31),
          "screen with a fully lit blend saturates");
    check(vxpe_blend565(mk(10, 20, 10), mk(10, 20, 10), VXPE_BLEND_DIFFERENCE) == mk(0, 0, 0),
          "difference of identical colours is black");
    check(vxpe_blend565(mk(4, 8, 4), mk(20, 40, 20), VXPE_BLEND_SUBTRACT) == mk(0, 0, 0),
          "subtract clamps at zero instead of wrapping");
    check(vxpe_blend565(mk(20, 40, 20), mk(4, 8, 4), VXPE_BLEND_SUBTRACT) == mk(16, 32, 16),
          "subtract is backdrop minus blend, not the other way round");
    check(vxpe_blend565(mk(31, 63, 31), mk(31, 63, 31), VXPE_BLEND_EXCLUSION) == mk(0, 0, 0),
          "exclusion of two whites is black");
    check(vxpe_blend565(mk(8, 16, 8), mk(0, 0, 0), VXPE_BLEND_COLOR_BURN) == mk(0, 0, 0),
          "color burn with an empty blend channel is black");
    check(vxpe_blend565(mk(8, 16, 8), mk(31, 63, 31), VXPE_BLEND_COLOR_BURN) == mk(8, 16, 8),
          "color burn with a fully lit blend is the identity");
    check(vxpe_blend565(mk(8, 16, 8), mk(31, 63, 31), VXPE_BLEND_COLOR_DODGE) == mk(31, 63, 31),
          "color dodge with a fully lit blend blows out");
    check(vxpe_blend565(mk(8, 16, 8), mk(0, 0, 0), VXPE_BLEND_COLOR_DODGE) == mk(8, 16, 8),
          "color dodge with an empty blend is the identity");
    check(vxpe_blend565(mk(8, 16, 8), mk(0, 0, 0), VXPE_BLEND_DIVIDE) == mk(31, 63, 31),
          "divide by an empty channel saturates");
    check(vxpe_blend565(mk(0, 0, 0), mk(0, 0, 0), VXPE_BLEND_DIVIDE) == mk(0, 0, 0),
          "black divided by an empty channel stays black");
    /* Overlay and hard light are the shader's doubled branches, not the plain
     * multiply/screen they are often mis-transcribed as: the first run of the
     * sweep compared against the float formulas and lost up to a whole channel
     * range, so these values are pinned by hand as well. */
    check(vxpe_blend565(mk(15, 30, 15), mk(20, 40, 20), VXPE_BLEND_OVERLAY) == mk(19, 38, 19),
          "overlay is 2*base*blend while the base is under half lit");
    check(vxpe_blend565(mk(15, 30, 15), mk(20, 40, 20), VXPE_BLEND_MULTIPLY) == mk(10, 19, 10),
          "the same pair under plain multiply is half as lit, so the two are distinct");
    check(vxpe_blend565(mk(16, 32, 16), mk(20, 40, 20), VXPE_BLEND_OVERLAY) == mk(20, 40, 20),
          "the first base above half lit flips overlay to 1 - 2*(1-b)*(1-s)");
    check(vxpe_blend565(mk(16, 32, 16), mk(20, 40, 20), VXPE_BLEND_SCREEN) == mk(26, 52, 26),
          "screen is the undoubled form, so the flip is not a switch to screen");
    check(vxpe_blend565(mk(15, 30, 15), mk(20, 40, 20), VXPE_BLEND_HARD_LIGHT) == mk(20, 39, 20),
          "hard light reads the blend channel for its branch, so it flips where overlay holds");
    check(vxpe_blend565(mk(0, 0, 0), mk(31, 63, 31), VXPE_BLEND_HARD_LIGHT) == mk(31, 63, 31),
          "hard light is driven by the blend: a lit blend screens a black base");
    check(vxpe_blend565(mk(0, 0, 0), mk(31, 63, 31), VXPE_BLEND_OVERLAY) == mk(0, 0, 0),
          "the same pair stays black under overlay, so the two are distinct modes");
    /* Soft light's extremes are the classic ones: the empty blend squares the
     * base, the fully lit blend brightens it toward sqrt, and neither reaches an
     * endpoint the base was not already at. */
    check(vxpe_blend565(mk(8, 16, 8), mk(0, 0, 0), VXPE_BLEND_SOFT_LIGHT) == mk(2, 4, 2),
          "soft light with an empty blend squares the base instead of crushing it to black");
    check(vxpe_blend565(mk(8, 16, 8), mk(31, 63, 31), VXPE_BLEND_SOFT_LIGHT) == mk(14, 28, 14),
          "a fully lit blend brightens toward sqrt but stops short of white");
    check(vxpe_blend565(mk(0, 0, 0), mk(20, 40, 20), VXPE_BLEND_SOFT_LIGHT) == mk(0, 0, 0) &&
              vxpe_blend565(mk(31, 63, 31), mk(20, 40, 20), VXPE_BLEND_SOFT_LIGHT) ==
                  mk(31, 63, 31),
          "soft light leaves black and black-with-white where they are");
    check(vxpe_blend565(mk(8, 16, 8), mk(24, 48, 24), 200) == mk(24, 48, 24),
          "an id past the table behaves like NORMAL: the blend lands on the target");
    /* Soft light must actually be softer than hard light at the same pair, or the
     * sqrt branch was never taken. */
    int softer = 0;
    for (int b = 1; b < 31; ++b) {
        const uint16_t base = mk(b, 2 * b, b);
        const uint16_t lit = mk(24, 48, 24);
        const int sl = ch_r(vxpe_blend565(base, lit, VXPE_BLEND_SOFT_LIGHT));
        const int hl = ch_r(vxpe_blend565(base, lit, VXPE_BLEND_HARD_LIGHT));
        const int or_ = ch_r(vxpe_blend565(base, lit, VXPE_BLEND_OVERLAY));
        if (sl != hl || sl != or_) ++softer;
    }
    check(softer > 20, "soft light differs from hard light and overlay on most bases");
}

void test_hsl_modes() {
    const uint16_t red = mk(31, 0, 0);
    const uint16_t black = mk(0, 0, 0);
    const uint16_t grey = mk(15, 31, 15);
    const uint16_t blue = mk(0, 0, 31);

    check(vxpe_blend565(black, red, VXPE_BLEND_HUE) == black,
          "hue from a base with no lightness stays black");
    check(vxpe_blend565(red, black, VXPE_BLEND_LUMINOSITY) == black,
          "luminosity from black drains any hue");

    const uint16_t desat = vxpe_blend565(red, grey, VXPE_BLEND_SATURATION);
    check(ch_r(desat) == ch_b(desat),
          "saturation from a grey blend desaturates the base to a grey");

    const uint16_t colored = vxpe_blend565(grey, red, VXPE_BLEND_COLOR);
    check(ch_r(colored) > ch_b(colored) && ch_r(colored) > ch_g(colored),
          "color mode paints the base grey with the blend's hue");
    VxpeHls base_hls, out_hls;
    vxpe_pal_hls(grey, &base_hls);
    vxpe_pal_hls(colored, &out_hls);
    const int l_delta = out_hls.l > base_hls.l ? out_hls.l - base_hls.l
                                               : base_hls.l - out_hls.l;
    check(l_delta <= 1, "color mode preserves the base luminosity within 1/255");

    vxpe_pal_hls(vxpe_blend565(grey, blue, VXPE_BLEND_HUE), &out_hls);
    check(out_hls.s == base_hls.s, "hue mode leaves the base saturation untouched");

    /* Hue must come from the blend and not the base: two different bases with
     * the same saturation and lightness must converge on one hue family. */
    const uint16_t from_red = vxpe_blend565(mk(20, 10, 10), red, VXPE_BLEND_HUE);
    const uint16_t from_blue = vxpe_blend565(mk(10, 10, 20), red, VXPE_BLEND_HUE);
    check(from_red == from_blue,
          "hue mode depends only on the base's saturation and lightness");

    for (int i = 0; i < 32; ++i) {
        const uint16_t probe = mk(i, (i * 2) & 63, 31 - i);
        VxpeHls h;
        vxpe_pal_hls(probe, &h);
        const uint16_t back = vxpe_pal_from_hls(&h);
        const int dr = std::abs(ch_r(back) - ch_r(probe));
        const int dg = std::abs(ch_g(back) - ch_g(probe));
        const int db = std::abs(ch_b(back) - ch_b(probe));
        if (dr > 2 || dg > 2 || db > 2) {
            check(false, "hls round trip stays within 2 LSB");
            return;
        }
    }
    check(true, "hls round trip stays within 2 LSB");
}

void test_coverage() {
    const uint16_t backdrop = mk(10, 20, 10);
    const uint16_t source = mk(30, 60, 30);
    check(vxpe_blend_cover565(backdrop, source, VXPE_BLEND_SCREEN, 0) == backdrop,
          "zero coverage leaves the target untouched");
    check(vxpe_blend_cover565(backdrop, source, VXPE_BLEND_SCREEN, 255) ==
              vxpe_blend565(backdrop, source, VXPE_BLEND_SCREEN),
          "full coverage is the bare mode");
    const uint16_t half = vxpe_blend_cover565(backdrop, source, VXPE_BLEND_COPY, 128);
    check(ch_r(half) >= 20 && ch_r(half) <= 21,
          "half coverage of a copy is the channel midpoint");
    /* The exact values at an asymmetric coverage are the ones that catch a lerp
     * with the two weights swapped: at 128 both weights are equal, so the bug is
     * invisible there and only shows off the centre. */
    const uint16_t quarter = vxpe_blend_cover565(backdrop, source, VXPE_BLEND_COPY, 64);
    check(ch_r(quarter) == 15 && ch_g(quarter) == 30,
          "a quarter coverage sits a quarter of the way from target to source");
    const uint16_t three_quarter = vxpe_blend_cover565(backdrop, source,
                                                       VXPE_BLEND_COPY, 192);
    check(ch_r(three_quarter) == 25,
          "three-quarters coverage leans to the source, not back to the target");
    check(ch_r(quarter) < ch_r(three_quarter),
          "raising coverage moves the result toward the source monotonically");
    const uint16_t screened = vxpe_blend_cover565(backdrop, source, VXPE_BLEND_SCREEN, 128);
    const uint16_t copied = vxpe_blend_cover565(backdrop, source, VXPE_BLEND_COPY, 128);
    check(screened != copied, "coverage does not collapse a screen layer into a copy");
}

/* A small framebuffer wrapped in a guard band, for the clamps. A renderer that
 * forgets the right/bottom clip writes past the end of the buffer, which is not a
 * wrong pixel but memory corruption - and no assertion inside the buffer can see
 * it. Filling the band with a sentinel turns "did anything land out there" into a
 * checkable fact, and bounds the damage so the test itself survives the failure. */
constexpr int PW = 24, PH = 24;
constexpr int GUARD = 1024;
constexpr uint16_t SENTINEL = 0xA5A5u;
uint16_t guarded[GUARD + PW * PH + GUARD];
uint16_t* const gfb = guarded + GUARD;

int guard_dirty() {
    int dirty = 0;
    for (int i = 0; i < GUARD; ++i) {
        if (guarded[i] != SENTINEL) ++dirty;
        if (guarded[GUARD + PW * PH + i] != SENTINEL) ++dirty;
    }
    return dirty;
}

int painted_in_guarded() {
    int painted = 0;
    for (int i = 0; i < PW * PH; ++i) if (gfb[i] == mk(31, 63, 31)) ++painted;
    return painted;
}

void test_framebuffer_overrun_guards() {
    /* A 40x40 layer at (10, 10) inside a 24x24 target: the intersection is
     * 14x14, so everything past it must be dropped. */
    std::memset(guarded, 0xA5, sizeof(guarded));
    fill_big(40, 40, 40, mk(31, 63, 31));
    VxpeBlendOp op = {};
    op.mode = VXPE_BLEND_COPY;
    op.coverage = 255;
    vxpe2d_blend_rect(gfb, PW, PH, big, 40, 40, 40, 10, 10, &op);
    check(painted_in_guarded() == 14 * 14,
          "only the part of the layer inside the framebuffer is painted");
    check(guard_dirty() == 0,
          "the guard band either side is untouched: nothing wrote past the frame");

    /* The indexed entry point carries its own copy of the same four clamps. */
    uint8_t idx[40 * 40];
    for (int i = 0; i < 40 * 40; ++i) idx[i] = 1;
    VxpePalette2D p;
    vxpe_pal_reset(&p);
    vxpe_pal_add(&p, mk(0, 0, 0));
    vxpe_pal_add(&p, mk(31, 63, 31));
    std::memset(guarded, 0xA5, sizeof(guarded));
    vxpe2d_blend_rect_pal(gfb, PW, PH, idx, 40, 40, 40, &p, 0, 10, 10, &op);
    check(painted_in_guarded() == 14 * 14, "the indexed layer paints exactly the intersection");
    check(guard_dirty() == 0, "an indexed layer is clipped the same way");

    /* And a layer entirely off screen must write nothing at all, in either
     * direction, including the negative one. */
    std::memset(guarded, 0xA5, sizeof(guarded));
    vxpe2d_blend_rect(gfb, PW, PH, big, 40, 40, 40, PW + 3, PH + 5, &op);
    vxpe2d_blend_rect_pal(gfb, PW, PH, idx, 40, 40, 40, &p, 0, -40, -40, &op);
    check(guard_dirty() == 0 && painted_in_guarded() == 0,
          "layers fully off either edge leave the frame and its band alone");
}

void test_rect_clip_and_mask() {
    VxpeBlendOp op = {};
    op.mode = VXPE_BLEND_COPY;
    op.coverage = 255;

    std::memset(fb, 0, sizeof(fb));
    for (int i = 0; i < BIG * BIG; ++i) big[i] = mk(31, 63, 31);
    /* A layer bigger than the screen, drawn from off the top-left corner: the
     * clipped result must cover the whole visible area and read no further than
     * the source stride allows. */
    vxpe2d_blend_rect(fb, W, H, big, BIG, BIG, BIG, -50, -60, &op);
    int white = 0;
    for (int i = 0; i < W * H; ++i) if (fb[i] == mk(31, 63, 31)) ++white;
    check(white == W * H, "an oversized layer fills the clipped rectangle completely");

    std::memset(fb, 0, sizeof(fb));
    uint8_t mask[16 * 16 / 8];
    std::memset(mask, 0, sizeof(mask));
    mask[0] = 0x80;  /* only the first pixel of row 0 is visible */
    fill_big(16, 16, 16, mk(31, 63, 31));
    VxpeBlendOp masked = {};
    masked.mode = VXPE_BLEND_COPY;
    masked.coverage = 255;
    masked.mask = mask;
    vxpe2d_blend_rect(fb, W, H, big, 16, 16, 16, 100, 100, &masked);
    check(fb[100 * W + 100] == mk(31, 63, 31), "the mask's set bit draws");
    int touched = 0;
    for (int i = 0; i < W * H; ++i) if (fb[i] != mk(0, 0, 0)) ++touched;
    check(touched == 1, "and nothing else in the 16x16 block draws");

    std::memset(fb, 0, sizeof(fb));
    masked.opaque = 1;
    vxpe2d_blend_rect(fb, W, H, big, 16, 16, 16, 100, 100, &masked);
    touched = 0;
    for (int i = 0; i < W * H; ++i) if (fb[i] != mk(0, 0, 0)) ++touched;
    check(touched == 16 * 16, "the opaque flag overrides the mask");

    test_framebuffer_overrun_guards();

    for (int i = 0; i < W * H; ++i) fb[i] = mk(3, 3, 3);
    VxpeBlendOp none = {};
    none.mode = VXPE_BLEND_MULTIPLY;
    none.coverage = 0;
    vxpe2d_blend_rect(fb, W, H, big, 16, 16, 16, 0, 0, &none);
    check(fb[0] == mk(3, 3, 3), "zero coverage writes nothing");

    /* "stride 0 means the rows are packed at the layer width" is only observable
     * with content that differs row to row: a uniform layer reads the same however
     * the stride is interpreted. */
    uint16_t packed[8 * 6];
    for (int y = 0; y < 6; ++y) {
        for (int x = 0; x < 8; ++x) packed[y * 8 + x] = mk(4 * y + 1, 4 * x + 1, 4 * (5 - y) + 1);
    }
    std::memset(fb, 0, sizeof(fb));
    VxpeBlendOp packed_op = op;
    vxpe2d_blend_rect(fb, W, H, packed, 8, 6, 0, 30, 40, &packed_op);
    int stride_bad = 0;
    for (int y = 0; y < 6; ++y) {
        for (int x = 0; x < 8; ++x) {
            if (fb[(40 + y) * W + 30 + x] != packed[y * 8 + x]) ++stride_bad;
        }
    }
    check(stride_bad == 0, "a stride of zero packs the rows at the layer width, not at 0");

    vxpe2d_blend_rect(nullptr, W, H, big, 4, 4, 4, 0, 0, &op);
    vxpe2d_blend_rect(fb, W, H, nullptr, 4, 4, 4, 0, 0, &op);
    vxpe2d_blend_rect(fb, W, H, big, 0, 4, 4, 0, 0, &op);
    vxpe2d_blend_rect(fb, W, H, big, 4, 4, 4, W + 10, H + 10, &op);
    check(true, "degenerate rect arguments are survived");
}

bool owned_at(int x, int y, int coverage) {
    return coverage > static_cast<int>(vxpe_bayer4[(y & 3) * 4 + (x & 3)]) * 17;
}

void test_dither_phase_matches_blitter() {
    /* One matrix per frame, proven rather than asserted in prose: the same
     * coverage through the blitter's dither path and through a blend layer must
     * own exactly the same screen cells. */
    std::memset(fb, 0, sizeof(fb));
    fill_big(64, 64, BIG, mk(31, 63, 31));

    VxpeSprite565 sprite = {};
    sprite.pixels = big;
    sprite.width = 64;
    sprite.height = 64;
    sprite.stride = BIG;
    sprite.opaque = 1;
    VxpeBlit565 blit = {};
    blit.dst_x = 40;
    blit.dst_y = 50;
    blit.alpha = 128;
    blit.blend = VXPE_BLEND_COPY;
    blit.tint565 = 0xFFFFu;   /* a zero tint would tint the whole layer to black */
    blit.dither = 1;
    vxpe2d_blit(fb, W, H, &sprite, &blit);
    std::memcpy(via_blit, fb, sizeof(fb));

    std::memset(fb, 0, sizeof(fb));
    VxpeBlendOp op = {};
    op.mode = VXPE_BLEND_COPY;
    op.coverage = 128;
    op.dither = 1;
    vxpe2d_blend_rect(fb, W, H, big, 64, 64, BIG, 40, 50, &op);

    int diff = 0;
    for (int i = 0; i < W * H; ++i) if (fb[i] != via_blit[i]) ++diff;
    check(diff == 0, "a dithered blend layer owns exactly the cells the blitter owns");

    int owned = 0;
    for (int i = 0; i < W * H; ++i) if (fb[i] != mk(0, 0, 0)) ++owned;
    /* Coverage 128 with threshold level*17: levels 0..7 own the cell, so half of
     * the 64x64 block. */
    check(owned == 2048, "half the cells are owned at coverage 128");

    /* The phase is anchored to the screen, not to the layer: moving the layer one
     * pixel right must not move the pattern within the overlap. */
    std::memset(fb, 0, sizeof(fb));
    vxpe2d_blend_rect(fb, W, H, big, 64, 64, BIG, 41, 50, &op);
    int phase_off = 0;
    for (int y = 50; y < 114; ++y) {
        for (int x = 41; x < 104; ++x) {
            const bool now = fb[y * W + x] != mk(0, 0, 0);
            if (now != owned_at(x, y, 128)) ++phase_off;
            if (now != (via_blit[y * W + x] != mk(0, 0, 0))) ++phase_off;
        }
    }
    check(phase_off == 0, "the dither phase stays anchored to screen coordinates");
    check(fb[50 * W + 40] == mk(0, 0, 0), "the shifted layer leaves its old first column empty");
}

void test_palette_layer() {
    VxpePalette2D p;
    vxpe_pal_reset(&p);
    vxpe_pal_add(&p, mk(0, 0, 0));   /* 0 */
    vxpe_pal_add(&p, mk(31, 0, 0));  /* 1 */
    vxpe_pal_add(&p, mk(0, 63, 0));  /* 2 */
    uint8_t index[8 * 8];
    for (int i = 0; i < 64; ++i) index[i] = static_cast<uint8_t>(1 + (i & 1));

    /* DARKEN over a mid-green base with a two-colour palette layer: darken is a
     * per-channel min, so nothing off-palette can appear - the pixel-art case for
     * putting a blend layer under an indexed sprite instead of expanding it. */
    const uint16_t base = mk(0, 31, 0);
    for (int i = 0; i < W * H; ++i) fb[i] = base;
    VxpeBlendOp op = {};
    op.mode = VXPE_BLEND_DARKEN;
    op.coverage = 255;
    vxpe2d_blend_rect_pal(fb, W, H, index, 8, 8, 0, &p, 0, 10, 10, &op);
    int off_palette = 0;
    for (int i = 0; i < W * H; ++i) {
        if (fb[i] != mk(0, 0, 0) && fb[i] != mk(31, 0, 0) &&
            fb[i] != mk(0, 63, 0) && fb[i] != base) ++off_palette;
    }
    check(off_palette == 0, "a darken layer over a palette base invents no colour");
    check(fb[10 * W + 10] == mk(0, 0, 0), "darken with the red entry yields black");
    check(fb[10 * W + 11] == base, "darken with the green entry leaves the base green");
    check(fb[9 * W + 9] == base, "outside the 8x8 block nothing changed");

    /* An index past the palette end must be skipped, not read out of bounds. */
    index[0] = 40;
    for (int i = 0; i < W * H; ++i) fb[i] = base;
    vxpe2d_blend_rect_pal(fb, W, H, index, 8, 8, 0, &p, 0, 10, 10, &op);
    check(fb[10 * W + 10] == base, "an out-of-range index leaves the target alone");

    /* The transparent index must be skipped even when it is a real palette entry.
     */
    for (int i = 0; i < 64; ++i) index[i] = 0;
    for (int i = 0; i < W * H; ++i) fb[i] = base;
    vxpe2d_blend_rect_pal(fb, W, H, index, 8, 8, 0, &p, 0, 10, 10, &op);
    int changed = 0;
    for (int i = 0; i < W * H; ++i) if (fb[i] != base) ++changed;
    check(changed == 0, "the transparent index punches no holes and paints nothing");

    /* The optional 1-bit visibility mask on an indexed layer: MSB-first, and the
     * opaque flag overrides it, exactly like VxpeSprite565. Inverting this test is
     * invisible to the RGB565 layer's own mask case, so the indexed path needs
     * one of its own. */
    uint8_t pal_mask[8];
    std::memset(pal_mask, 0, sizeof(pal_mask));
    pal_mask[0] = 0x80u;              /* pixel (0, 0) */
    pal_mask[7] = 0x01u;              /* pixel (7, 7), bit 63 */
    for (int i = 0; i < 64; ++i) index[i] = 1;
    VxpeBlendOp masked_pal = op;
    masked_pal.mask = pal_mask;
    masked_pal.opaque = 0;
    for (int i = 0; i < W * H; ++i) fb[i] = base;
    vxpe2d_blend_rect_pal(fb, W, H, index, 8, 8, 0, &p, 0, 10, 10, &masked_pal);
    int holes = 0;
    for (int i = 0; i < W * H; ++i) if (fb[i] != base) ++holes;
    check(holes == 2, "an indexed layer's mask draws only the two bits that are set");
    check(fb[10 * W + 10] == mk(0, 0, 0) && fb[17 * W + 17] == mk(0, 0, 0),
          "the two set bits are the block's first and last pixel, MSB-first");
    masked_pal.opaque = 1;
    for (int i = 0; i < W * H; ++i) fb[i] = base;
    vxpe2d_blend_rect_pal(fb, W, H, index, 8, 8, 0, &p, 0, 10, 10, &masked_pal);
    holes = 0;
    for (int i = 0; i < W * H; ++i) if (fb[i] != base) ++holes;
    check(holes == 64, "the opaque flag ignores the mask on an indexed layer too");

    /* stride 0 on the indexed entry point, with rows that differ so the
     * interpretation is observable. */
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) index[y * 8 + x] = static_cast<uint8_t>(1 + (y & 1));
    }
    std::memset(fb, 0, sizeof(fb));
    VxpeBlendOp copy_op = op;
    copy_op.mode = VXPE_BLEND_COPY;
    vxpe2d_blend_rect_pal(fb, W, H, index, 8, 8, 0, &p, 0, 50, 60, &copy_op);
    int rows_right = 0;
    for (int y = 0; y < 8; ++y) {
        const uint16_t want = p.color[1 + (y & 1)];
        for (int x = 0; x < 8; ++x) {
            if (fb[(60 + y) * W + 50 + x] == want) ++rows_right;
        }
    }
    check(rows_right == 64, "the indexed entry point reads stride 0 as the layer width too");

    std::memset(fb, 0, sizeof(fb));
    vxpe2d_blend_rect_pal(fb, W, H, index, 8, 8, 0, nullptr, 0, 0, 0, &op);
    vxpe2d_blend_rect_pal(nullptr, W, H, index, 8, 8, 0, &p, 0, 0, 0, &op);
    check(true, "degenerate palette arguments are survived");
}

void test_legacy_modes_unchanged() {
    /* The blitter's own multiply and add must equal the new module bit for bit,
     * or sharing the module changed an existing game's output. */
    bool multiply_ok = true;
    for (int b = 0; b < 32 && multiply_ok; ++b) {
        for (int s = 0; s < 32; ++s) {
            const uint16_t got = vxpe_blend565(mk(b, 0, 0), mk(s, 0, 0),
                                               VXPE_BLEND_MULTIPLY);
            if (ch_r(got) != (b * s + 15) / 31) { multiply_ok = false; break; }
        }
    }
    check(multiply_ok, "multiply still rounds the way the blitter always did");

    bool add_ok = true;
    for (int g = 0; g < 64 && add_ok; ++g) {
        for (int s = 0; s < 64; ++s) {
            const uint16_t got = vxpe_blend565(mk(0, g, 0), mk(0, s, 0), VXPE_BLEND_ADD);
            if (ch_g(got) != (g + s > 63 ? 63 : g + s)) { add_ok = false; break; }
        }
    }
    check(add_ok, "add still saturates the way the blitter always did");
    check(VXPE_BLEND_COPY == 0 && VXPE_BLEND_ALPHA == 1 && VXPE_BLEND_ADD == 2 &&
              VXPE_BLEND_MULTIPLY == 3,
          "the four original mode ids did not move");
    check(VXPE_BLEND_DARKEN == 4 && VXPE_BLEND_LUMINOSITY == 20,
          "the new modes were appended, not interleaved");

    /* The blitter path itself, with a new mode, must agree with the scalar API -
     * a switch that forgot a case would silently copy instead of screening. */
    std::memset(fb, 0, sizeof(fb));
    for (int i = 0; i < W * H; ++i) fb[i] = mk(12, 24, 12);
    fill_big(16, 16, BIG, mk(20, 40, 20));
    VxpeSprite565 sprite = {};
    sprite.pixels = big;
    sprite.width = 16;
    sprite.height = 16;
    sprite.stride = BIG;
    sprite.opaque = 1;
    static const int probe_modes[] = {VXPE_BLEND_SCREEN, VXPE_BLEND_OVERLAY,
                                      VXPE_BLEND_SOFT_LIGHT, VXPE_BLEND_HUE,
                                      VXPE_BLEND_LUMINOSITY, VXPE_BLEND_COLOR_BURN};
    for (int m = 0; m < 6; ++m) {
        for (int i = 0; i < W * H; ++i) fb[i] = mk(12, 24, 12);
        VxpeBlit565 op = {};
        op.dst_x = 4;
        op.dst_y = 6;
        op.alpha = 255;
        op.tint565 = 0xFFFFu;
        op.blend = static_cast<uint8_t>(probe_modes[m]);
        vxpe2d_blit(fb, W, H, &sprite, &op);
        const uint16_t want = vxpe_blend565(mk(12, 24, 12), mk(20, 40, 20),
                                            static_cast<uint8_t>(probe_modes[m]));
        if (fb[6 * W + 4] != want || fb[6 * W + 19] != want || fb[21 * W + 19] != want) {
            std::printf("FAIL: blit path disagrees with the scalar blend for mode %d\n",
                        probe_modes[m]);
            ++failures;
        }
    }
    check(true, "the blitter routes every new mode through the same formula");
}

void test_mode_invariants() {
    /* Properties that a wrong table or a swapped branch would break, checked over
     * a sweep of pairs: min/max/monotone orderings rather than exact values. */
    unsigned seed = 12345u;
    int darken_bad = 0, lighten_bad = 0, mult_bad = 0, det_bad = 0, sub_bad = 0;
    for (int i = 0; i < 6000; ++i) {
        seed = seed * 1103515245u + 12345u;
        const uint16_t a = static_cast<uint16_t>(seed >> 16);
        seed = seed * 1103515245u + 12345u;
        const uint16_t b = static_cast<uint16_t>(seed >> 16);
        const uint16_t d = vxpe_blend565(a, b, VXPE_BLEND_DARKEN);
        const uint16_t l = vxpe_blend565(a, b, VXPE_BLEND_LIGHTEN);
        const uint16_t m = vxpe_blend565(a, b, VXPE_BLEND_MULTIPLY);
        const uint16_t s = vxpe_blend565(a, b, VXPE_BLEND_SUBTRACT);
        if (ch_r(d) > ch_r(a) || ch_r(d) > ch_r(b) || ch_g(d) > ch_g(a) ||
            ch_g(d) > ch_g(b) || ch_b(d) > ch_b(a) || ch_b(d) > ch_b(b)) ++darken_bad;
        if (ch_r(l) < ch_r(a) || ch_r(l) < ch_r(b) || ch_g(l) < ch_g(a) ||
            ch_g(l) < ch_g(b) || ch_b(l) < ch_b(a) || ch_b(l) < ch_b(b)) ++lighten_bad;
        if (ch_r(m) > ch_r(a) || ch_r(m) > ch_r(b) || ch_g(m) > ch_g(a) ||
            ch_g(m) > ch_g(b) || ch_b(m) > ch_b(a) || ch_b(m) > ch_b(b)) ++mult_bad;
        if (ch_r(s) > ch_r(a) || ch_g(s) > ch_g(a) || ch_b(s) > ch_b(a)) ++sub_bad;
        if (vxpe_blend565(a, b, VXPE_BLEND_EXCLUSION) !=
                vxpe_blend565(a, b, VXPE_BLEND_EXCLUSION)) ++det_bad;
    }
    check(darken_bad == 0, "darken never raises a channel above either input");
    check(lighten_bad == 0, "lighten never lowers a channel below either input");
    check(mult_bad == 0, "multiply never exceeds the darker input");
    check(sub_bad == 0, "subtract never brightens the backdrop");
    check(det_bad == 0, "blends are pure functions of their inputs");

    /* Commutativity the editor also has: the min/max/difference/exclusion family
     * must be symmetric, while the burn/dodge/subtract family must not be. */
    seed = 999u;
    int asym = 0, sym_bad = 0;
    for (int i = 0; i < 4000; ++i) {
        seed = seed * 1103515245u + 12345u;
        const uint16_t a = static_cast<uint16_t>(seed >> 16);
        seed = seed * 1103515245u + 12345u;
        const uint16_t b = static_cast<uint16_t>(seed >> 16);
        if (vxpe_blend565(a, b, VXPE_BLEND_DIFFERENCE) !=
            vxpe_blend565(b, a, VXPE_BLEND_DIFFERENCE)) ++sym_bad;
        if (vxpe_blend565(a, b, VXPE_BLEND_EXCLUSION) !=
            vxpe_blend565(b, a, VXPE_BLEND_EXCLUSION)) ++sym_bad;
        if (vxpe_blend565(a, b, VXPE_BLEND_SUBTRACT) !=
            vxpe_blend565(b, a, VXPE_BLEND_SUBTRACT)) ++asym;
    }
    check(sym_bad == 0, "difference and exclusion are symmetric, as the shader has them");
    check(asym > 100, "subtract is directional - a swapped argument pair would be a silent bug");
}

} // namespace

int main() {
    test_separable_exact();
    test_named_values();
    test_hsl_modes();
    test_coverage();
    test_rect_clip_and_mask();
    test_dither_phase_matches_blitter();
    test_palette_layer();
    test_legacy_modes_unchanged();
    test_mode_invariants();

    std::printf("modes: 21 of the editor's blend set ported; erase, intersection and "
                "match-colours need destination alpha an RGB565 target does not have\n");
    if (failures == 0) {
        std::printf("PASS_ALL vxpe_blend2d_regression\n");
        return 0;
    }
    std::printf("FAIL %d check(s)\n", failures);
    return 1;
}
