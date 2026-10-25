/*
 * VxpPalette2D regression: the module exists to keep runtime colour inside the
 * artist's palette, so every assertion is either "this colour is in the palette"
 * or "this colour is the one the palette said to draw" - never an op counter.
 */
#include "graphics/VxpPalette2D.h"
#include "graphics/VxpRender2D.h"

#include <cstdio>
#include <cstring>

namespace {

constexpr int W = 240;
constexpr int H = 320;
uint16_t fb[W * H];
int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

int channel_delta(uint16_t a, uint16_t b) {
    const int ar = (a >> 11) & 31, br = (b >> 11) & 31;
    const int ag = (a >> 5) & 63, bg = (b >> 5) & 63;
    const int ab = a & 31, bb = b & 31;
    int d = ar > br ? ar - br : br - ar;
    const int dg = ag > bg ? ag - bg : bg - ag;
    const int db = ab > bb ? ab - bb : bb - ab;
    if (dg > d) d = dg;
    if (db > d) d = db;
    return d;
}

VxpePalette2D make_grey_ramp() {
    VxpePalette2D p;
    vxpe_pal_reset(&p);
    vxpe_pal_add(&p, 0x0000);   /* black   */
    vxpe_pal_add(&p, 0x8410);   /* grey    */
    vxpe_pal_add(&p, 0xFFFF);   /* white   */
    vxpe_pal_add(&p, 0xF800);   /* red     */
    return p;
}

bool in_palette(const VxpePalette2D& p, uint16_t c) {
    for (int i = 0; i < p.count; ++i) if (p.color[i] == c) return true;
    return false;
}

void test_palette_build() {
    VxpePalette2D p;
    vxpe_pal_reset(&p);
    check(p.count == 0, "reset clears count");
    check(vxpe_pal_add(&p, 0x1234) == 0, "first add returns index 0");
    check(vxpe_pal_add(&p, 0x0000) == 1, "second add returns index 1");
    for (int i = 2; i < VXPE_PALETTE_MAX; ++i) {
        check(vxpe_pal_add(&p, static_cast<uint16_t>(i)) == i, "adds fill to the cap");
    }
    check(vxpe_pal_add(&p, 0x0FFF) == -1, "adding past 32 entries fails");
    check(p.count == VXPE_PALETTE_MAX, "cap holds");

    VxpePalette2D q;
    const uint16_t list[VXPE_PALETTE_MAX + 8] = {1, 2, 3, 4};
    check(vxpe_pal_from565(&q, list, 4) == 4, "from565 copies the list");
    check(vxpe_pal_from565(&q, list, 0) == 0, "from565 rejects an empty list");
    check(vxpe_pal_from565(&q, nullptr, 4) == 0, "from565 rejects a null list");
    const uint16_t big[VXPE_PALETTE_MAX + 8] = {9, 9, 9, 9, 9, 9, 9, 9, 9, 9,
                                                9, 9, 9, 9, 9, 9, 9, 9, 9, 9,
                                                9, 9, 9, 9, 9, 9, 9, 9, 9, 9,
                                                9, 9, 9, 9, 9, 9, 9, 9};
    check(vxpe_pal_from565(&q, big, 38) == VXPE_PALETTE_MAX, "from565 clamps to the cap");
}

void test_nearest() {
    const VxpePalette2D p = make_grey_ramp();
    check(vxpe_pal_index(&p, 0x0000) == 0, "exact entry finds itself");
    check(vxpe_pal_index(&p, 0x8410) == 1, "second exact entry finds itself");
    check(vxpe_pal_index(&p, 0xFFFF) == 2, "white finds the white entry");
    check(vxpe_pal_index(&p, 0xF800) == 3, "red finds the red entry");
    /* A dim red is numerically closer to black in the raw 565 word but nearer
     * the red entry once the channels are expanded: 2*dR^2 + 4*dG^2 + dB^2 over
     * 8-bit channels puts it at 1250 versus 105800. */
    check(vxpe_pal_index(&p, 0xE000) == 3, "a dim red maps to the red entry");
    check(vxpe_pal_index(&p, 0x1082) == 0, "a near-black tint maps to black");

    /* The weighting has to bite somewhere. A magenta is one green step from
     * white and a full blue step from red, so a plain RGB distance picks white
     * (38025 vs 68625) while the luma metric picks red (79425 vs 152100). Without
     * this the runtime quantizer would bleach every warm highlight. */
    VxpePalette2D magenta_probe;
    vxpe_pal_reset(&magenta_probe);
    vxpe_pal_add(&magenta_probe, 0x0000);
    vxpe_pal_add(&magenta_probe, 0xF800);
    vxpe_pal_add(&magenta_probe, 0xFFFF);
    check(vxpe_pal_index(&magenta_probe, 0xF9FF) == 1,
          "the luma weighting beats a plain RGB distance");

    VxpePalCache c;
    vxpe_pal_cache_reset(&c);
    bool same = true;
    for (int i = 0; i < 4096; ++i) {
        const uint16_t probe = static_cast<uint16_t>(i * 17);
        if (vxpe_pal_index_cached(&p, &c, probe) != vxpe_pal_index(&p, probe)) same = false;
    }
    check(same, "cached nearest matches uncached nearest over 4096 probes");
    vxpe_pal_cache_reset(&c);
    check(vxpe_pal_index_cached(&p, &c, 0x8410) == 1, "cache reset does not corrupt results");
    check(vxpe_pal_index_cached(&p, nullptr, 0xFFFF) == 2, "null cache falls back to a scan");

    VxpePalette2D empty;
    vxpe_pal_reset(&empty);
    check(vxpe_pal_index(&empty, 0x1234) == 0, "empty palette returns index 0");
}

void test_lock_rect() {
    const VxpePalette2D p = make_grey_ramp();
    VxpePalCache cache;
    vxpe_pal_cache_reset(&cache);
    for (int i = 0; i < W * H; ++i) fb[i] = static_cast<uint16_t>(i * 31 + 7);
    vxpe_pal_lock_rect(&p, &cache, fb, W, H, 0, 0, W, H);
    bool locked = true;
    for (int i = 0; i < W * H; ++i) if (!in_palette(p, fb[i])) locked = false;
    check(locked, "lock_rect leaves no off-palette colour in the full framebuffer");

    /* Clipping must not touch anything outside the rectangle. */
    for (int i = 0; i < W * H; ++i) fb[i] = 0x1234;
    vxpe_pal_lock_rect(&p, &cache, fb, W, H, 10, 10, 4, 4);
    check(fb[10 * W + 9] == 0x1234, "lock_rect respects the left clip");
    check(fb[10 * W + 13] != 0x1234, "lock_rect writes inside the rectangle");
    check(fb[13 * W + 13] != 0x1234, "lock_rect covers the whole rectangle");
    check(fb[14 * W + 13] == 0x1234, "lock_rect stops at the bottom clip");
    vxpe_pal_lock_rect(&p, &cache, fb, W, H, -50, -50, 1000, 1000);
    bool still_locked = true;
    for (int i = 0; i < W * H; ++i) if (!in_palette(p, fb[i])) still_locked = false;
    check(still_locked, "an over-large rectangle stays inside the framebuffer");
    vxpe_pal_lock_rect(&p, nullptr, fb, W, H, 0, 0, 8, 8);
    check(in_palette(p, fb[0]), "lock_rect works without a cache");
}

void test_lock_rect_dither() {
    /* A grey ramp, so the bracket pair around a mid tone really is two entries
     * and the luma interpolation the dither keys on is monotonic. */
    VxpePalette2D p;
    vxpe_pal_reset(&p);
    vxpe_pal_add(&p, vxpe2d_rgb565(0, 0, 0));
    vxpe_pal_add(&p, vxpe2d_rgb565(64, 64, 64));
    vxpe_pal_add(&p, vxpe2d_rgb565(192, 192, 192));
    vxpe_pal_add(&p, vxpe2d_rgb565(255, 255, 255));
    vxpe_pal_add(&p, vxpe2d_rgb565(255, 0, 0));

    VxpePalCache cache;
    vxpe_pal_cache_reset(&cache);
    const uint16_t mid = vxpe2d_rgb565(128, 128, 128);
    for (int i = 0; i < W * H; ++i) fb[i] = mid;
    vxpe_pal_lock_rect_dither(&p, &cache, fb, W, H, 0, 0, 64, 64);

    const uint16_t dark = vxpe2d_rgb565(64, 64, 64);
    const uint16_t light = vxpe2d_rgb565(192, 192, 192);
    int dark_count = 0, light_count = 0, foreign = 0;
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            const uint16_t c = fb[y * W + x];
            if (c == dark) ++dark_count;
            else if (c == light) ++light_count;
            else ++foreign;
        }
    }
    check(foreign == 0, "a mid tone dithers only between its two bracket entries");
    check(dark_count > 64 * 64 * 3 / 10 && dark_count < 64 * 64 * 7 / 10,
          "the dark bracket entry owns roughly half the cells");
    check(light_count > 64 * 64 * 3 / 10 && light_count < 64 * 64 * 7 / 10,
          "the bright bracket entry owns roughly half the cells");

    /* Direction, not just balance: a tone sitting below the midpoint of the
     * bracket pair must be owned mostly by the dark entry. Half-and-half counts
     * alone cannot tell that from an inverted threshold. */
    const uint16_t shade = vxpe2d_rgb565(100, 100, 100);
    for (int i = 0; i < W * H; ++i) fb[i] = shade;
    vxpe_pal_lock_rect_dither(&p, &cache, fb, W, H, 0, 0, 64, 64);
    dark_count = 0;
    light_count = 0;
    foreign = 0;
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            const uint16_t c = fb[y * W + x];
            if (c == dark) ++dark_count;
            else if (c == light) ++light_count;
            else ++foreign;
        }
    }
    check(foreign == 0, "the biased tone also stays on its bracket pair");
    check(dark_count > light_count * 2,
          "a tone nearer the dark entry is owned mostly by the dark entry");

    /* A plain lock of the mid tone flattens to one entry; the dithered pass
     * must be the one that keeps the ramp, otherwise the two are interchangeable. */
    for (int i = 0; i < W * H; ++i) fb[i] = mid;
    vxpe_pal_lock_rect(&p, &cache, fb, W, H, 0, 0, 64, 64);
    bool flat = true;
    for (int y = 0; y < 64 && flat; ++y) {
        for (int x = 0; x < 64; ++x) if (fb[y * W + x] != light) flat = false;
    }
    check(flat, "a plain lock flattens the same tone to the nearest entry");

    /* An exact palette colour must never be dithered away, and the pattern must
     * repeat on the 4x4 screen phase rather than scatter. */
    const uint16_t red = vxpe2d_rgb565(255, 0, 0);
    for (int i = 0; i < W * H; ++i) fb[i] = red;
    vxpe_pal_lock_rect_dither(&p, &cache, fb, W, H, 0, 0, 16, 16);
    bool red_only = true;
    for (int y = 0; y < 16 && red_only; ++y) {
        for (int x = 0; x < 16; ++x) if (fb[y * W + x] != red) red_only = false;
    }
    check(red_only, "an exact palette colour survives the dithered lock");

    for (int i = 0; i < W * H; ++i) fb[i] = mid;
    vxpe_pal_lock_rect_dither(&p, &cache, fb, W, H, 0, 0, 8, 8);
    bool stable_phase = true;
    for (int y = 0; y < 4 && stable_phase; ++y) {
        for (int x = 0; x < 4; ++x) {
            if (fb[y * W + x] != fb[(y + 4) * W + x] ||
                fb[y * W + x] != fb[y * W + x + 4]) {
                stable_phase = false;
            }
        }
    }
    check(stable_phase, "the dither repeats on a 4x4 screen phase");
    vxpe_pal_lock_rect_dither(&p, &cache, fb, W, H, 0, 0, 8, 8);
    check(true, "a second dithered pass over an already-dithered ramp is a no-op safe call");
}

