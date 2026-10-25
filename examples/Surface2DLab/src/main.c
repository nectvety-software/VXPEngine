/* Surface2DLab - 240x320 VXPEngine sample for the HAGL-inspired VxpSurface2D core.
 *
 * Everything inside the lab viewport is drawn through VxpeSurface565:
 *   - a clipped grid that visibly spills when CLIP is off
 *   - circle rings, crosshair lines and an additive radar sweep
 *   - a rotating concave 10-vertex star (surface_fill_polygon)
 *   - ellipse orbit + orbiting dots
 *   - triangle pointer, alpha scanline, filled blips
 *   - rounded-rect panels, pills and span bars with ALPHA/ADD blends
 *
 * Controls:
 *   4/6 or Left/Right : sweep + star speed
 *   2/8 or Up/Down    : zoom
 *   5 / OK            : toggle clip
 *   0                 : next palette
 *   7                 : static primitive card (frame-hash fixture)
 *   Clear             : reset
 *   Back/right softkey: exit
 *   Pen tap/drag      : move the core; tap the bottom panel to toggle clip
 */
#include "vmsys.h"
#include "vmio.h"
#include "vmgraph.h"
#include "vmtimer.h"
#include "graphics/VxpRender2D.h"
#include "graphics/VxpSurface2D.h"
#include "graphics/VxpPixelFont.h"
#include <stdint.h>
#include <string.h>

#define SW 240
#define SH 320

#define PANEL_X 8
#define PANEL_Y 52
#define PANEL_W 224
#define PANEL_H 184

#define VIEW_X 16
#define VIEW_Y 60
#define VIEW_W 208
#define VIEW_H 168

#define BOTTOM_Y 242
#define BOTTOM_H 62

/* Static primitive card (key 7): 3x4 fixture cells, a clip hatch band and a
 * footer. Fixed colours and no tick input, so its frame hash is stable. */
#define CARD_X0 8
#define CARD_Y0 30
#define CARD_CW 68
#define CARD_CH 56
#define CARD_GX 76
#define CARD_GY 60
#define CARD_BAND_Y 274

enum {
    C_BG0 = 0,
    C_BG1,
    C_PANEL,
    C_PANEL2,
    C_ACCENT,
    C_HOT,
    C_DIM,
    C_INK,
    C_GRID,
    C_COUNT
};

static VMINT g_layer = -1;
static VMINT g_timer = -1;
static int g_tick = 0;
static int g_frame_ms = 0;
static int g_clip_on = 1;
static int g_card = 0;
static int g_palette = 0;
static int g_speed = 2;
static int g_zoom = 1;
static int g_center_x = VIEW_X + VIEW_W / 2;
static int g_center_y = VIEW_Y + VIEW_H / 2;
static uint16_t g_palette565[C_COUNT];

static VxpeSurface565 g_surface;
static VxpeSurface565 g_view;

/* Q2.14 sine table, 64 steps over 256 Q8 angle units.
 * The stored samples are Q7, so sin_q8() scales them by 128 to keep the
 * call sites' `(radius * cos_q8(angle)) >> 14` pixel math exact. */
static const int16_t SIN_Q14[64] = {
    0, 12, 25, 37, 49, 60, 71, 81, 90, 98, 106, 112, 117, 122, 125, 126,
    127, 126, 125, 122, 117, 112, 106, 98, 90, 81, 71, 60, 49, 37, 25, 12,
    0, -12, -25, -37, -49, -60, -71, -81, -90, -98, -106, -112, -117, -122,
    -125, -126, -127, -126, -125, -122, -117, -112, -106, -98, -90, -81,
    -71, -60, -49, -37, -25, -12
};

static const uint8_t BLIP_ANGLE[6] = {18, 72, 130, 188, 232, 250};
static const uint8_t BLIP_DIST[6] = {26, 45, 53, 33, 58, 20};

static VMUINT16* framebuffer(void) {
    return (VMUINT16*)vm_graphic_get_layer_buffer(g_layer);
}

static int clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static int sin_q8(int angle) {
    return SIN_Q14[(angle & 255) >> 2] << 7;
}

static int cos_q8(int angle) {
    return sin_q8(angle + 64);
}

