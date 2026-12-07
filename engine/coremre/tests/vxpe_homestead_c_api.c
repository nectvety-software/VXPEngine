/* C99 gate: the header must be usable from a plain C translation unit, and the
 * arithmetic contracts that other scenes depend on must hold through the C ABI. */

#include "graphics/VxpHomestead2D.h"

#include <stdio.h>
#include <string.h>

static int g_fail = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
            g_fail = 1;                                                   \
        }                                                                 \
    } while (0)

int main(void) {
    static uint16_t fb[64 * 48];
    VxpeWaterStyle565 water;
    VxpeGrowClock clock;
    VxpeHeatStyle565 heat;

    water.shallow_color = 0x7FFFu;
    water.mid_color = 0x2C5Fu;
    water.deep_color = 0x110Fu;
    water.glint_color = 0xFFFFu;
    water.wavelength_px = 40;
    water.amplitude_px = 4;
    water.depth_px = 12;
    water.glint_alpha = 160;

    memset(fb, 0, sizeof(fb));
    vxpe2d_water_band(fb, 64, 48, 0, 8, 64, 24, 0, &water);
    {
        int hit = 0;
        int i;
        for (i = 0; i < 64 * 48; ++i) if (fb[i]) ++hit;
        CHECK(hit > 200);
    }
    CHECK(vxpe2d_water_float_y(10, 21, 300, 40, 4) ==
          10 + vxpe2d_water_wave_y(21, 300, 40, 4));
    vxpe2d_water_ring(fb, 64, 48, 32, 24, 10, 5, 2, 0xFFFFu, 200);
    vxpe2d_water_rod_line(fb, 64, 48, 2, 40, 60, 12, 6, 0xFFFFu, 200);

    clock.elapsed_ms = 47000u;
    clock.cycle_ms = 55000u;
    clock.watered_at_ms = 15000u;
    clock.watered = 1u;
    CHECK(vxpe2d_grow_progress(&clock) == 255);
    clock.elapsed_ms = 46999u;
    CHECK(vxpe2d_grow_progress(&clock) < 255);
    CHECK(vxpe2d_grow_stage(192, 4) == 3);
    CHECK(vxpe2d_grow_tint(0, 0) != vxpe2d_grow_tint(255, 0));
    vxpe2d_grow_wet_flash(fb, 64, 48, 4, 4, 16, 10, 300, 0x07FFu);
    vxpe2d_grow_ripe_pulse(fb, 64, 48, 4, 4, 16, 10, 255, 500, 0xFFE0u);

    heat.outer_color = 0xF800u;
    heat.mid_color = 0xFD20u;
    heat.core_color = 0xFFE0u;
    vxpe2d_heat_flame(fb, 64, 48, 32, 40, 16, 6, 0, 200, &heat);
    vxpe2d_heat_steam(fb, 64, 48, 32, 30, 20, 0, 140, 0xFFFFu);
    CHECK(vxpe2d_heat_brown(0xFFFFu, 0xF800u, 0) == 0xFFFFu);
    CHECK(vxpe2d_heat_brown(0xFFFFu, 0xF800u, 255) == 0xF800u);
    vxpe2d_heat_progress_arc(fb, 64, 48, 32, 24, 16, 2, 200, 0xFFE0u);

    if (g_fail) {
        fprintf(stderr, "vxpe_homestead_c_api: FAIL\n");
        return 1;
    }
    printf("vxpe_homestead_c_api: PASS\n");
    return 0;
}
