#include "graphics/VxpHomestead2D.h"
#include "graphics/VxpFixedQ14.h"
#include "graphics/VxpSurface2D.h"

namespace {

inline int clamp_i(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

inline uint16_t rgba565(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

inline uint16_t lerp565(uint16_t a, uint16_t b, uint8_t t) {
    const uint32_t inv = 255u - t;
    const uint32_t ar = (a >> 11) & 31u, ag = (a >> 5) & 63u, ab = a & 31u;
    const uint32_t br = (b >> 11) & 31u, bg = (b >> 5) & 63u, bb = b & 31u;
    return (uint16_t)((((ar * inv + br * t + 127u) / 255u) << 11) |
                      (((ag * inv + bg * t + 127u) / 255u) << 5) |
                      ((ab * inv + bb * t + 127u) / 255u));
}

inline uint16_t blend565(uint16_t d, uint16_t s, uint8_t a) {
    if (!a) return d;
    if (a == 255) return s;
    const uint32_t inv = 255u - a;
    const uint32_t dr = (d >> 11) & 31u, dg = (d >> 5) & 63u, db = d & 31u;
    const uint32_t sr = (s >> 11) & 31u, sg = (s >> 5) & 63u, sb = s & 31u;
    return (uint16_t)((((sr * a + dr * inv + 127u) / 255u) << 11) |
                      (((sg * a + dg * inv + 127u) / 255u) << 5) |
                      ((sb * a + db * inv + 127u) / 255u));
}

inline void put(uint16_t* fb, int fw, int fh, int x, int y, uint16_t c, uint8_t a) {
    if (!fb || x < 0 || y < 0 || x >= fw || y >= fh || !a) return;
    uint16_t& d = fb[y * fw + x];
    d = blend565(d, c, a);
}

void hline(uint16_t* fb, int fw, int fh, int x0, int x1, int y, uint16_t c, uint8_t a) {
    if (!fb || y < 0 || y >= fh) return;
    if (x0 > x1) { const int t = x0; x0 = x1; x1 = t; }
    if (x0 < 0) x0 = 0;
    if (x1 >= fw) x1 = fw - 1;
    for (int x = x0; x <= x1; ++x) {
        if (a == 255) fb[y * fw + x] = c;
        else fb[y * fw + x] = blend565(fb[y * fw + x], c, a);
    }
}

void disc(uint16_t* fb, int fw, int fh, int cx, int cy, int r, uint16_t c, uint8_t a) {
    if (!fb || r < 0 || !a) return;
    const int r2 = r * r;
    for (int y = -r; y <= r; ++y) {
        for (int x = -r; x <= r; ++x) {
            if (x * x + y * y <= r2) put(fb, fw, fh, cx + x, cy + y, c, a);
        }
    }
}

} // namespace

extern "C" {

int vxpe2d_water_wave_y(int x, unsigned time_ms, int wavelength_px, int amplitude_px) {
    if (amplitude_px <= 0) return 0;
    if (wavelength_px < 8) wavelength_px = 8;
    const uint16_t a1 = (uint16_t)(((int32_t)x * 65536) / wavelength_px + (uint32_t)time_ms * 32u);
    const uint16_t a2 = (uint16_t)(((int32_t)x * 65536) / (wavelength_px * 2 + 1) -
                                   (uint32_t)time_ms * 21u);
    const int32_t s1 = vxpe_q14_sin(a1);
    const int32_t s2 = vxpe_q14_sin(a2);
    return (int)((int32_t)amplitude_px * (s1 * 2 + s2) / (3 * 16384));
}

int vxpe2d_water_float_y(int base_y, int x, unsigned time_ms, int wavelength_px, int amplitude_px) {
    return base_y + vxpe2d_water_wave_y(x, time_ms, wavelength_px, amplitude_px);
}

void vxpe2d_water_band(uint16_t* fb, int fb_w, int fb_h, int x, int y, int w, int h,
                       unsigned time_ms, const VxpeWaterStyle565* style) {
    if (!fb || !style || fb_w <= 0 || fb_h <= 0 || w <= 0 || h <= 0) return;
    const int wl = style->wavelength_px ? (int)style->wavelength_px : 48;
    const int amp = style->amplitude_px;
    const int depth = style->depth_px ? (int)style->depth_px : h;
    const int x0 = clamp_i(x, 0, fb_w);
    const int x1 = clamp_i(x + w, 0, fb_w);
    const int bottom = clamp_i(y + h, 0, fb_h);
    const int y_top = clamp_i(y - amp, 0, fb_h);
    const int d1 = y + depth / 3;
    const int d2 = y + (depth * 2) / 3;
    for (int cx = x0; cx < x1; ++cx) {
        const int sy = y + vxpe2d_water_wave_y(cx, time_ms, wl, amp);
        int py = sy < y_top ? y_top : sy;
        if (py < 0) py = 0;
        if (py >= bottom) continue;
        if (py < d1) {
            int e = d1 < bottom ? d1 : bottom;
            for (; py < e; ++py) fb[py * fb_w + cx] = style->shallow_color;
        }
        if (py < d2) {
            int e = d2 < bottom ? d2 : bottom;
            for (; py < e; ++py) fb[py * fb_w + cx] = style->mid_color;
        }
        for (; py < bottom; ++py) fb[py * fb_w + cx] = style->deep_color;
        if (style->glint_alpha && ((cx * 5 + (int)(time_ms / 90u)) % 13) == 0) {
            put(fb, fb_w, fb_h, cx, sy, style->glint_color, style->glint_alpha);
            put(fb, fb_w, fb_h, cx + 1, sy, style->glint_color,
                (uint8_t)(style->glint_alpha / 2));
        }
    }
}

void vxpe2d_water_ring(uint16_t* fb, int fb_w, int fb_h, int cx, int cy, int rx, int ry,
                       int thickness, uint16_t color, uint8_t alpha) {
    if (!fb || rx <= 0 || ry <= 0 || thickness <= 0 || !alpha) return;
    if (rx > 160) rx = 160;
    if (ry > 160) ry = 160;
    if (thickness > rx) thickness = rx;
    if (thickness > ry) thickness = ry;
    const int64_t outer = (int64_t)rx * rx * ry * ry;
    const int ix = rx - thickness, iy = ry - thickness;
    const int64_t inner = (ix > 0 && iy > 0) ? (int64_t)ix * ix * iy * iy : 0;
    const int x0 = clamp_i(cx - rx, 0, fb_w), x1 = clamp_i(cx + rx, 0, fb_w);
    const int y0 = clamp_i(cy - ry, 0, fb_h), y1 = clamp_i(cy + ry, 0, fb_h);
    for (int py = y0; py < y1; ++py) {
        const int dy = py - cy;
        for (int px = x0; px < x1; ++px) {
            const int dx = px - cx;
            const int64_t d = (int64_t)dx * dx * ry * ry + (int64_t)dy * dy * rx * rx;
            if (d <= outer && d >= inner) put(fb, fb_w, fb_h, px, py, color, alpha);
        }
    }
}

void vxpe2d_water_rod_line(uint16_t* fb, int fb_w, int fb_h, int tip_x, int tip_y,
                           int float_x, int float_y, int sag_px, uint16_t color,
                           uint8_t alpha) {
    if (!fb || !alpha) return;
    VxpeSurface565 s;
    vxpe2d_surface_init(&s, fb, fb_w, fb_h, fb_w);
    vxpe2d_surface_set_alpha(&s, alpha);
    int px = tip_x, py = tip_y;
    for (int i = 1; i <= 16; ++i) {
        const int nx = tip_x + (float_x - tip_x) * i / 16;
        int ny = tip_y + (float_y - tip_y) * i / 16;
        ny += sag_px * 4 * i * (16 - i) / 256;
        vxpe2d_surface_line(&s, px, py, nx, ny, color);
        px = nx;
        py = ny;
    }
}

uint8_t vxpe2d_grow_progress(const VxpeGrowClock* clock) {
    if (!clock) return 0;
    const uint32_t cycle = clock->cycle_ms ? clock->cycle_ms : 1u;
    uint32_t elapsed = clock->elapsed_ms;
    if (elapsed >= cycle) return 255;
    if (clock->watered && clock->watered_at_ms <= elapsed) {
        const uint32_t before = clock->watered_at_ms;
        elapsed = before + ((elapsed - before) * 5u) / 4u;
    }
    if (elapsed >= cycle) return 255;
    return (uint8_t)((elapsed * 255u) / cycle);
}

uint8_t vxpe2d_grow_stage(uint8_t progress, uint8_t stages) {
    if (stages <= 1) return 0;
    if (progress >= 255) return (uint8_t)(stages - 1);
    uint16_t s = ((uint16_t)progress * stages) >> 8;
    if (s >= stages) s = stages - 1;
    return (uint8_t)s;
}

uint16_t vxpe2d_grow_tint(uint8_t progress, uint8_t cell_seed) {
    static const int8_t kJitter[8] = {-6, -3, 0, 2, 5, -1, 3, -4};
    int level = 196 + ((int)progress * 59) / 255 + kJitter[cell_seed & 7u];
    level = clamp_i(level, 180, 255);
    const int r = clamp_i(level + 10, 0, 255);
    const int g = level;
    const int b = clamp_i(level - 14, 0, 255);
    return rgba565((uint8_t)r, (uint8_t)g, (uint8_t)b);
}

void vxpe2d_grow_wet_flash(uint16_t* fb, int fb_w, int fb_h, int x, int y, int w, int h,
                           uint16_t age_ms, uint16_t color) {
    if (!fb || age_ms >= 1500u || w <= 0 || h <= 0) return;
    const uint8_t a = (uint8_t)(((1500u - age_ms) * 180u) / 1500u);
    const int x0 = clamp_i(x, 0, fb_w), x1 = clamp_i(x + w, 0, fb_w);
    const int y0 = clamp_i(y, 0, fb_h), y1 = clamp_i(y + h, 0, fb_h);
    for (int py = y0; py < y1; ++py) {
        for (int px = x0; px < x1; ++px) {
            if (((px ^ py) & 1) == 0) put(fb, fb_w, fb_h, px, py, color, a);
        }
    }
}

void vxpe2d_grow_ripe_pulse(uint16_t* fb, int fb_w, int fb_h, int x, int y, int w, int h,
                            uint8_t progress, unsigned time_ms, uint16_t color) {
    if (!fb || progress < 240 || w < 2 || h < 2) return;
    const int32_t s = vxpe_q14_sin((uint16_t)((uint32_t)time_ms * 48u));
    const uint8_t a = (uint8_t)(56 + ((s + 16384) * 72) / 32768);
    const int x0 = clamp_i(x, 0, fb_w), x1 = clamp_i(x + w - 1, 0, fb_w - 1);
    const int y0 = clamp_i(y, 0, fb_h), y1 = clamp_i(y + h - 1, 0, fb_h - 1);
    if (x0 >= x1 || y0 >= y1) return;
    for (int px = x0; px <= x1; ++px) {
        put(fb, fb_w, fb_h, px, y0, color, a);
        put(fb, fb_w, fb_h, px, y1, color, a);
    }
    for (int py = y0; py <= y1; ++py) {
        put(fb, fb_w, fb_h, x0, py, color, a);
        put(fb, fb_w, fb_h, x1, py, color, a);
    }
}

void vxpe2d_heat_flame(uint16_t* fb, int fb_w, int fb_h, int cx, int base_y, int height,
                       int half_width, unsigned time_ms, uint8_t intensity,
                       const VxpeHeatStyle565* style) {
    if (!fb || !style || height <= 0 || half_width <= 0 || !intensity) return;
    for (int i = 0; i < height; ++i) {
        const int py = base_y - i;
        if (py < 0) break;
        if (py >= fb_h) continue;
        const int taper = half_width - (half_width * i) / height;
        const int32_t flick = vxpe_q14_sin((uint16_t)((uint32_t)time_ms * 24u + (uint32_t)i * 777u));
        const int32_t sway = vxpe_q14_sin((uint16_t)((uint32_t)time_ms * 11u + (uint32_t)i * 400u));
        const int flick_px = (int)((flick * (i + 8)) >> 16);
        const int sway_px = (int)((sway * i * 4) >> 16);
        const int outer = taper + flick_px;
        const int midw = (outer * 2) / 3;
        const int core = outer / 3;
        const int cxx = cx + sway_px;
        const uint8_t ao = (uint8_t)(intensity / 2);
        const uint8_t am = (uint8_t)(((uint16_t)intensity * 3u) / 4u);
        if (outer > 0) hline(fb, fb_w, fb_h, cxx - outer, cxx + outer, py,
                             style->outer_color, ao);
        if (midw > 0) hline(fb, fb_w, fb_h, cxx - midw, cxx + midw, py,
                            style->mid_color, am);
        if (core > 0) hline(fb, fb_w, fb_h, cxx - core, cxx + core, py,
                            style->core_color, intensity);
    }
}

void vxpe2d_heat_steam(uint16_t* fb, int fb_w, int fb_h, int cx, int y, int rise_px,
                       unsigned time_ms, uint8_t alpha, uint16_t color) {
    if (!fb || rise_px <= 0 || !alpha) return;
    for (int i = 0; i < 3; ++i) {
        const uint32_t p = ((uint32_t)time_ms / 6u + (uint32_t)i * 37u) % (uint32_t)rise_px;
        const int py = y - (int)p;
        const int32_t sway = vxpe_q14_sin((uint16_t)((uint32_t)time_ms * 9u + (uint32_t)i * 1000u));
        const int px = cx + (int)((sway * (int32_t)p) / (16384 * 4));
        const uint8_t a = (uint8_t)(((uint32_t)alpha * (uint32_t)(rise_px - (int)p)) /
                                    (uint32_t)rise_px);
        disc(fb, fb_w, fb_h, px, py, 2, color, a);
    }
}

uint16_t vxpe2d_heat_brown(uint16_t raw, uint16_t cooked, uint8_t doneness) {
    return lerp565(raw, cooked, doneness);
}

void vxpe2d_heat_progress_arc(uint16_t* fb, int fb_w, int fb_h, int cx, int cy, int radius,
                              int thickness, uint8_t progress, uint16_t color) {
    if (!fb || radius <= 0 || !progress) return;
    if (thickness < 1) thickness = 1;
    const int steps = ((int)progress * 128) / 255;
    const int r = radius;
    const int rr = thickness > 2 ? thickness / 2 : 1;
    for (int i = 0; i <= steps; ++i) {
        const uint16_t angle = (uint16_t)(49152u + ((uint32_t)i * 512u));
        const int32_t sn = vxpe_q14_sin(angle);
        const int32_t cs = vxpe_q14_sin((uint16_t)(angle + 16384u));
        const int x = cx + (int)((cs * r) >> 14);
        const int y = cy + (int)((sn * r) >> 14);
        disc(fb, fb_w, fb_h, x, y, rr, color, 230);
    }
}

} // extern "C"
