/* render_scene.cpp - host verification for PrismSpire3D.
 *
 * The point of this file is that it compiles the SAME scene3d.c that ships to
 * the handset: scene3d.c has no MRE dependency, so the PC build is not a
 * re-implementation that could drift from the device build.
 *
 * It renders several camera positions to PPM and then asserts properties that
 * would break if the scene or the rasteriser regressed. Every check is
 * falsifiable: it fails loudly with the measured value rather than printing a
 * number a human has to interpret.
 *
 * Build (from the project root):
 *   g++ -O2 -std=c++17 -I src -I ../../engine/coremre/include \
 *       tests/render_scene.cpp src/scene3d.c \
 *       ../../engine/coremre/src/graphics/VxpSoft3D.cpp -o tests/render_scene
 */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <vector>

#include "scene3d.h"

#define LW 120
#define LH 160
#define GUARD 64
#define GUARD_BYTE 0x5A5Au

static int g_failures = 0;

static void check(bool ok, const char* what, long long value, long long limit) {
    if (ok) {
        std::printf("  PASS  %-46s %8lld\n", what, value);
    } else {
        std::printf("  FAIL  %-46s %8lld (limit %lld)\n", what, value, limit);
        ++g_failures;
    }
}

static uint16_t rgb565(int r, int g, int b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static void write_ppm(const char* path, const uint16_t* fb, int w, int h) {
    FILE* f = std::fopen(path, "wb");
    if (!f) { std::printf("  (could not write %s)\n", path); return; }
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; ++i) {
        uint16_t c = fb[i];
        unsigned char px[3];
        int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
        px[0] = (unsigned char)((r * 255) / 31);
        px[1] = (unsigned char)((g * 255) / 63);
        px[2] = (unsigned char)((b * 255) / 31);
        std::fwrite(px, 1, 3, f);
    }
    std::fclose(f);
}

