// Host gate for VxpHomestead2D: water geometry, the one-watering growth clock,
// and cooking heat cues. Numbers pinned here are the ones the sample and the
// docs quote (55 s cabbage watered at 15 s is ripe at 47 s).

#include "graphics/VxpHomestead2D.h"

#include <cstdio>
#include <cstring>

namespace {

int g_fail = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
            g_fail = 1;                                                      \
        }                                                                    \
    } while (0)

constexpr int FB_W = 96;
constexpr int FB_H = 80;

uint32_t hash565(const uint16_t* fb, int n) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; ++i) {
        h ^= fb[i];
        h *= 16777619u;
    }
    return h;
}

int bright(uint16_t c) {
    return (int)((c >> 11) & 31u) + (int)((c >> 5) & 63u) + (int)(c & 31u);
}

int count_nonzero(const uint16_t* fb, int n) {
    int c = 0;
    for (int i = 0; i < n; ++i) if (fb[i]) ++c;
    return c;
}

void water_geometry() {
    CHECK(vxpe2d_water_wave_y(0, 0, 40, 0) == 0);
    for (int x = 0; x < 240; x += 3) {
        for (unsigned t = 0; t < 4000; t += 250) {
            const int y = vxpe2d_water_wave_y(x, t, 40, 5);
            CHECK(y >= -5 && y <= 5);
        }
    }
    CHECK(vxpe2d_water_wave_y(12, 700, 40, 5) == vxpe2d_water_wave_y(12, 700, 40, 5));
    CHECK(vxpe2d_water_float_y(20, 12, 700, 40, 5) ==
          20 + vxpe2d_water_wave_y(12, 700, 40, 5));

    static uint16_t fb[FB_W * FB_H];
    VxpeWaterStyle565 style = {
        (uint16_t)0x7FFF, (uint16_t)0x2C5F, (uint16_t)0x110F, (uint16_t)0xFFFF,
        40, 4, 18, 200};
    std::memset(fb, 0, sizeof(fb));
    vxpe2d_water_band(fb, FB_W, FB_H, 4, 10, 60, 24, 0, &style);
    int shallow = 0, mid = 0, deep = 0;
    for (int i = 0; i < FB_W * FB_H; ++i) {
        if (fb[i] == style.shallow_color) ++shallow;
        else if (fb[i] == style.mid_color) ++mid;
        else if (fb[i] == style.deep_color) ++deep;
    }
    CHECK(shallow > 20 && mid > 20 && deep > 20);

    int lo = FB_H, hi = -1;
    for (int x = 4; x < 64; ++x) {
        int sy = -1;
        for (int y = 0; y < FB_H; ++y) {
            if (fb[y * FB_W + x]) { sy = y; break; }
        }
        CHECK(sy >= 0);
        if (sy < lo) lo = sy;
        if (sy > hi) hi = sy;
    }
    CHECK(hi - lo >= 3);

    static uint16_t again[FB_W * FB_H];
    std::memset(again, 0, sizeof(again));
    vxpe2d_water_band(again, FB_W, FB_H, 4, 10, 60, 24, 0, &style);
    CHECK(std::memcmp(fb, again, sizeof(fb)) == 0);
    std::memset(again, 0, sizeof(again));
    vxpe2d_water_band(again, FB_W, FB_H, 4, 10, 60, 24, 250, &style);
    CHECK(std::memcmp(fb, again, sizeof(fb)) != 0);

    std::memset(fb, 0, sizeof(fb));
    vxpe2d_water_ring(fb, FB_W, FB_H, 48, 40, 12, 6, 2, 0xFFFFu, 255);
    CHECK(count_nonzero(fb, FB_W * FB_H) > 40);
    CHECK(fb[40 * FB_W + 48] == 0);

    std::memset(fb, 0, sizeof(fb));
    vxpe2d_water_rod_line(fb, FB_W, FB_H, 6, 60, 88, 24, 8, 0xFFFFu, 255);
    CHECK(count_nonzero(fb, FB_W * FB_H) > 50);
    const uint32_t sag_hash = hash565(fb, FB_W * FB_H);
    std::memset(fb, 0, sizeof(fb));
    vxpe2d_water_rod_line(fb, FB_W, FB_H, 6, 60, 88, 24, 0, 0xFFFFu, 255);
    CHECK(hash565(fb, FB_W * FB_H) != sag_hash);
}

