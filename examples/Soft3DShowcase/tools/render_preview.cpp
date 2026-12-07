/* Host preview renderer: writes one PPM per stage at 240x320 so the sample can
 * be inspected without a handset. Not part of the app build. */
#include "showcase.h"
#include "graphics/VxpRender2D.h"
#include <cstdio>
#include <cstring>

static const int LW = 120, LH = 160, W = 240, H = 320;

static uint16_t low[LW * LH];
static uint16_t depth[LW * LH];
static uint16_t out[W * H];

static int render(const ShowState& st, const char* path) {
    show_draw(low, depth, LW, LH, &st);
    vxpe2d_upscale2x565(out, W, H, low, LW, LH);
    FILE* f = std::fopen(path, "wb");
    if (!f) return 1;
    std::fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; ++i) {
        uint16_t c = out[i];
        unsigned char rgb[3] = {(unsigned char)(((c >> 11) & 31) * 255 / 31),
                                (unsigned char)(((c >> 5) & 63) * 255 / 63),
                                (unsigned char)((c & 31) * 255 / 31)};
        std::fwrite(rgb, 1, 3, f);
    }
    std::fclose(f);
    return 0;
}

int main(int argc, char** argv) {
    const char* dir = argc > 1 ? argv[1] : ".";
    ShowState st;
    show_reset_state(&st);
    st.auto_spin = 0;
    st.spin = 32;

    char path[512];
    for (int s = 0; s < SHOW_STAGE_COUNT; ++s) {
        st.stage = (uint8_t)s;
        std::snprintf(path, sizeof(path), "%s/stage%d.ppm", dir, s);
        if (render(st, path)) return 1;
    }
    st.stage = SHOW_STAGE_SHADOW;
    st.depth_view = 1;
    std::snprintf(path, sizeof(path), "%s/stage_depth.ppm", dir);
    if (render(st, path)) return 1;

    st.depth_view = 0;
    st.stage = SHOW_STAGE_PRIMITIVES;
    st.wireframe = 1;
    std::snprintf(path, sizeof(path), "%s/stage_wire.ppm", dir);
    if (render(st, path)) return 1;

    std::printf("wrote previews to %s\n", dir);
    return 0;
}
