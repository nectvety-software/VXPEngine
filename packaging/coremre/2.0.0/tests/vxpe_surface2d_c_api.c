#include "graphics/VxpSurface2D.h"

#include <assert.h>

int main(void) {
    uint16_t fb[32 * 32];
    for (int i = 0; i < 32 * 32; ++i) fb[i] = 0x1234u;

    VxpeSurface565 surface;
    vxpe2d_surface_init(&surface, fb, 32, 32, 0);
    vxpe2d_surface_set_clip(&surface, 4, 4, 20, 20);
    vxpe2d_surface_set_alpha(&surface, 200);
    vxpe2d_surface_set_blend(&surface, VXPE_BLEND_ALPHA);

    const int16_t triangle[6] = {6, 6, 22, 6, 14, 22};
    vxpe2d_surface_fill_polygon(&surface, triangle, 3, 0xF800u);
    vxpe2d_surface_circle(&surface, 14, 12, 5, 0x07E0u);
    vxpe2d_surface_fill_round_rect(&surface, 8, 8, 12, 10, 3, 0x001Fu);
    vxpe2d_surface_line(&surface, -100, 15, 100, 15, 0xFFFFu);

    assert(fb[15 * 32 + 14] != 0x1234u);
    assert(fb[3 * 32 + 3] == 0x1234u);
    assert(fb[31 * 32 + 31] == 0x1234u);
    return 0;
}
