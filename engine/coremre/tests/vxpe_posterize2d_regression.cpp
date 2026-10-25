/*
 * VxpPosterize2D regression: the photo-to-pixel-art pipeline must flatten
 * photographic texture into flat masses, keep hard boundaries where they were,
 * quantize into a bounded palette, and buy gradients back as Bayer texture -
 * without ever leaving that palette. Synthetic scene mirrors the "lost
 * memories" look: gradient sky, beige block, noisy foliage, dirt path.
 */
#include "graphics/VxpPosterize2D.h"

#include <cstdio>
#include <cstring>

namespace {

constexpr int W = 120;
constexpr int H = 160;
uint16_t fb[W * H];
uint16_t temp[W * H];
uint16_t failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

uint32_t fnv1a(const uint16_t* px, int n) {
    uint32_t hash = 2166136261u;
    for (int i = 0; i < n; ++i) {
        hash ^= static_cast<uint32_t>(px[i]);
        hash *= 16777619u;
    }
    return hash;
}

int distinct_colors(const uint16_t* px, int n) {
    uint16_t seen[256];
    int seen_n = 0;
    for (int i = 0; i < n; ++i) {
        int found = 0;
        for (int k = 0; k < seen_n; ++k) {
            if (seen[k] == px[i]) { found = 1; break; }
        }
        if (!found && seen_n < 256) seen[seen_n++] = px[i];
    }
    return seen_n;
}

/* A photo-like frame: banded sky gradient, a flat beige block with dark
 * windows, noisy foliage, a dirt path. Noise stays inside +-10 luma, i.e.
 * photographic texture, not palette art. */
void build_scene(uint16_t* out) {
    for (int y = 0; y < H; ++y) {
        const int t = (y * 255) / (H - 1);
        const uint16_t sky = static_cast<uint16_t>(
            ((0x9E + (0xD7 - 0x9E) * t / 255) >> 3) << 11);
        for (int x = 0; x < W; ++x) out[y * W + x] = sky | 0x1A5Au;  /* blue-ish base */
    }
    for (int y = 60; y < H; ++y)
        for (int x = 20; x < W; ++x) out[y * W + x] = 0xC9A8u;  /* beige */
    for (int wy = 70; wy < 150; wy += 24)
        for (int wx = 28; wx < W; wx += 18)
            for (int dy = 0; dy < 10; ++dy)
                for (int dx = 0; dx < 8; ++dx) {
                    if (wy + dy < H && wx + dx < W) out[(wy + dy) * W + wx + dx] = 0x4A40u;
                }
    for (int y = 110; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const int n = ((x * 7 + y * 13) % 21) - 10;  /* deterministic +-10 */
            const int g = 0x5B + n;
            out[y * W + x] = static_cast<uint16_t>(0x3E00u | ((g >> 2) << 5) | 0x0Au);
        }
    for (int y = 120; y < H; ++y)
        for (int x = 52; x < 68; ++x) out[y * W + x] = 0x8A62u;
}

void test_defaults_and_guards() {
    VxpePosterizeOpts opts;
    vxpe_po_opts_default(&opts);
    check(opts.smooth_radius == 3 && opts.smooth_range == 32 &&
              opts.palette_max == 24 && opts.dither_strength_q8 == 96 &&
              opts.sat_q8 == 294 && opts.contrast_q8 == 287 &&
              opts.grade == 1 && opts.extract_palette == 1,
          "defaults match the measured preset");
    vxpe_po_grade(NULL, W, H, &opts);
    vxpe_po_smooth(NULL, temp, W, H, 2, 24);
    vxpe_po_extract_palette(NULL, fb, W, H, 24, NULL);
    vxpe_po_lock_frame(NULL, NULL, NULL, W, H, 160);
    vxpe_po_frame(NULL, temp, W, H, &opts, NULL, NULL);
    check(true, "null arguments are no-ops");
}

void test_grade_moves_saturation_keeps_hue() {
    VxpePosterizeOpts opts;
    vxpe_po_opts_default(&opts);
    VxpeHls before;
    vxpe_pal_hls(0x07E0u, &before);  /* pure green */
    fb[0] = 0x07E0u;
    vxpe_po_grade(fb, 1, 1, &opts);
    VxpeHls after;
    vxpe_pal_hls(fb[0], &after);
    check(before.h_q10 == after.h_q10, "grade never drifts hue");
    check(after.s >= before.s, "grade pushes saturation up");
    check(fb[1] == 0u, "grade touches exactly w*h pixels");
}

void test_smooth_flattens_noise_keeps_boundary() {
    /* Two flat halves with photographic noise whose luma spread (~9) sits well
     * inside the range threshold, while the step between the halves (~47)
     * sits outside it: interior noise must average away, the boundary must
     * not crawl. */
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const int n = ((x * 5 + y * 11) % 9) - 4;  /* -4..+4 */
            const int g = (x < W / 2) ? 20 + n : 40 + n;
            fb[y * W + x] = static_cast<uint16_t>(g << 5);
        }
    int lo_before = 255, hi_before = 0;
    for (int y = 20; y < 40; ++y)
        for (int x = 10; x < 50; ++x) {
            const int g = static_cast<int>((fb[y * W + x] >> 5) & 63) * 4;
            if (g < lo_before) lo_before = g;
            if (g > hi_before) hi_before = g;
        }
    vxpe_po_smooth(fb, temp, W, H, 2, 24);
    int lo_after = 255, hi_after = 0;
    for (int y = 20; y < 40; ++y)
        for (int x = 10; x < 50; ++x) {
            const int g = static_cast<int>((temp[y * W + x] >> 5) & 63) * 4;
            if (g < lo_after) lo_after = g;
            if (g > hi_after) hi_after = g;
        }
    check(hi_after - lo_after < hi_before - lo_before,
          "smoothing collapses photographic noise");
    /* Boundary column: green ~20 left, ~40 right (bit 0x8000 is RED in 565 -
     * split on the green field, >= 30 marks the bright half). */
    int leftmost_bright = W, rightmost_dark = 0;
    for (int x = 0; x < W; ++x) {
        const int g = static_cast<int>((temp[(H / 2) * W + x] >> 5) & 63);
        if (g >= 30 && x < leftmost_bright) leftmost_bright = x;
        if (g < 30 && x > rightmost_dark) rightmost_dark = x;
    }
    check(leftmost_bright <= W / 2 + 1 && rightmost_dark >= W / 2 - 1,
          "a hard boundary keeps its position (edge-preserving, not a blur)");
}