void growth_clock() {
    VxpeGrowClock dry = {15000u, 55000u, 0u, 0u};
    VxpeGrowClock wet = {15000u, 55000u, 15000u, 1u};
    CHECK(vxpe2d_grow_progress(&dry) == 69);
    CHECK(vxpe2d_grow_progress(&wet) == 69); // continuous at the watering moment

    wet.elapsed_ms = 46999u;
    CHECK(vxpe2d_grow_progress(&wet) < 255);
    wet.elapsed_ms = 47000u;
    CHECK(vxpe2d_grow_progress(&wet) == 255);
    dry.elapsed_ms = 47000u;
    CHECK(vxpe2d_grow_progress(&dry) == 217);

    dry.elapsed_ms = 30000u;
    VxpeGrowClock late = {30000u, 55000u, 45000u, 1u};
    CHECK(vxpe2d_grow_progress(&late) == vxpe2d_grow_progress(&dry));

    VxpeGrowClock tiny = {1u, 0u, 0u, 0u};
    CHECK(vxpe2d_grow_progress(&tiny) == 255);
    CHECK(vxpe2d_grow_progress(nullptr) == 0);

    /* Long-running game: elapsed beyond the cycle must clamp before the 5/4
     * boost, because (elapsed - watered_at) * 5 would wrap a 32-bit ms clock. */
    VxpeGrowClock far = {0xFFFFFFF0u, 55000u, 0u, 1u};
    CHECK(vxpe2d_grow_progress(&far) == 255);
    far.watered = 0u;
    CHECK(vxpe2d_grow_progress(&far) == 255);

    CHECK(vxpe2d_grow_stage(0, 4) == 0);
    CHECK(vxpe2d_grow_stage(63, 4) == 0);
    CHECK(vxpe2d_grow_stage(64, 4) == 1);
    CHECK(vxpe2d_grow_stage(128, 4) == 2);
    CHECK(vxpe2d_grow_stage(192, 4) == 3);
    CHECK(vxpe2d_grow_stage(255, 4) == 3);
    CHECK(vxpe2d_grow_stage(255, 1) == 0);

    const uint16_t young = vxpe2d_grow_tint(0, 0);
    const uint16_t ripe = vxpe2d_grow_tint(254, 0);
    CHECK(bright(ripe) > bright(young));
    CHECK(vxpe2d_grow_tint(120, 3) == vxpe2d_grow_tint(120, 3));
    int distinct = 0;
    for (int seed = 0; seed < 8; ++seed) {
        if (vxpe2d_grow_tint(120, (uint8_t)seed) != vxpe2d_grow_tint(120, 0)) ++distinct;
    }
    CHECK(distinct >= 5);

    static uint16_t fb[32 * 32];
    std::memset(fb, 0, sizeof(fb));
    vxpe2d_grow_wet_flash(fb, 32, 32, 4, 4, 20, 12, 0, 0x07FFu);
    const int wet_pixels = count_nonzero(fb, 32 * 32);
    CHECK(wet_pixels > 100);
    std::memset(fb, 0, sizeof(fb));
    vxpe2d_grow_wet_flash(fb, 32, 32, 4, 4, 20, 12, 1500, 0x07FFu);
    CHECK(count_nonzero(fb, 32 * 32) == 0);

    std::memset(fb, 0, sizeof(fb));
    vxpe2d_grow_ripe_pulse(fb, 32, 32, 4, 4, 20, 12, 239, 0, 0xFFE0u);
    CHECK(count_nonzero(fb, 32 * 32) == 0);
    vxpe2d_grow_ripe_pulse(fb, 32, 32, 4, 4, 20, 12, 255, 0, 0xFFE0u);
    CHECK(count_nonzero(fb, 32 * 32) > 20);
}

void heat_cues() {
    static uint16_t fb[FB_W * FB_H];
    VxpeHeatStyle565 style = {(uint16_t)0xF800, (uint16_t)0xFD20, (uint16_t)0xFFE0};
    std::memset(fb, 0, sizeof(fb));
    vxpe2d_heat_flame(fb, FB_W, FB_H, 48, 60, 22, 8, 0, 220, &style);
    const int flame_pixels = count_nonzero(fb, FB_W * FB_H);
    CHECK(flame_pixels > 100);
    for (int y = 0; y < FB_H; ++y) {
        for (int x = 0; x < FB_W; ++x) {
            if (fb[y * FB_W + x]) CHECK(y <= 60);
        }
    }
    const uint32_t flame_a = hash565(fb, FB_W * FB_H);
    std::memset(fb, 0, sizeof(fb));
    vxpe2d_heat_flame(fb, FB_W, FB_H, 48, 60, 22, 8, 0, 0, &style);
    CHECK(count_nonzero(fb, FB_W * FB_H) == 0);
    vxpe2d_heat_flame(fb, FB_W, FB_H, 48, 60, 22, 8, 400, 220, &style);
    CHECK(hash565(fb, FB_W * FB_H) != flame_a);

    std::memset(fb, 0, sizeof(fb));
    vxpe2d_heat_steam(fb, FB_W, FB_H, 48, 40, 30, 0, 160, 0xFFFFu);
    CHECK(count_nonzero(fb, FB_W * FB_H) > 20);
    for (int y = 0; y < FB_H; ++y) {
        for (int x = 0; x < FB_W; ++x) {
            if (fb[y * FB_W + x]) CHECK(y <= 42);
        }
    }

    CHECK(vxpe2d_heat_brown(0xFFFFu, 0xF800u, 0) == 0xFFFFu);
    CHECK(vxpe2d_heat_brown(0xFFFFu, 0xF800u, 255) == 0xF800u);
    const uint16_t half = vxpe2d_heat_brown(0xFFFFu, 0xF800u, 128);
    CHECK(half != 0xFFFFu && half != 0xF800u);

    std::memset(fb, 0, sizeof(fb));
    vxpe2d_heat_progress_arc(fb, FB_W, FB_H, 48, 40, 24, 3, 0, 0xFFE0u);
    CHECK(count_nonzero(fb, FB_W * FB_H) == 0);
    vxpe2d_heat_progress_arc(fb, FB_W, FB_H, 48, 40, 24, 3, 128, 0xFFE0u);
    const int quarter = count_nonzero(fb, FB_W * FB_H);
    std::memset(fb, 0, sizeof(fb));
    vxpe2d_heat_progress_arc(fb, FB_W, FB_H, 48, 40, 24, 3, 255, 0xFFE0u);
    CHECK(count_nonzero(fb, FB_W * FB_H) > quarter);
}

} // namespace

int main() {
    water_geometry();
    growth_clock();
    heat_cues();
    if (g_fail) {
        std::fprintf(stderr, "vxpe_homestead: FAIL\n");
        return 1;
    }
    std::printf("vxpe_homestead: %s\n", "PASS");
    return 0;
}