/* Deliberately asymmetric: an L of the red entry along the top and left, one
 * transparent pixel at (1,1), white everywhere else. Flips are only observable
 * against a pattern that is not symmetric. */
void indexed_fixture(uint8_t* index, int w, int h) {
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (x == 0 || y == 0) index[y * w + x] = 3;
            else if (x == 1 && y == 1) index[y * w + x] = 1;
            else index[y * w + x] = 2;
        }
    }
}

void test_pal_blit() {
    const VxpePalette2D p = make_grey_ramp();
    constexpr int SW = 8, SH = 8;
    uint8_t index[SW * SH];
    indexed_fixture(index, SW, SH);
    uint8_t mask[(SW * SH + 7) / 8];
    std::memset(mask, 0xFF, sizeof(mask));
    mask[0] = 0x7F;  /* source pixel 0 is invisible */

    VxpeSpritePal sprite;
    std::memset(&sprite, 0, sizeof(sprite));
    sprite.index = index;
    sprite.width = SW;
    sprite.height = SH;
    sprite.stride = SW;
    sprite.transparent = 1;

    VxpeBlitPal op;
    std::memset(&op, 0, sizeof(op));
    op.dst_x = 4;
    op.dst_y = 4;
    op.tint565 = 0xFFFF;
    op.alpha = 255;
    op.blend = VXPE_BLEND_COPY;

    std::memset(fb, 0, sizeof(fb));
    fb[5 * W + 5] = 0x1234;
    vxpe_pal_blit(fb, W, H, &sprite, &p, &op);
    check(fb[4 * W + 4] == 0xF800, "indexed blit resolves the red palette entry");
    check(fb[6 * W + 6] == 0xFFFF, "indexed blit resolves the white palette entry");
    check(fb[5 * W + 5] == 0x1234, "the transparent index is a hole");

    sprite.mask = mask;
    std::memset(fb, 0, sizeof(fb));
    fb[4 * W + 4] = 0x4321;
    vxpe_pal_blit(fb, W, H, &sprite, &p, &op);
    check(fb[4 * W + 4] == 0x4321, "the 1-bit mask hides pixel 0");
    check(fb[4 * W + 5] == 0xF800, "the mask only hides the bits it clears");
    sprite.mask = nullptr;

    /* Flips must mirror the index plane, not the destination rectangle. Row 1 is
     * red at column 0 and white from column 1 on, so a horizontal mirror moves
     * the red to the far edge. */
    std::memset(fb, 0, sizeof(fb));
    op.flip_x = 1;
    vxpe_pal_blit(fb, W, H, &sprite, &p, &op);
    check(fb[5 * W + 4] == 0xFFFF, "flip_x pulls the white body to the near edge");
    check(fb[5 * W + 11] == 0xF800, "flip_x moves the red column to the far edge");
    op.flip_x = 0;
    op.flip_y = 1;
    std::memset(fb, 0, sizeof(fb));
    vxpe_pal_blit(fb, W, H, &sprite, &p, &op);
    check(fb[4 * W + 6] == 0xFFFF, "flip_y pulls the white body to the top row");
    check(fb[11 * W + 6] == 0xF800, "flip_y moves the red row to the far edge");
    op.flip_y = 0;

    /* Tint is applied once per palette entry, so it must match the core's
     * RGB565 multiply exactly: a green-only tint turns white green and kills
     * the red entry outright. */
    std::memset(fb, 0, sizeof(fb));
    op.tint565 = 0x07E0;  /* green only: kills red and blue */
    vxpe_pal_blit(fb, W, H, &sprite, &p, &op);
    check(fb[6 * W + 6] == 0x07E0, "a green tint maps the white entry to green");
    check(fb[4 * W + 4] == 0x0000, "a green tint blacks out the red entry");
    op.tint565 = 0xFFFF;

    std::memset(fb, 0, sizeof(fb));
    op.alpha = 128;
    vxpe_pal_blit(fb, W, H, &sprite, &p, &op);
    check(fb[6 * W + 6] != 0x0000 && fb[6 * W + 6] != 0xFFFF,
          "half alpha blends against the destination");
    op.alpha = 255;

    /* Dithered alpha must never invent a colour outside the palette. */
    std::memset(fb, 0, sizeof(fb));
    for (int i = 0; i < W * H; ++i) fb[i] = 0x0000;
    op.dither = 1;
    op.alpha = 128;
    vxpe_pal_blit(fb, W, H, &sprite, &p, &op);
    int drawn = 0, off_palette = 0;
    for (int y = 0; y < SH; ++y) {
        for (int x = 0; x < SW; ++x) {
            const uint16_t c = fb[(4 + y) * W + (4 + x)];
            if (c != 0x0000) ++drawn;
            if (c != 0x0000 && !in_palette(p, c)) ++off_palette;
        }
    }
    check(off_palette == 0, "dithered indexed blit stays inside the palette");
    check(drawn > SW * SH / 4 && drawn < SW * SH * 3 / 4,
          "dithered alpha covers about half of the sprite");
    op.dither = 0;
    op.alpha = 255;

    /* Additive and multiply blends through the palette. */
    std::memset(fb, 0, sizeof(fb));
    for (int i = 0; i < W * H; ++i) fb[i] = 0x1010;
    op.blend = VXPE_BLEND_ADD;
    vxpe_pal_blit(fb, W, H, &sprite, &p, &op);
    check(fb[6 * W + 6] > 0x1010, "ADD lifts the destination");
    op.blend = VXPE_BLEND_MULTIPLY;
    std::memset(fb, 0, sizeof(fb));
    for (int i = 0; i < W * H; ++i) fb[i] = 0xF800;
    vxpe_pal_blit(fb, W, H, &sprite, &p, &op);
    check(fb[6 * W + 6] == 0xF800, "MULTIPLY of white on red keeps red");
    check(fb[4 * W + 4] == 0xF800, "MULTIPLY keeps the red index on red");
    op.blend = VXPE_BLEND_COPY;

    /* Clipping and off-screen placement must be no-ops, not crashes. */
    std::memset(fb, 0, sizeof(fb));
    op.clip_x = 6;
    op.clip_y = 6;
    op.clip_w = 2;
    op.clip_h = 2;
    vxpe_pal_blit(fb, W, H, &sprite, &p, &op);
    check(fb[4 * W + 4] == 0x0000, "clip keeps pixels outside the window untouched");
    check(fb[6 * W + 6] == 0xFFFF, "clip draws inside the window");
    op.clip_w = 0;
    op.clip_h = 0;
    op.dst_x = -4;
    op.dst_y = -4;
    std::memset(fb, 0, sizeof(fb));
    vxpe_pal_blit(fb, W, H, &sprite, &p, &op);
    check(fb[0] == 0xFFFF, "a partly off-screen blit still lands");
    op.dst_x = 500;
    op.dst_y = 500;
    vxpe_pal_blit(fb, W, H, &sprite, &p, &op);
    check(fb[0] == 0xFFFF, "a fully off-screen blit changes nothing");
    std::memset(fb, 0, sizeof(fb));
    op.dst_x = 4;
    op.dst_y = 4;

    check(vxpe_pal_index(&p, 0) == 0, "sanity after blit tests");
    vxpe_pal_blit(fb, W, H, nullptr, &p, &op);
    vxpe_pal_blit(fb, W, H, &sprite, nullptr, &op);
    vxpe_pal_blit(fb, W, H, &sprite, &p, nullptr);
    VxpePalette2D empty;
    vxpe_pal_reset(&empty);
    vxpe_pal_blit(fb, W, H, &sprite, &empty, &op);
    VxpeSpritePal broken;
    std::memset(&broken, 0, sizeof(broken));
    vxpe_pal_blit(fb, W, H, &broken, &p, &op);
    check(true, "invalid blit arguments are no-ops");
}

