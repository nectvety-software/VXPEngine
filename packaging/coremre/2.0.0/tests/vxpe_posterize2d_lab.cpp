/*
 * VxpPosterize2D lab: photo (P6 PPM) in, pixel-art frame (P6 PPM) out.
 * This is the visual-proof tool for the "lost memories" look - the harness
 * feeds it a real video frame and assembles the contact sheet. Not a ctest.
 *
 * usage: vxpe_posterize2d_lab <in.ppm> <out.ppm> [palette_max]
 */
#include "graphics/VxpPalette2D.h"
#include "graphics/VxpPosterize2D.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace {

bool read_ppm6(const char* path, uint16_t** out, int* w, int* h) {
    FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    char magic[3] = {0, 0, 0};
    if (std::fscanf(f, "%2s", magic) != 1 || std::strcmp(magic, "P6") != 0) {
        std::fclose(f);
        return false;
    }
    int width = 0, height = 0, maxval = 0;
    if (std::fscanf(f, "%d %d %d", &width, &height, &maxval) != 3 || maxval != 255 ||
        width <= 0 || height <= 0) {
        std::fclose(f);
        return false;
    }
    std::fgetc(f);  /* single whitespace after maxval */
    const int n = width * height;
    unsigned char* rgb = new unsigned char[n * 3];
    if (std::fread(rgb, 1, n * 3, f) != static_cast<size_t>(n * 3)) {
        delete[] rgb;
        std::fclose(f);
        return false;
    }
    std::fclose(f);
    uint16_t* px = new uint16_t[n];
    for (int i = 0; i < n; ++i) {
        px[i] = static_cast<uint16_t>((((rgb[i * 3] >> 3) & 31) << 11) |
                                      (((rgb[i * 3 + 1] >> 2) & 63) << 5) |
                                      ((rgb[i * 3 + 2] >> 3) & 31));
    }
    delete[] rgb;
    *out = px;
    *w = width;
    *h = height;
    return true;
}

bool write_ppm6(const char* path, const uint16_t* px, int w, int h) {
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; ++i) {
        const unsigned char r = static_cast<unsigned char>(((px[i] >> 11) & 31) * 255 / 31);
        const unsigned char g = static_cast<unsigned char>(((px[i] >> 5) & 63) * 255 / 63);
        const unsigned char b = static_cast<unsigned char>((px[i] & 31) * 255 / 31);
        std::fputc(r, f);
        std::fputc(g, f);
        std::fputc(b, f);
    }
    std::fclose(f);
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::printf("usage: vxpe_posterize2d_lab <in.ppm> <out.ppm> [palette_max]\n");
        return 2;
    }
    uint16_t* fb = nullptr;
    int w = 0, h = 0;
    if (!read_ppm6(argv[1], &fb, &w, &h)) {
        std::printf("lab: cannot read %s\n", argv[1]);
        return 1;
    }
    uint16_t* temp = new uint16_t[w * h];
    VxpePosterizeOpts opts;
    vxpe_po_opts_default(&opts);
    if (argc >= 4) opts.palette_max = static_cast<uint8_t>(std::atoi(argv[3]));

    VxpePalette2D palette;
    VxpePalCache cache;
    vxpe_pal_cache_reset(&cache);
    const clock_t t0 = std::clock();
    vxpe_po_frame(fb, temp, w, h, &opts, &palette, &cache);
    const clock_t t1 = std::clock();

    if (!write_ppm6(argv[2], fb, w, h)) {
        std::printf("lab: cannot write %s\n", argv[2]);
        return 1;
    }
    std::printf("lab: %dx%d palette=%d stage_ms=%.1f\n", w, h, palette.count,
                (t1 - t0) * 1000.0 / CLOCKS_PER_SEC);
    for (int k = 0; k < palette.count; ++k) std::printf("pal[%d]=%04X\n", k, palette.color[k]);
    delete[] temp;
    delete[] fb;
    return 0;
}