static int u2s(char* out, unsigned value) {
    char tmp[10];
    int n = 0, i;
    do {
        tmp[n++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value && n < (int)sizeof(tmp));
    for (i = 0; i < n; ++i) out[i] = tmp[n - 1 - i];
    out[n] = 0;
    return n;
}

static void palette_apply(int index) {
    switch (index & 3) {
    case 1:
        g_palette565[C_BG0] = vxpe2d_rgb565(20, 6, 30);
        g_palette565[C_BG1] = vxpe2d_rgb565(64, 16, 58);
        g_palette565[C_PANEL] = vxpe2d_rgb565(34, 12, 44);
        g_palette565[C_PANEL2] = vxpe2d_rgb565(56, 22, 66);
        g_palette565[C_ACCENT] = vxpe2d_rgb565(255, 80, 190);
        g_palette565[C_HOT] = vxpe2d_rgb565(110, 235, 255);
        g_palette565[C_DIM] = vxpe2d_rgb565(110, 70, 120);
        g_palette565[C_INK] = vxpe2d_rgb565(10, 4, 16);
        g_palette565[C_GRID] = vxpe2d_rgb565(70, 30, 80);
        break;
    case 2:
        g_palette565[C_BG0] = vxpe2d_rgb565(20, 12, 6);
        g_palette565[C_BG1] = vxpe2d_rgb565(60, 34, 14);
        g_palette565[C_PANEL] = vxpe2d_rgb565(30, 20, 10);
        g_palette565[C_PANEL2] = vxpe2d_rgb565(56, 38, 18);
        g_palette565[C_ACCENT] = vxpe2d_rgb565(255, 170, 60);
        g_palette565[C_HOT] = vxpe2d_rgb565(255, 240, 180);
        g_palette565[C_DIM] = vxpe2d_rgb565(120, 90, 60);
        g_palette565[C_INK] = vxpe2d_rgb565(12, 8, 4);
        g_palette565[C_GRID] = vxpe2d_rgb565(80, 55, 28);
        break;
    case 3:
        g_palette565[C_BG0] = vxpe2d_rgb565(4, 18, 14);
        g_palette565[C_BG1] = vxpe2d_rgb565(18, 52, 36);
        g_palette565[C_PANEL] = vxpe2d_rgb565(10, 28, 22);
        g_palette565[C_PANEL2] = vxpe2d_rgb565(20, 46, 34);
        g_palette565[C_ACCENT] = vxpe2d_rgb565(110, 255, 170);
        g_palette565[C_HOT] = vxpe2d_rgb565(245, 255, 220);
        g_palette565[C_DIM] = vxpe2d_rgb565(70, 110, 90);
        g_palette565[C_INK] = vxpe2d_rgb565(3, 12, 8);
        g_palette565[C_GRID] = vxpe2d_rgb565(30, 70, 52);
        break;
    default:
        g_palette565[C_BG0] = vxpe2d_rgb565(6, 10, 22);
        g_palette565[C_BG1] = vxpe2d_rgb565(24, 46, 64);
        g_palette565[C_PANEL] = vxpe2d_rgb565(14, 20, 34);
        g_palette565[C_PANEL2] = vxpe2d_rgb565(26, 38, 58);
        g_palette565[C_ACCENT] = vxpe2d_rgb565(80, 220, 190);
        g_palette565[C_HOT] = vxpe2d_rgb565(255, 205, 80);
        g_palette565[C_DIM] = vxpe2d_rgb565(74, 96, 118);
        g_palette565[C_INK] = vxpe2d_rgb565(5, 7, 14);
        g_palette565[C_GRID] = vxpe2d_rgb565(36, 58, 78);
        break;
    }
}

static void draw_text(uint16_t* fb, int x, int y, const char* text, int font,
                      int scale, uint16_t color, uint8_t effects) {
    VxpeFontStyle style;
    VxpeRectI clip;
    vxpe_font_style_default(&style);
    style.font_id = (uint8_t)font;
    style.scale = (uint8_t)scale;
    style.effects = effects;
    style.color565 = color;
    style.shadow565 = g_palette565[C_INK];
    style.outline565 = g_palette565[C_INK];
    style.highlight565 = g_palette565[C_HOT];
    clip.x = 0;
    clip.y = 0;
    clip.w = SW;
    clip.h = SH;
    vxpe_font_draw(fb, SW, SH, x, y, text, &style, clip);
}

static void draw_text_center(uint16_t* fb, int cx, int y, const char* text,
                             int font, int scale, uint16_t color,
                             uint8_t effects) {
    VxpeFontStyle style;
    vxpe_font_style_default(&style);
    style.font_id = (uint8_t)font;
    style.scale = (uint8_t)scale;
    draw_text(fb, cx - vxpe_font_measure(text, &style) / 2, y, text, font,
              scale, color, effects);
}

static int view_radius(void) {
    return 48 + g_zoom * 8;
}

static void clamp_center(void) {
    const int radius = view_radius();
    g_center_x = clampi(g_center_x, VIEW_X + radius, VIEW_X + VIEW_W - radius);
    g_center_y = clampi(g_center_y, VIEW_Y + radius, VIEW_Y + VIEW_H - radius);
}

static void reset_view(void) {
    g_center_x = VIEW_X + VIEW_W / 2;
    g_center_y = VIEW_Y + VIEW_H / 2;
    g_speed = 2;
    g_zoom = 1;
    g_clip_on = 1;
    clamp_center();
}

static void build_star(int cx, int cy, int outer, int inner, int phase,
                       int16_t* vertices) {
    int i;
    for (i = 0; i < 10; ++i) {
        const int angle = phase + (i * 256) / 10;
        const int radius = (i & 1) ? inner : outer;
        vertices[i * 2] = (int16_t)(cx + ((radius * cos_q8(angle)) >> 14));
        vertices[i * 2 + 1] = (int16_t)(cy + ((radius * sin_q8(angle)) >> 14));
    }
}

static void draw_view_content(VxpeSurface565* s, int cx, int cy, int radius) {
    int i, x, y;
    int phase = g_tick * (2 + g_speed);
    int16_t star[20];

    vxpe2d_surface_set_alpha(s, 255);
    vxpe2d_surface_set_blend(s, VXPE_BLEND_COPY);

    /* Clipped grid: hline/vline are the fast span path. With CLIP off these
     * lines spill into the panel gaps outside the viewport. */
    for (x = VIEW_X - 16; x <= VIEW_X + VIEW_W + 16; x += 16) {
        vxpe2d_surface_vline(s, x, VIEW_Y - 12, VIEW_H + 24,
                             g_palette565[C_GRID]);
    }
    for (y = VIEW_Y - 16; y <= VIEW_Y + VIEW_H + 16; y += 16) {
        vxpe2d_surface_hline(s, VIEW_X - 12, y, VIEW_W + 24,
                             g_palette565[C_GRID]);
    }

    /* Additive ellipse halo: exercises the row-span ellipse fill. */
    vxpe2d_surface_set_alpha(s, 55);
    vxpe2d_surface_set_blend(s, VXPE_BLEND_ADD);
    vxpe2d_surface_fill_ellipse(s, cx, cy, radius - 10, (radius * 2) / 5,
                                g_palette565[C_ACCENT]);
    vxpe2d_surface_set_alpha(s, 255);
    vxpe2d_surface_set_blend(s, VXPE_BLEND_COPY);

    /* Radar rings + crosshair. */
    vxpe2d_surface_circle(s, cx, cy, 16, g_palette565[C_DIM]);
    vxpe2d_surface_circle(s, cx, cy, 32, g_palette565[C_DIM]);
    vxpe2d_surface_circle(s, cx, cy, radius - 10, g_palette565[C_DIM]);
    vxpe2d_surface_line(s, VIEW_X, cy, VIEW_X + VIEW_W, cy,
                        g_palette565[C_DIM]);
    vxpe2d_surface_line(s, cx, VIEW_Y, cx, VIEW_Y + VIEW_H,
                        g_palette565[C_DIM]);

    /* Ellipse orbit. */
    vxpe2d_surface_ellipse(s, cx, cy, radius - 14, (radius * 2) / 5,
                           g_palette565[C_GRID]);

    /* Additive radar sweep with a fading trail. */
    for (i = 0; i < 7; ++i) {
        const int angle = phase - i * 7;
        const int ex = cx + (((radius - 2) * cos_q8(angle)) >> 14);
        const int ey = cy + (((radius - 2) * sin_q8(angle)) >> 14);
        const int alpha = 150 - i * 18;
        if (alpha <= 0) break;
        vxpe2d_surface_set_alpha(s, (uint8_t)alpha);
        vxpe2d_surface_set_blend(s, VXPE_BLEND_ADD);
        vxpe2d_surface_line(s, cx, cy, ex, ey, g_palette565[C_ACCENT]);
    }

    /* Rotating concave star: fill + outline use different blend paths. */
    build_star(cx, cy, (radius * 45) / 100, (radius * 19) / 100, -phase * 2,
               star);
    vxpe2d_surface_set_alpha(s, 190);
    vxpe2d_surface_set_blend(s, VXPE_BLEND_ALPHA);
    vxpe2d_surface_fill_polygon(s, star, 10, g_palette565[C_ACCENT]);
    vxpe2d_surface_set_alpha(s, 255);
    vxpe2d_surface_set_blend(s, VXPE_BLEND_COPY);
    vxpe2d_surface_polygon(s, star, 10, g_palette565[C_HOT]);

    /* Triangle pointer: fill + separate outline path. */
    vxpe2d_surface_fill_triangle(s, cx, cy - ((radius * 45) / 100) - 13,
                                 cx - 6, cy - ((radius * 45) / 100) - 3,
                                 cx + 6, cy - ((radius * 45) / 100) - 3,
                                 g_palette565[C_HOT]);
    vxpe2d_surface_triangle(s, cx, cy - ((radius * 45) / 100) - 13,
                            cx - 6, cy - ((radius * 45) / 100) - 3,
                            cx + 6, cy - ((radius * 45) / 100) - 3,
                            g_palette565[C_ACCENT]);

    /* Orbiting dots on the ellipse. */
    vxpe2d_surface_set_alpha(s, 230);
    vxpe2d_surface_set_blend(s, VXPE_BLEND_ADD);
    for (i = 0; i < 4; ++i) {
        const int angle = phase * 2 + i * 64;
        const int ox = cx + (((radius - 14) * cos_q8(angle)) >> 14);
        const int oy = cy + ((((radius * 2) / 5) * sin_q8(angle)) >> 14);
        vxpe2d_surface_fill_circle(s, ox, oy, 2 + (i & 1),
                                   g_palette565[C_HOT]);
    }

    /* Fixed blips, pulsing with the frame counter. */
    for (i = 0; i < 6; ++i) {
        const int rr = (BLIP_DIST[i] * radius) / 60;
        const int angle = BLIP_ANGLE[i] + (g_tick >> 3);
        const int bx = cx + ((rr * cos_q8(angle)) >> 14);
        const int by = cy + ((rr * sin_q8(angle)) >> 14);
        vxpe2d_surface_fill_circle(s, bx, by, 2 + ((g_tick + i) & 1),
                                   g_palette565[C_ACCENT]);
    }

    /* Nested clip: intersect_clip() on a copy of the viewport surface. The
     * scanline and compass ticks are clipped to this inner rectangle. */
    {
        VxpeSurface565 inset = *s;
        const int x0 = VIEW_X + 3;
        const int y0 = VIEW_Y + 3;
        const int x1 = VIEW_X + VIEW_W - 4;
        const int y1 = VIEW_Y + VIEW_H - 4;
        vxpe2d_surface_intersect_clip(&inset, x0, y0, VIEW_W - 6, VIEW_H - 6);

        vxpe2d_surface_set_alpha(&inset, 70);
        vxpe2d_surface_set_blend(&inset, VXPE_BLEND_ADD);
        vxpe2d_surface_fill_rect(&inset, VIEW_X, VIEW_Y + (g_tick * 3) % VIEW_H,
                                 VIEW_W, 1, g_palette565[C_ACCENT]);
        vxpe2d_surface_set_alpha(&inset, 255);
        vxpe2d_surface_set_blend(&inset, VXPE_BLEND_COPY);
        vxpe2d_surface_hline(&inset, x0, y0, 12, g_palette565[C_ACCENT]);
        vxpe2d_surface_vline(&inset, x0, y0, 12, g_palette565[C_ACCENT]);
        vxpe2d_surface_hline(&inset, x1 - 11, y0, 12, g_palette565[C_ACCENT]);
        vxpe2d_surface_vline(&inset, x1, y0, 12, g_palette565[C_ACCENT]);
        vxpe2d_surface_hline(&inset, x0, y1, 12, g_palette565[C_ACCENT]);
        vxpe2d_surface_vline(&inset, x0, y1 - 11, 12, g_palette565[C_ACCENT]);
        vxpe2d_surface_hline(&inset, x1 - 11, y1, 12, g_palette565[C_ACCENT]);
        vxpe2d_surface_vline(&inset, x1, y1 - 11, 12, g_palette565[C_ACCENT]);

        /* Eight single-pixel compass ticks around the core. */
        for (i = 0; i < 8; ++i) {
            const int angle = i * 32;
            const int px = cx + (((radius - 18) * cos_q8(angle)) >> 14);
            const int py = cy + (((radius - 18) * sin_q8(angle)) >> 14);
            vxpe2d_surface_pixel(&inset, px, py, g_palette565[C_HOT]);
        }
    }

    /* Core marker. */
    vxpe2d_surface_set_alpha(s, 255);
    vxpe2d_surface_set_blend(s, VXPE_BLEND_COPY);
    vxpe2d_surface_fill_circle(s, cx, cy, 5, g_palette565[C_HOT]);
    vxpe2d_surface_circle(s, cx, cy, 9, g_palette565[C_ACCENT]);
}

static void draw_header(VMUINT16* fb) {
    char buf[16];
    int n;

    draw_text_center(fb, SW / 2, 6, "SURFACE 2D LAB", VXPE_FONT_DISPLAY, 2,
                     g_palette565[C_HOT],
                     VXPE_FONT_SHADOW | VXPE_FONT_OUTLINE);
    draw_text_center(fb, SW / 2, 26, "CLIP / ALPHA / VECTOR CORE",
                     VXPE_FONT_UI, 1, g_palette565[C_ACCENT],
                     VXPE_FONT_SHADOW);

    n = 0;
    buf[n++] = 'M';
    buf[n++] = 'S';
    buf[n++] = ' ';
    n += u2s(buf + n, (unsigned)(g_frame_ms < 0 ? 0 : g_frame_ms));
    draw_text(fb, 12, 38, buf, VXPE_FONT_UI, 1, g_palette565[C_DIM],
              VXPE_FONT_SHADOW);

    vxpe2d_surface_set_alpha(&g_surface, 235);
    vxpe2d_surface_set_blend(&g_surface, VXPE_BLEND_ALPHA);
    vxpe2d_surface_fill_round_rect(&g_surface, 166, 36, 64, 14, 7,
                                   g_palette565[C_PANEL2]);
    vxpe2d_surface_set_alpha(&g_surface, 255);
    vxpe2d_surface_set_blend(&g_surface, VXPE_BLEND_COPY);
    vxpe2d_surface_round_rect(&g_surface, 166, 36, 64, 14, 7,
                              g_palette565[g_clip_on ? C_ACCENT : C_DIM]);
    draw_text_center(fb, 198, 39, g_clip_on ? "CLIP ON" : "CLIP OFF",
                     VXPE_FONT_UI, 1,
                     g_palette565[g_clip_on ? C_ACCENT : C_DIM],
                     VXPE_FONT_SHADOW);
}

static void draw_bottom(VMUINT16* fb) {
    char buf[16];
    int i, n;

    vxpe2d_surface_set_alpha(&g_surface, 238);
    vxpe2d_surface_set_blend(&g_surface, VXPE_BLEND_ALPHA);
    vxpe2d_surface_fill_round_rect(&g_surface, PANEL_X, BOTTOM_Y, PANEL_W,
                                   BOTTOM_H, 10, g_palette565[C_PANEL]);
    vxpe2d_surface_set_alpha(&g_surface, 255);
    vxpe2d_surface_set_blend(&g_surface, VXPE_BLEND_COPY);
    vxpe2d_surface_round_rect(&g_surface, PANEL_X, BOTTOM_Y, PANEL_W,
                              BOTTOM_H, 10, g_palette565[C_DIM]);

    draw_text(fb, 16, 246, "SPAN / ALPHA / CLIP", VXPE_FONT_UI, 1,
              g_palette565[C_HOT], VXPE_FONT_SHADOW);
    n = 0;
    buf[n++] = 'P';
    buf[n++] = 'A';
    buf[n++] = 'L';
    buf[n++] = ' ';
    n += u2s(buf + n, (unsigned)(g_palette + 1));
    draw_text(fb, 128, 246, buf, VXPE_FONT_UI, 1, g_palette565[C_DIM],
              VXPE_FONT_SHADOW);

    /* Five rounded span bars with alpha fill and an additive top cap. */
    vxpe2d_surface_set_alpha(&g_surface, 210);
    vxpe2d_surface_set_blend(&g_surface, VXPE_BLEND_ALPHA);
    for (i = 0; i < 8; ++i) {
        const int h = 6 + ((g_tick * 3 + i * 7) % 19);
        const int x = 18 + i * 25;
        vxpe2d_surface_fill_round_rect(&g_surface, x, 286 - h, 16, h, 3,
                                       (i & 1) ? g_palette565[C_HOT]
                                               : g_palette565[C_ACCENT]);
    }
    vxpe2d_surface_fill_rect(&g_surface, 16, 286, 208, 1,
                             g_palette565[C_DIM]);
    vxpe2d_surface_set_alpha(&g_surface, 120);
    vxpe2d_surface_set_blend(&g_surface, VXPE_BLEND_ADD);
    for (i = 0; i < 8; ++i) {
        const int h = 6 + ((g_tick * 3 + i * 7) % 19);
        const int x = 18 + i * 25;
        vxpe2d_surface_fill_rect(&g_surface, x, 286 - h, 16, 2,
                                 g_palette565[C_HOT]);
    }
    vxpe2d_surface_set_alpha(&g_surface, 255);
    vxpe2d_surface_set_blend(&g_surface, VXPE_BLEND_COPY);

    vxpe2d_surface_fill_round_rect(&g_surface, 160, 246, 68, 14, 7,
                                   g_palette565[g_clip_on ? C_ACCENT : C_PANEL2]);
    vxpe2d_surface_round_rect(&g_surface, 160, 246, 68, 14, 7,
                              g_palette565[g_clip_on ? C_HOT : C_DIM]);
    draw_text_center(fb, 194, 249, g_clip_on ? "CLIP ON" : "CLIP OFF",
                     VXPE_FONT_UI, 1,
                     g_palette565[g_clip_on ? C_INK : C_DIM],
                     g_clip_on ? 0 : VXPE_FONT_SHADOW);

    draw_text_center(fb, SW / 2, 306, "4/6 SPEED  2/8 ZOOM  5 CLIP  0 PAL",
                     VXPE_FONT_UI, 1, g_palette565[C_DIM],
                     VXPE_FONT_SHADOW);
}

/* One fixture cell: a copy of the frame surface clipped to the cell rect.
 * Every primitive below therefore also proves clip scissoring. */
static VxpeSurface565 card_cell(int col, int row, uint16_t fill, uint16_t edge) {
    VxpeSurface565 c = g_surface;
    const int x = CARD_X0 + col * CARD_GX;
    const int y = CARD_Y0 + row * CARD_GY;
    vxpe2d_surface_set_clip(&c, x, y, CARD_CW, CARD_CH);
    vxpe2d_surface_fill_rect(&c, x, y, CARD_CW, CARD_CH, fill);
    vxpe2d_surface_rect(&c, x, y, CARD_CW, CARD_CH, edge);
    return c;
}

/* Deterministic fixture for the automated frame-hash regression. Nothing here
 * reads g_tick, so two runs of the same build produce identical pixels. */
static void draw_card(void) {
    const uint16_t bg = vxpe2d_rgb565(8, 10, 18);
    const uint16_t cell = vxpe2d_rgb565(18, 24, 36);
    const uint16_t edge = vxpe2d_rgb565(64, 84, 104);
    const uint16_t acc = vxpe2d_rgb565(80, 220, 190);
    const uint16_t hot = vxpe2d_rgb565(255, 205, 80);
    const uint16_t mag = vxpe2d_rgb565(240, 90, 160);
    const uint16_t ink = vxpe2d_rgb565(235, 242, 250);
    VxpeSurface565 c, band;
    int16_t star[20];
    int i, x, y;
    VMUINT16* fb = framebuffer();

    if (!fb) return;
    vxpe2d_surface_fill_rect(&g_surface, 0, 0, SW, SH, bg);

    /* Row 0: pixel/span/line, rect outline + alpha fill, filled rect. */
    c = card_cell(0, 0, cell, edge);
    x = CARD_X0; y = CARD_Y0;
    vxpe2d_surface_line(&c, x + 6, y + 8, x + 61, y + 47, acc);
    vxpe2d_surface_line(&c, x + 61, y + 8, x + 6, y + 47, acc);
    vxpe2d_surface_hline(&c, x + 6, y + 27, 56, hot);
    vxpe2d_surface_vline(&c, x + 34, y + 6, 44, hot);
    vxpe2d_surface_pixel(&c, x + 2, y + 2, ink);

    c = card_cell(1, 0, cell, edge);
    x = CARD_X0 + CARD_GX; y = CARD_Y0;
    vxpe2d_surface_rect(&c, x + 8, y + 8, 52, 40, acc);
    vxpe2d_surface_set_alpha(&c, 170);
    vxpe2d_surface_set_blend(&c, VXPE_BLEND_ALPHA);
    vxpe2d_surface_fill_rect(&c, x + 13, y + 13, 42, 30, mag);
    vxpe2d_surface_set_alpha(&c, 255);
    vxpe2d_surface_set_blend(&c, VXPE_BLEND_COPY);

    c = card_cell(2, 0, cell, edge);
    x = CARD_X0 + 2 * CARD_GX; y = CARD_Y0;
    vxpe2d_surface_fill_rect(&c, x + 8, y + 8, 52, 40, mag);
    vxpe2d_surface_rect(&c, x + 8, y + 8, 52, 40, ink);

    /* Row 1: rounded outlines/fills, circle rings. */
    c = card_cell(0, 1, cell, edge);
    x = CARD_X0; y = CARD_Y0 + CARD_GY;
    vxpe2d_surface_round_rect(&c, x + 6, y + 8, 56, 40, 8, acc);
    vxpe2d_surface_round_rect(&c, x + 12, y + 14, 44, 28, 5, edge);

    c = card_cell(1, 1, cell, edge);
    x = CARD_X0 + CARD_GX; y = CARD_Y0 + CARD_GY;
    vxpe2d_surface_fill_round_rect(&c, x + 6, y + 8, 56, 40, 10, acc);
    vxpe2d_surface_set_alpha(&c, 120);
    vxpe2d_surface_set_blend(&c, VXPE_BLEND_ALPHA);
    vxpe2d_surface_fill_round_rect(&c, x + 14, y + 16, 40, 24, 7, hot);
    vxpe2d_surface_set_alpha(&c, 255);
    vxpe2d_surface_set_blend(&c, VXPE_BLEND_COPY);

    c = card_cell(2, 1, cell, edge);
    x = CARD_X0 + 2 * CARD_GX; y = CARD_Y0 + CARD_GY;
    vxpe2d_surface_circle(&c, x + 34, y + 28, 21, hot);
    vxpe2d_surface_circle(&c, x + 34, y + 28, 13, acc);
    vxpe2d_surface_circle(&c, x + 34, y + 28, 5, ink);

    /* Row 2: filled circle + ring, ellipses, triangles. */
    c = card_cell(0, 2, cell, edge);
    x = CARD_X0; y = CARD_Y0 + 2 * CARD_GY;
    vxpe2d_surface_fill_circle(&c, x + 34, y + 28, 15, acc);
    vxpe2d_surface_circle(&c, x + 34, y + 28, 23, hot);

    c = card_cell(1, 2, cell, edge);
    x = CARD_X0 + CARD_GX; y = CARD_Y0 + 2 * CARD_GY;
    vxpe2d_surface_ellipse(&c, x + 34, y + 28, 25, 13, hot);
    vxpe2d_surface_set_alpha(&c, 160);
    vxpe2d_surface_set_blend(&c, VXPE_BLEND_ALPHA);
    vxpe2d_surface_fill_ellipse(&c, x + 34, y + 28, 18, 8, acc);
    vxpe2d_surface_set_alpha(&c, 255);
    vxpe2d_surface_set_blend(&c, VXPE_BLEND_COPY);

    c = card_cell(2, 2, cell, edge);
    x = CARD_X0 + 2 * CARD_GX; y = CARD_Y0 + 2 * CARD_GY;
    vxpe2d_surface_triangle(&c, x + 34, y + 6, x + 62, y + 48, x + 6, y + 48, hot);
    vxpe2d_surface_fill_triangle(&c, x + 34, y + 20, x + 52, y + 44, x + 16, y + 44, acc);

    /* Row 3: concave polygon star, alpha + ADD blends. */
    c = card_cell(0, 3, cell, edge);
    x = CARD_X0; y = CARD_Y0 + 3 * CARD_GY;
    build_star(x + 34, y + 28, 24, 10, 0, star);
    vxpe2d_surface_polygon(&c, star, 10, hot);
    vxpe2d_surface_circle(&c, x + 34, y + 28, 3, ink);

    c = card_cell(1, 3, cell, edge);
    x = CARD_X0 + CARD_GX; y = CARD_Y0 + 3 * CARD_GY;
    build_star(x + 34, y + 28, 22, 9, 0, star);
    vxpe2d_surface_set_alpha(&c, 190);
    vxpe2d_surface_set_blend(&c, VXPE_BLEND_ALPHA);
    vxpe2d_surface_fill_polygon(&c, star, 10, acc);
    vxpe2d_surface_set_alpha(&c, 255);
    vxpe2d_surface_set_blend(&c, VXPE_BLEND_COPY);
    vxpe2d_surface_polygon(&c, star, 10, hot);

    c = card_cell(2, 3, cell, edge);
    x = CARD_X0 + 2 * CARD_GX; y = CARD_Y0 + 3 * CARD_GY;
    vxpe2d_surface_set_alpha(&c, 90);
    vxpe2d_surface_set_blend(&c, VXPE_BLEND_ADD);
    vxpe2d_surface_fill_rect(&c, x + 5, y + 8, 58, 18, hot);
    vxpe2d_surface_set_alpha(&c, 160);
    vxpe2d_surface_set_blend(&c, VXPE_BLEND_ALPHA);
    vxpe2d_surface_fill_circle(&c, x + 34, y + 36, 13, mag);
    vxpe2d_surface_set_alpha(&c, 255);
    vxpe2d_surface_set_blend(&c, VXPE_BLEND_COPY);

    /* Deterministic clip probe: the hatch is scissored to the band with CLIP
     * ON and spills over the frame when CLIP is OFF. */
    band = g_surface;
    if (g_clip_on)
        vxpe2d_surface_set_clip(&band, 4, CARD_BAND_Y, 232, 14);
    else
        vxpe2d_surface_reset_clip(&band);
    for (i = -44; i < 260; i += 16)
        vxpe2d_surface_line(&band, i, CARD_BAND_Y - 16, i + 45,
                            CARD_BAND_Y + 29, hot);
    if (g_clip_on)
        vxpe2d_surface_rect(&g_surface, 4, CARD_BAND_Y, 232, 14, edge);

    draw_text_center(fb, SW / 2, 5, "SURFACE2D CARD", VXPE_FONT_UI, 1, ink,
                     VXPE_FONT_SHADOW);
    draw_text_center(fb, SW / 2, 17, "STATIC PRIMITIVE FIXTURE", VXPE_FONT_UI, 1,
                     acc, 0);
    draw_text_center(fb, SW / 2, CARD_BAND_Y + 22, "7 / TAP = LAB", VXPE_FONT_UI,
                     1, ink, VXPE_FONT_SHADOW);
    draw_text_center(fb, SW / 2, 308, "CLIP ON", VXPE_FONT_UI, 1,
                     g_clip_on ? acc : mag, 0);
}

static void draw(void) {
    VMUINT16* fb = framebuffer();
    uint32_t t0;
    int sw, sh, radius;

    if (!fb || g_layer < 0) return;
    sw = vm_graphic_get_screen_width();
    sh = vm_graphic_get_screen_height();
    t0 = vm_get_tick_count();

    palette_apply(g_card ? 0 : g_palette);
    vxpe2d_surface_init(&g_surface, (uint16_t*)fb, sw, sh, 0);

    if (g_card) {
        draw_card();
        g_frame_ms = (int)(vm_get_tick_count() - t0);
        vm_graphic_flush_layer(&g_layer, 1);
        return;
    }

    /* Backdrop and a soft palette-coloured light behind the lab. */
    vxpe2d_gradient_vertical_dithered(fb, sw, sh, 0, 0, sw, sh,
                                      g_palette565[C_BG0],
                                      g_palette565[C_BG1]);
    vxpe2d_radial_light_fast(fb, sw, sh, g_center_x, g_center_y, 130,
                             g_palette565[C_ACCENT], 18);

    /* Floating lab card. */
    vxpe2d_surface_set_alpha(&g_surface, 236);
    vxpe2d_surface_set_blend(&g_surface, VXPE_BLEND_ALPHA);
    vxpe2d_surface_fill_round_rect(&g_surface, PANEL_X, PANEL_Y, PANEL_W,
                                   PANEL_H, 12, g_palette565[C_PANEL]);
    vxpe2d_surface_set_alpha(&g_surface, 255);
    vxpe2d_surface_set_blend(&g_surface, VXPE_BLEND_COPY);
    vxpe2d_surface_round_rect(&g_surface, PANEL_X, PANEL_Y, PANEL_W, PANEL_H,
                              12, g_palette565[C_DIM]);

    /* Viewport gradient. */
    vxpe2d_gradient_vertical(fb, sw, sh, VIEW_X, VIEW_Y, VIEW_W, VIEW_H,
                             g_palette565[C_INK], g_palette565[C_PANEL2]);

    /* Every layer inside the viewport shares one clip state. */
    g_view = g_surface;
    if (g_clip_on) {
        vxpe2d_surface_set_clip(&g_view, VIEW_X, VIEW_Y, VIEW_W, VIEW_H);
    } else {
        vxpe2d_surface_reset_clip(&g_view);
    }

    radius = view_radius();
    clamp_center();
    draw_view_content(&g_view, g_center_x, g_center_y, radius);

    /* Border and HUD chrome are drawn after the clipped content so the
     * difference between CLIP ON and CLIP OFF is obvious. */
    vxpe2d_surface_rect(&g_surface, VIEW_X - 1, VIEW_Y - 1, VIEW_W + 2,
                        VIEW_H + 2, g_palette565[C_ACCENT]);
    vxpe2d_surface_set_alpha(&g_surface, 220);
    vxpe2d_surface_set_blend(&g_surface, VXPE_BLEND_ALPHA);
    vxpe2d_surface_fill_round_rect(&g_surface, VIEW_X + 6, VIEW_Y + 6, 38,
                                   13, 6, g_palette565[C_ACCENT]);
    vxpe2d_surface_set_alpha(&g_surface, 255);
    vxpe2d_surface_set_blend(&g_surface, VXPE_BLEND_COPY);
    draw_text(fb, VIEW_X + 12, VIEW_Y + 9, "LIVE", VXPE_FONT_UI, 1,
              g_palette565[C_INK], 0);
    draw_text(fb, VIEW_X + VIEW_W - 54, VIEW_Y + 9, "POLY 10", VXPE_FONT_UI,
              1, g_palette565[C_HOT], VXPE_FONT_SHADOW);

    draw_header(fb);
    draw_bottom(fb);

    g_frame_ms = (int)(vm_get_tick_count() - t0);
    vm_graphic_flush_layer(&g_layer, 1);
}

static void tick(VMINT tid) {
    (void)tid;
    ++g_tick;
    draw();
}

static void start(void) {
    if (g_layer < 0) {
        g_layer = vm_graphic_create_layer(0, 0, SW, SH, -1);
    }
    palette_apply(g_palette);
    reset_view();
    g_tick = 0;
    if (g_timer < 0) g_timer = vm_create_timer(33, tick);
    draw();
}

static void stop(void) {
    if (g_timer >= 0) {
        vm_delete_timer(g_timer);
        g_timer = -1;
    }
    if (g_layer >= 0) {
        vm_graphic_delete_layer(g_layer);
        g_layer = -1;
    }
}

void handle_sysevt(VMINT message, VMINT param) {
    (void)param;
    switch (message) {
    case VM_MSG_CREATE:
    case VM_MSG_ACTIVE:
        start();
        break;
    case VM_MSG_PAINT:
        draw();
        break;
    case VM_MSG_INACTIVE:
    case VM_MSG_QUIT:
        stop();
        if (message == VM_MSG_QUIT) vm_exit_app();
        break;
    }
}

void handle_keyevt(VMINT event, VMINT keycode) {
    if (event != VM_KEY_EVENT_DOWN) return;

    switch (keycode) {
    case VM_KEY_LEFT:
    case VM_KEY_NUM4:
        if (g_speed > 1) --g_speed;
        break;
    case VM_KEY_RIGHT:
    case VM_KEY_NUM6:
        if (g_speed < 4) ++g_speed;
        break;
    case VM_KEY_UP:
    case VM_KEY_NUM2:
        if (g_zoom < 2) ++g_zoom;
        clamp_center();
        break;
    case VM_KEY_DOWN:
    case VM_KEY_NUM8:
        if (g_zoom > 0) --g_zoom;
        clamp_center();
        break;
    case VM_KEY_OK:
    case VM_KEY_NUM5:
        g_clip_on = !g_clip_on;
        break;
    case VM_KEY_NUM0:
        g_palette = (g_palette + 1) & 3;
        break;
    case VM_KEY_NUM7:
        g_card = !g_card;
        break;
    case VM_KEY_CLEAR:
        reset_view();
        break;
    case VM_KEY_RIGHT_SOFTKEY:
    case VM_KEY_BACK:
        vm_exit_app();
        return;
    default:
        break;
    }
    draw();
}

void handle_penevt(VMINT event, VMINT x, VMINT y) {
    if (event != VM_PEN_EVENT_TAP && event != VM_PEN_EVENT_MOVE) return;

    if (g_card) {
        if (event == VM_PEN_EVENT_TAP) g_card = 0;
        draw();
        return;
    }

    if (y >= BOTTOM_Y) {
        if (event == VM_PEN_EVENT_TAP) g_clip_on = !g_clip_on;
    } else {
        g_center_x = x;
        g_center_y = y;
        clamp_center();
    }
    draw();
}

void vm_main(void) {
    vm_reg_sysevt_callback(handle_sysevt);
    vm_reg_keyboard_callback(handle_keyevt);
    vm_reg_pen_callback(handle_penevt);
}