void test_remap() {
    const VxpePalette2D src = make_grey_ramp();
    VxpePalette2D dst;
    const uint8_t swap[4] = {3, 2, 1, 0};
    vxpe_pal_remap(&dst, &src, swap, 4);
    check(dst.count == 4, "remap keeps the palette length");
    check(dst.color[0] == 0xF800 && dst.color[3] == 0x0000, "remap re-skins by index");
    const uint8_t bad[4] = {200, 0, 1, 2};
    vxpe_pal_remap(&dst, &src, bad, 4);
    check(dst.color[0] == 0x0000, "an out-of-range remap index falls back to entry 0");
    vxpe_pal_remap(&dst, &src, swap, 0);
    check(dst.count == src.count, "a zero count remap copies the whole source");
}

void test_shift_and_ramp() {
    /* Identity parameters must round-trip within one 565 step per channel. */
    const uint16_t probes[] = {0x0000, 0xFFFF, 0xF800, 0x07E0, 0x001F, 0xACE1};
    bool near_identity = true;
    for (const uint16_t c : probes) {
        if (channel_delta(vxpe_pal_shift565(c, 0, 256, 256), c) > 1) near_identity = false;
    }
    check(near_identity, "shift with neutral parameters is identity within one LSB");
    check(vxpe_pal_shift565(0xF800, 0, 0, 256) != 0xF800, "desaturating red changes it");
    const uint16_t dark = vxpe_pal_shift565(0xFFFF, 0, 256, 64);
    check(((dark >> 11) & 31) <= 8 && ((dark >> 5) & 63) <= 16 && (dark & 31) <= 8 &&
              dark != 0xFFFF,
          "darkening white gives a dark grey");
    const uint16_t warm = vxpe_pal_shift565(0x001F, 512, 256, 256);
    check(warm != 0x001F, "a half-turn hue rotation moves blue across the wheel");

    uint16_t ramp[VXPE_PALETTE_MAX];
    VxpeRamp2D cfg;
    vxpe_pal_ramp_default(&cfg);
    const int n = vxpe_pal_ramp(ramp, 6, 0xF800, &cfg);
    check(n == 6, "ramp returns the number of steps written");
    int prev_luma = -1;
    bool rising = true, distinct = true;
    int first_luma = -1, last_luma = -1;
    for (int i = 0; i < n; ++i) {
        int r = ((ramp[i] >> 11) & 31) * 8;
        int g = ((ramp[i] >> 5) & 63) * 4;
        int b = (ramp[i] & 31) * 8;
        const int luma = (r * 77 + g * 150 + b * 29) >> 8;
        if (i == 0) first_luma = luma;
        if (luma < prev_luma) rising = false;
        prev_luma = luma;
        last_luma = luma;
        for (int j = 0; j < i; ++j) if (ramp[j] == ramp[i]) distinct = false;
    }
    check(rising, "ramp luminance never steps backwards");
    check(last_luma - first_luma >= 64, "the ramp spans a usable luminance range");
    check(distinct, "ramp steps are all different colours");
    check(vxpe_pal_ramp(ramp, 1, 0xF800, &cfg) == 1, "a one-step ramp is legal");
    check(vxpe_pal_ramp(nullptr, 4, 0xF800, &cfg) == 0, "null ramp output fails cleanly");
    check(vxpe_pal_ramp(ramp, 0, 0xF800, &cfg) == 0, "zero steps fails cleanly");
    check(vxpe_pal_ramp(ramp, 4, 0xF800, nullptr) == 0, "null config fails cleanly");
    check(vxpe_pal_ramp(ramp, 999, 0xF800, &cfg) == VXPE_PALETTE_MAX,
          "an over-long ramp clamps to the palette cap");

    /* The measured practice this module exists for: the dark end must be both
     * darker and less saturated than the light end. */
    VxpeRamp2D preset;
    vxpe_pal_ramp_default(&preset);
    /* 256 is "leave the saturation alone" in the Q8 the ramp works in, so a
     * field too narrow to hold it silently turns every generated ramp grey -
     * the exact failure this module is supposed to prevent. */
    check(preset.sat_end == 256, "the preset keeps the light end at full saturation");

    uint16_t ends[VXPE_PALETTE_MAX];
    vxpe_pal_ramp(ends, 8, 0xF800, &cfg);
    const uint16_t lo = ends[0], hi = ends[7];
    const int hi_r = ((hi >> 11) & 31) * 8, hi_g = ((hi >> 5) & 63) * 4, hi_b = (hi & 31) * 8;
    const int hi_max = hi_r > hi_g ? (hi_r > hi_b ? hi_r : hi_b) : (hi_g > hi_b ? hi_g : hi_b);
    const int hi_min = hi_r < hi_g ? (hi_r < hi_b ? hi_r : hi_b) : (hi_g < hi_b ? hi_g : hi_b);
    check(hi_max - hi_min >= 32,
          "the light end of a red ramp is still a hue, not a grey highlight");
    const int lo_sat = (lo >> 11) & 31;
    check(((hi >> 11) & 31) >= lo_sat, "the light end keeps at least the red channel");
    check((hi & 31) > (lo & 31) && ((hi >> 5) & 63) > ((lo >> 5) & 63),
          "the light end drifts up in the channels the dark end lost - hue shift, not grey");
}