int main(void) {
    /* Guard bands on both buffers: the rasteriser writes through caller
     * pointers, so an off-by-one in the bbox clamp would show up here rather
     * than as a corrupted frame on the device. */
    std::vector<uint16_t> fb_store(LW * LH + GUARD * 2, GUARD_BYTE);
    std::vector<uint16_t> dp_store(LW * LH + GUARD * 2, GUARD_BYTE);
    uint16_t* fb = fb_store.data() + GUARD;
    uint16_t* dp = dp_store.data() + GUARD;

    scene_init();
    std::printf("scene: %s\n", scene_caption());

    const uint32_t ticks[4] = {0, 137, 274, 411};
    std::vector<uint16_t> first(LW * LH, 0);
    int faces_seen = -1;

    for (int i = 0; i < 4; ++i) {
        scene_draw(fb, dp, LW, LH, ticks[i]);
        char name[64];
        std::snprintf(name, sizeof(name), "tests/out/frame_%u.ppm", ticks[i]);
        write_ppm(name, fb, LW, LH);
        if (i == 0) std::memcpy(first.data(), fb, sizeof(uint16_t) * LW * LH);
        faces_seen = scene_faces();
    }
    std::printf("\nfaces per frame\n");
    /* wall 20*2 + pedestal 12 + pillars 6*2 + orb 10*12*2 + glows 8*2 */
    check(faces_seen == 320, "faces submitted", faces_seen, 320);

    /* ---- guard bands ---- */
    long guard_hits = 0;
    for (int i = 0; i < GUARD; ++i) {
        if (fb_store[i] != GUARD_BYTE) ++guard_hits;
        if (fb_store[GUARD + LW * LH + i] != GUARD_BYTE) ++guard_hits;
        if (dp_store[i] != GUARD_BYTE) ++guard_hits;
        if (dp_store[GUARD + LW * LH + i] != GUARD_BYTE) ++guard_hits;
    }
    std::printf("\nbuffer bounds\n");
    check(guard_hits == 0, "guard words overwritten", guard_hits, 0);

    /* ---- the frame is actually filled ---- */
    const uint16_t bg = rgb565(12, 20, 34);
    long non_bg = 0, distinct = 0, hot = 0, partial_fog = 0;
    std::vector<uint8_t> seen(1 << 16, 0);
    for (int i = 0; i < LW * LH; ++i) {
        uint16_t c = fb[i];
        if (c != bg) ++non_bg;
        if (!seen[c]) { seen[c] = 1; ++distinct; }
        int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
        /* glow core: near-white, distinctly brighter than any wall or pillar */
        if (r > 27 && g > 50 && b > 18) ++hot;
        /* partially fogged: not the flat background, but within a few steps of
         * it, which is what a wall half-swallowed by fog looks like */
        int dr = r - ((bg >> 11) & 31), dg = g - ((bg >> 5) & 63), db = b - (bg & 31);
        int man = dr < 0 ? -dr : dr;
        int mag = dg < 0 ? -dg : dg;
        int mab = db < 0 ? -db : db;
        if (man + mag + mab <= 6 && c != bg) ++partial_fog;
    }
    std::printf("\nframe content (%d x %d)\n", LW, LH);
    check(non_bg * 100 >= LW * LH * 90, "percent of frame drawn", (non_bg * 100) / (LW * LH), 90);
    check(distinct >= 200, "distinct RGB565 colours", distinct, 200);
    check(hot >= 20, "glow-core pixels", hot, 20);
    check(partial_fog >= 50, "partially fogged pixels", partial_fog, 50);

    /* ---- the hero object stays visible for the whole animation ----
     * The sway period is 65536/60 ~= 1092 frames. Sampling it is the only way
     * to catch the composition bug this sample was built through: a pillar
     * that sweeps onto the view axis does not delete the orb's triangles, it
     * just makes every one of them lose the depth test. Counting the pixels
     * the orb actually won is therefore the honest check. */
    std::printf("\norb visibility across the sway cycle\n");
    int orb_min = 1 << 30, orb_min_tick = -1, orb_max = 0;
    for (uint32_t t = 0; t < 1092; t += 39) {
        scene_draw(fb, dp, LW, LH, t);
        int px = scene_orb_pixels();
        if (px < orb_min) { orb_min = px; orb_min_tick = (int)t; }
        if (px > orb_max) orb_max = px;
    }
    std::printf("        worst frame: tick %d -> %d orb pixels (max %d)\n",
                orb_min_tick, orb_min, orb_max);
    check(orb_min >= 1500, "minimum orb pixels over the cycle", orb_min, 1500);
    /* The orb is the only thing drawn before the glow sprites, so if it never
     * loses a pixel to the pillars the depth test is not being exercised by
     * this scene at all. The spread proves otherwise. */
    check(orb_max > orb_min, "orb pixels vary (depth test active)", orb_max - orb_min, 1);

    /* Put a known frame back in the buffers for the checks below. */
    scene_draw(fb, dp, LW, LH, 411);

    /* ---- depth buffer did work ---- */
    long depth_distinct = 0, depth_clear = 0;
    std::vector<uint8_t> dseen(1 << 16, 0);
    for (int i = 0; i < LW * LH; ++i) {
        uint16_t d = dp[i];
        if (d == 65535) { ++depth_clear; continue; }
        if (!dseen[d]) { dseen[d] = 1; ++depth_distinct; }
    }
    std::printf("\ndepth buffer\n");
    check(depth_distinct >= 50, "distinct depth values", depth_distinct, 50);
    check(depth_clear * 100 <= LW * LH * 2, "percent left at 65535", (depth_clear * 100) / (LW * LH), 2);

    /* ---- the camera actually moved ---- */
    scene_draw(fb, dp, LW, LH, 200);
    long changed = 0;
    for (int i = 0; i < LW * LH; ++i) if (fb[i] != first[i]) ++changed;
    std::printf("\ncamera motion\n");
    check(changed * 100 >= LW * LH * 5, "percent of pixels changed", (changed * 100) / (LW * LH), 5);

    /* ---- deterministic: same tick, same frame ---- */
    std::vector<uint16_t> a(LW * LH, 0), b2(LW * LH, 0);
    scene_draw(a.data(), dp, LW, LH, 411);
    scene_draw(b2.data(), dp, LW, LH, 411);
    long diff = 0;
    for (int i = 0; i < LW * LH; ++i) if (a[i] != b2[i]) ++diff;
    std::printf("\ndeterminism\n");
    check(diff == 0, "pixels differing between two renders", diff, 0);

    std::printf("\n%s\n", g_failures ? "SCENE CHECKS FAILED" : "ALL SCENE CHECKS PASSED");
    return g_failures ? 1 : 0;
}