void test_extract_palette_fits_ceiling() {
    VxpePosterScratch scratch;
    VxpePalette2D palette;
    build_scene(fb);
    const int n = vxpe_po_extract_palette(&palette, fb, W, H, 24, &scratch);
    check(n > 2 && n <= 24, "median cut returns a usable, bounded palette");
    check(n == palette.count, "reported count matches the palette");
    check(scratch.count <= VXPE_PO_SAMPLES_MAX, "scratch records its sample count");
    VxpePalette2D small;
    const int n2 = vxpe_po_extract_palette(&small, fb, W, H, 4, &scratch);
    check(n2 <= 4, "palette_max is honoured");
}

void test_snap_stays_in_palette_and_buys_texture() {
    VxpePosterScratch scratch;
    VxpePalette2D palette;
    build_scene(fb);
    vxpe_po_extract_palette(&palette, fb, W, H, 16, &scratch);
    VxpePalCache cache;
    vxpe_pal_cache_reset(&cache);
    /* Every probe, on every matrix phase, must land inside the palette. */
    const uint16_t probes[] = {0x0000u, 0xFFFFu, 0x9EC8u, 0xC9A8u, 0x3E5Bu, 0x8A62u};
    for (int p = 0; p < 6; ++p)
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) {
                const uint16_t got = vxpe_po_snap_dither(
                    &palette, &cache, probes[p], x, y, 160);
                int in = 0;
                for (int k = 0; k < palette.count; ++k)
                    if (palette.color[k] == got) { in = 1; break; }
                if (!in) {
                    check(false, "dithered snap left the palette");
                    return;
                }
            }
    check(true, "dithered snap stays inside the palette on all 64 phases");
    /* strength 0 must equal the plain nearest lock (vxpe_pal_index returns an
     * INDEX - compare colours, not the raw index byte). */
    vxpe_pal_cache_reset(&cache);
    const uint16_t plain = vxpe_po_snap_dither(&palette, &cache, 0x9EC8u, 3, 5, 0);
    check(plain == palette.color[vxpe_pal_index(&palette, 0x9EC8u)],
          "strength 0 degenerates to the plain nearest lock");
    /* A mid-sky colour must alternate between at least two entries across the
     * matrix - that texture is what replaces banding. */
    int variants = 0;
    uint16_t last = 0;
    vxpe_pal_cache_reset(&cache);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) {
            const uint16_t got =
                vxpe_po_snap_dither(&palette, &cache, 0x9EC8u, x, y, 160);
            if (got != last) ++variants;
            last = got;
        }
    check(variants >= 2, "an in-between colour renders as ordered texture");
}

void test_frame_pipeline_deterministic() {
    VxpePosterizeOpts opts;
    vxpe_po_opts_default(&opts);
    VxpePalette2D palette;
    VxpePalCache cache;
    uint32_t hash_a = 0, hash_b = 0;
    for (int run = 0; run < 2; ++run) {
        build_scene(fb);
        vxpe_po_frame(fb, temp, W, H, &opts, &palette, &cache);
        if (run == 0) hash_a = fnv1a(fb, W * H);
        else hash_b = fnv1a(fb, W * H);
    }
    check(hash_a == hash_b, "the pipeline is deterministic across runs");
    check(palette.count > 2 && palette.count <= 24,
          "the frame pipeline extracts a bounded palette");
    int in_palette = 1;
    for (int i = 0; i < W * H && in_palette; ++i) {
        int found = 0;
        for (int k = 0; k < palette.count; ++k)
            if (palette.color[k] == fb[i]) { found = 1; break; }
        if (!found) in_palette = 0;
    }
    check(in_palette, "every output pixel belongs to the extracted palette");
    check(distinct_colors(fb, W * H) <= palette.count,
          "output uses no colour the palette does not name");
    /* Visual reference hash for the harness gate (build_scene is fixed). */
    std::printf("posterize_scene_fnv1a=%08X\n", hash_a);
    /* temp is mandatory for radius > 0: without it the pipeline must still be
     * safe (it just skips the smooth stage). */
    build_scene(fb);
    vxpe_po_frame(fb, NULL, W, H, &opts, &palette, &cache);
    check(true, "missing temp degrades safely");
}

}  // namespace

int main() {
    test_defaults_and_guards();
    test_grade_moves_saturation_keeps_hue();
    test_smooth_flattens_noise_keeps_boundary();
    test_extract_palette_fits_ceiling();
    test_snap_stays_in_palette_and_buys_texture();
    test_frame_pipeline_deterministic();
    if (failures) {
        std::printf("vxpe_posterize2d_regression: %d FAILURES\n", failures);
        return 1;
    }
    std::printf("vxpe_posterize2d_regression: OK\n");
    return 0;
}