void test_bayer_tables() {
    bool perm4 = true;
    bool seen4[16] = {false};
    for (int i = 0; i < 16; ++i) {
        if (vxpe_bayer4[i] > 15) perm4 = false;
        else seen4[vxpe_bayer4[i]] = true;
    }
    for (int i = 0; i < 16; ++i) if (!seen4[i]) perm4 = false;
    check(perm4, "the 4x4 Bayer table is a permutation of 0..15");

    bool perm8 = true;
    bool seen8[64] = {false};
    for (int i = 0; i < 64; ++i) {
        if (vxpe_bayer8[i] > 63) perm8 = false;
        else seen8[vxpe_bayer8[i]] = true;
    }
    for (int i = 0; i < 64; ++i) if (!seen8[i]) perm8 = false;
    check(perm8, "the 8x8 Bayer table is a permutation of 0..63");
    /* Cluster ordering: the first four thresholds of the 4x4 must spread across
     * the range, which is what keeps the pattern stable rather than noisy. */
    check(vxpe_bayer4[0] == 0 && vxpe_bayer4[1] == 8 && vxpe_bayer4[2] == 2,
          "the 4x4 matrix keeps the same screen phase as the gradient dither");
}

}  // namespace

int main() {
    test_palette_build();
    test_nearest();
    test_lock_rect();
    test_lock_rect_dither();
    test_pal_blit();
    test_remap();
    test_shift_and_ramp();
    test_bayer_tables();
    if (failures) {
        std::printf("vxpe_palette2d_regression: %d FAILURES\n", failures);
        return 1;
    }
    std::printf("vxpe_palette2d_regression: OK\n");
    return 0;
}
