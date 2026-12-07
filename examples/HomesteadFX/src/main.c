/* main.c - HomesteadFX: a 240x320 proof of the core's life-sim visual layer
 * (graphics/VxpHomestead2D.h). Three scenes that village/life-sim games keep
 * redrawing by hand, each drawn with the core's integer helpers:
 *
 *   pond    vxpe2d_water_band() undulates a two-sine surface with shallow/mid/
 *           deep depth bands and crest glints, the float rides the same wave
 *           (vxpe2d_water_float_y), vxpe2d_water_ring() opens ripple ellipses
 *           and vxpe2d_water_rod_line() sags the rod line until a bite
 *           straightens it.
 *
 *   beds    one VxpeGrowClock drives six cells. A single watering at 5 s
 *           multiplies only the remaining work by 5/4, so the mesh, countdown
 *           and harvest cue all read the same progress. vxpe2d_grow_stage()
 *           picks the shoot count, vxpe2d_grow_tint() gives each cell a
 *           deterministic colour, and vxpe2d_grow_wet_flash() fades a sheen for
 *           1.5 s after watering.
 *
 *   fire    vxpe2d_heat_flame() layers outer/mid/core hlines with time-driven
 *           sway, vxpe2d_heat_steam() lifts three fading wisps, and
 *           vxpe2d_heat_brown() plus vxpe2d_heat_progress_arc() make doneness
 *           visible on the food and around the pot.
 *
 * Modes:
 *   LIVE  time runs: waves, float, growth and doneness advance; the header
 *         prints tick/FPS, so live frames are semantic only.
 *   CARD  canonical frozen frame (time 1200 ms, growth 6000 ms, doneness 150)
 *         with no tick/FPS: a static fixture. Keys 1..3 replace one family
 *         with its flat identity (1 flat water, 2 flat bed, 3 no fire/steam/
 *         arc) and 0 clears them, so every family is visibly load-bearing.
 *
 * Keys: OK/left softkey flips modes; in both modes 1..3 toggle a family and 0
 * clears. CLEAR/BACK quits. Pen: a tap on the pond toggles the water family in
 * CARD (a tap anywhere else flips modes), which is the pen proof.
 */
#include "vmsys.h"
#include "vmio.h"
#include "vmgraph.h"
#include "vmtimer.h"
#include "graphics/VxpRender2D.h"
#include "graphics/VxpPixelFont.h"
#include "graphics/VxpHomestead2D.h"
#include <string.h>

#define SW 240
#define SH 320
#define DT_MS 50

#define RGB565(r, g, b) (VMUINT16)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))

/* --- pond ---------------------------------------------------------------- */
#define POND_X 8
#define POND_Y 54
#define POND_W 224
#define POND_H 64
#define POND_WL 44
#define POND_AMP 4
#define FLOAT_X 150
#define FLOAT_BASE_Y 70
#define ROD_TIP_X 10
#define ROD_TIP_Y 30

/* --- beds ---------------------------------------------------------------- */
#define BED_X 8
#define BED_Y 154
#define BED_CW 68
#define BED_CH 34
#define BED_COLS 3
#define BED_ROWS 2
#define BED_GAP 8
#define GROW_CYCLE_MS 20000u
#define GROW_WATER_MS 5000u

/* --- fire ---------------------------------------------------------------- */
#define POT_CX 120
#define POT_TOP 250
#define POT_BOT 298
#define PAN_X 172
#define PAN_Y 262
#define PAN_W 52
#define PAN_H 12
#define FIRE_CX 88
#define FIRE_BASE_Y 310
#define ARC_CX 206
#define ARC_CY 284
#define ARC_R 17

/* --- chrome --------------------------------------------------------------- */
#define HEAD_H 30
#define C_BG       RGB565(9, 11, 15)
#define C_PLATE    RGB565(18, 22, 28)
#define C_EDGE     RGB565(56, 64, 78)
#define C_INK      RGB565(232, 236, 242)
#define C_DIM      RGB565(132, 142, 160)
#define C_ACCENT   RGB565(248, 208, 96)
#define C_WARN     RGB565(240, 88, 84)
#define C_SOIL     RGB565(92, 58, 34)
#define C_SOIL2    RGB565(74, 46, 28)
#define C_LEAF     RGB565(64, 190, 78)
#define C_POT      RGB565(62, 66, 74)
#define C_POT_RIM  RGB565(122, 128, 140)
#define C_RAW      RGB565(244, 140, 156)
#define C_COOKED   RGB565(122, 62, 30)
#define C_FLAT     RGB565(52, 118, 168)

/* --- state ---------------------------------------------------------------- */
static VMINT g_layer = -1;
static VMINT g_timer = -1;
static int g_card;
static unsigned g_off;             /* bit0 water, bit1 growth, bit2 heat */
static unsigned g_check;
static int g_tick;
static int g_fps;
static int g_frames;
static uint32_t g_fps_mark;

static VxpeWaterStyle565 g_water;
static VxpeHeatStyle565 g_heat;
static VxpeFontStyle g_st_font, g_st_tag, g_st_read, g_st_warn;

/* --- selfcheck bits ------------------------------------------------------- */
#define CHK_WAVE  0x0001u
#define CHK_FLOAT 0x0002u
#define CHK_GROW  0x0004u
#define CHK_TINT  0x0008u
#define CHK_HEAT  0x0010u
#define CHK_TEXT  0x0020u

/* --- helpers -------------------------------------------------------------- */
static uint16_t* layer_fb(void)
{
    return (uint16_t*)vm_graphic_get_layer_buffer(g_layer);
}

static VxpeRectI screen_clip(void)
{
    VxpeRectI r;
    r.x = 0; r.y = 0; r.w = (int16_t)SW; r.h = (int16_t)SH;
    return r;
}

static void fill(uint16_t* fb, int x, int y, int w, int h, uint16_t c)
{
    vxpe2d_fill_rect(fb, SW, SH, x, y, w, h, c);
}

static void txt(uint16_t* fb, int x, int y, const char* s, const VxpeFontStyle* st)
{
    vxpe_font_draw(fb, SW, SH, x, y, s, st, screen_clip());
}

static void s_putc(char* s, int cap, int* n, char c)
{
    if (*n < cap - 1) { s[*n] = c; s[*n + 1] = 0; ++*n; }
}

static void s_cat(char* s, int cap, int* n, const char* t)
{
    while (*t) s_putc(s, cap, n, *t++);
}

static void s_num(char* s, int cap, int* n, int v)
{
    char tmp[8];
    int k = 0;
    if (v < 0) { s_putc(s, cap, n, '-'); v = -v; }
    if (v == 0) tmp[k++] = '0';
    while (v > 0) { tmp[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0) s_putc(s, cap, n, tmp[--k]);
}

static void s_hex(char* s, int cap, int* n, unsigned v)
{
    static const char* H = "0123456789ABCDEF";
    int k;
    for (k = 3; k >= 0; --k) s_putc(s, cap, n, H[(v >> (k * 4)) & 15u]);
}

/* --- pond ----------------------------------------------------------------- */
static void pond_draw(uint16_t* fb, unsigned t)
{
    int fx, fy, sag, k;

    if (g_off & 1u) {
        fill(fb, POND_X, POND_Y, POND_W, POND_H, C_FLAT);
        return;
    }

    vxpe2d_water_band(fb, SW, SH, POND_X, POND_Y, POND_W, POND_H, t, &g_water);

    fx = FLOAT_X;
    fy = vxpe2d_water_float_y(FLOAT_BASE_Y, fx, t, POND_WL, POND_AMP);

    for (k = 0; k < 2; ++k) {
        const unsigned p = (t + (unsigned)k * 450u) % 900u;
        const int rx = 5 + (int)(p * 17u / 900u);
        const int ry = 3 + (int)(p * 8u / 900u);
        const int a = 150 - (int)(p * 150u / 900u);
        vxpe2d_water_ring(fb, SW, SH, fx, fy + 2, rx, ry, 1, 0xFFFFu,
                          (uint8_t)(a < 12 ? 12 : a));
    }

    /* A bite every six seconds straightens the line and dips the float. */
    sag = ((t / 1000u) % 6u == 4u) ? 0 : 10;
    if (!sag) fy += 1;
    vxpe2d_water_rod_line(fb, SW, SH, ROD_TIP_X, ROD_TIP_Y, fx, fy - 2, sag,
                          0xFFFFu, 200);

    fill(fb, fx - 3, fy - 5, 6, 7, 0xFFFFu);
    fill(fb, fx - 3, fy - 5, 6, 3, 0xF800u);
    fill(fb, fx - 1, fy - 7, 2, 2, 0xFFE0u);
}

/* --- beds ----------------------------------------------------------------- */
static uint8_t bed_progress(unsigned elapsed_ms)
{
    VxpeGrowClock c;
    c.elapsed_ms = elapsed_ms;
    c.cycle_ms = (uint16_t)GROW_CYCLE_MS;
    c.watered_at_ms = (uint16_t)GROW_WATER_MS;
    c.watered = elapsed_ms >= GROW_WATER_MS ? 1u : 0u;
    return vxpe2d_grow_progress(&c);
}

static void bed_cell(uint16_t* fb, int x, int y, uint8_t progress, uint8_t seed,
                     unsigned elapsed_ms)
{
    const int flat = (g_off & 2u) != 0u;
    const uint8_t stage = flat ? 1u : vxpe2d_grow_stage(progress, 4);
    const uint8_t shoots = (uint8_t)(stage + 1u);
    const uint16_t tint = flat ? 0xFFFFu : vxpe2d_grow_tint(progress, seed);
    int s;

    fill(fb, x, y, BED_CW, BED_CH, (seed & 1u) ? C_SOIL : C_SOIL2);
    fill(fb, x, y + BED_CH - 4, BED_CW, 1, RGB565(48, 30, 18));

    for (s = 0; s < (int)shoots; ++s) {
        const int lx = x + 12 + s * 14;
        const int ly = y + 22 - s * 5;
        const uint16_t leaf = flat ? C_LEAF : vxpe2d_tint565(C_LEAF, tint);
        fill(fb, lx + 2, ly + 4, 2, 7, RGB565(60, 96, 44));
        fill(fb, lx, ly, 6, 5, leaf);
        fill(fb, lx + 2, ly - 2, 2, 2, leaf);
    }

    if (!flat) {
        if (elapsed_ms >= GROW_WATER_MS && elapsed_ms - GROW_WATER_MS < 1500u) {
            vxpe2d_grow_wet_flash(fb, SW, SH, x, y, BED_CW, BED_CH,
                                  (uint16_t)(elapsed_ms - GROW_WATER_MS),
                                  0x07FFu);
        }
        vxpe2d_grow_ripe_pulse(fb, SW, SH, x + 1, y + 1, BED_CW - 2, BED_CH - 2,
                               progress, elapsed_ms, 0xFFE0u);
    }
}

static void beds_draw(uint16_t* fb, unsigned elapsed_ms)
{
    const uint8_t progress = bed_progress(elapsed_ms);
    int r, c;
    for (r = 0; r < BED_ROWS; ++r) {
        for (c = 0; c < BED_COLS; ++c) {
            const uint8_t seed = (uint8_t)(r * BED_COLS + c);
            bed_cell(fb, BED_X + c * (BED_CW + BED_GAP),
                     BED_Y + r * (BED_CH + 4), progress, seed, elapsed_ms);
        }
    }
}

/* --- fire ----------------------------------------------------------------- */
static void fire_draw(uint16_t* fb, unsigned t, uint8_t doneness)
{
    const int flat = (g_off & 4u) != 0u;
    const uint16_t food = flat ? C_RAW
                               : vxpe2d_heat_brown(C_RAW, C_COOKED, doneness);
    int i;

    fill(fb, PAN_X - 4, PAN_Y - 4, PAN_W + 8, PAN_H + 8, C_POT);
    fill(fb, PAN_X - 4, PAN_Y - 4, PAN_W + 8, 2, C_POT_RIM);
    fill(fb, PAN_X, PAN_Y, PAN_W, PAN_H, RGB565(28, 30, 36));
    for (i = 0; i < 3; ++i) {
        fill(fb, PAN_X + 4 + i * 16, PAN_Y + 3, 12, PAN_H - 6, food);
    }

    fill(fb, POT_CX - 40, POT_TOP, 80, POT_BOT - POT_TOP, C_POT);
    fill(fb, POT_CX - 44, POT_TOP, 88, 5, C_POT_RIM);
    fill(fb, POT_CX - 44, POT_BOT - 5, 88, 5, RGB565(44, 46, 52));

    if (!flat) {
        vxpe2d_heat_flame(fb, SW, SH, FIRE_CX, FIRE_BASE_Y, 26, 13, t, 230, &g_heat);
        vxpe2d_heat_steam(fb, SW, SH, POT_CX, POT_TOP - 2, 34, t, 150, 0xDFFFu);
        vxpe2d_heat_progress_arc(fb, SW, SH, ARC_CX, ARC_CY, ARC_R, 3,
                                 doneness, 0xFFE0u);
    }
}

/* --- HUD ------------------------------------------------------------------ */
static void header_draw(uint16_t* fb, unsigned elapsed_ms, uint8_t doneness)
{
    char line[48];
    int n = 0;

    fill(fb, 0, 0, SW, HEAD_H, C_PLATE);
    fill(fb, 0, HEAD_H - 1, SW, 1, C_EDGE);
    txt(fb, 6, 2, "HOMESTEAD FX", &g_st_font);
    txt(fb, 178, 4, "3 SKILLS", &g_st_tag);

    line[0] = 0;
    if (g_card) {
        const char* tag = "123";
        int i;
        s_cat(line, (int)sizeof line, &n, "CARD off ");
        for (i = 0; i < 3; ++i)
            s_putc(line, (int)sizeof line, &n,
                   (g_off & (1u << i)) ? tag[i] : '.');
        s_cat(line, (int)sizeof line, &n, " keys 1-3 0 clear");
    } else {
        s_cat(line, (int)sizeof line, &n, "LIVE t ");
        s_num(line, (int)sizeof line, &n, (int)(elapsed_ms / 50u));
        s_cat(line, (int)sizeof line, &n, " g ");
        s_num(line, (int)sizeof line, &n, (int)bed_progress(elapsed_ms));
        s_cat(line, (int)sizeof line, &n, " d ");
        s_num(line, (int)sizeof line, &n, (int)doneness);
        s_cat(line, (int)sizeof line, &n, " f ");
        s_num(line, (int)sizeof line, &n, g_fps);
    }
    txt(fb, 6, 15, line, g_check ? &g_st_warn : &g_st_read);
    if (g_check) {
        line[0] = 0; n = 0;
        s_cat(line, (int)sizeof line, &n, "CHK ");
        s_hex(line, (int)sizeof line, &n, g_check);
        txt(fb, 176, 15, line, &g_st_warn);
    }
}

static void draw(void)
{
    uint16_t* fb = layer_fb();
    unsigned t, elapsed;
    uint8_t doneness;

    if (fb == NULL || g_layer < 0) return;
    fill(fb, 0, 0, SW, SH, C_BG);

    if (g_card) {
        t = 1200u;
        elapsed = 6000u;
        doneness = 150u;
    } else {
        t = (unsigned)g_tick * DT_MS;
        elapsed = t;
        doneness = (uint8_t)((t / 25u) & 255u);
    }

    pond_draw(fb, t);
    beds_draw(fb, elapsed);
    fire_draw(fb, t, doneness);
    header_draw(fb, elapsed, doneness);
    vm_graphic_flush_layer(&g_layer, 1);
}

/* --- on-device selfcheck -------------------------------------------------- */
static void fx_selfcheck(void)
{
    VxpeGrowClock c;
    int x;
    g_check = 0;

    for (x = 0; x < 240; x += 7) {
        const int y = vxpe2d_water_wave_y(x, 900u, POND_WL, POND_AMP);
        if (y < -POND_AMP || y > POND_AMP) { g_check |= CHK_WAVE; break; }
    }
    if (vxpe2d_water_float_y(10, 33, 700u, POND_WL, POND_AMP) !=
        10 + vxpe2d_water_wave_y(33, 700u, POND_WL, POND_AMP)) {
        g_check |= CHK_FLOAT;
    }

    c.elapsed_ms = 47000u;
    c.cycle_ms = 55000u;
    c.watered_at_ms = 15000u;
    c.watered = 1u;
    if (vxpe2d_grow_progress(&c) != 255) g_check |= CHK_GROW;
    c.elapsed_ms = 46999u;
    if (vxpe2d_grow_progress(&c) >= 255) g_check |= CHK_GROW;
    if (vxpe2d_grow_stage(192, 4) != 3) g_check |= CHK_GROW;

    if (vxpe2d_grow_tint(0, 0) == vxpe2d_grow_tint(255, 0)) g_check |= CHK_TINT;
    if (vxpe2d_grow_tint(120, 1) == vxpe2d_grow_tint(120, 2)) g_check |= CHK_TINT;

    if (vxpe2d_heat_brown(0xFFFFu, 0xF800u, 0) != 0xFFFFu) g_check |= CHK_HEAT;
    if (vxpe2d_heat_brown(0xFFFFu, 0xF800u, 255) != 0xF800u) g_check |= CHK_HEAT;

    if (vxpe_font_measure("LIVE t 9999 g 255 d 255 f 99", &g_st_read) > SW - 12 ||
        vxpe_font_measure("CARD off 123 keys 1-3 0 clear", &g_st_read) > SW - 12) {
        g_check |= CHK_TEXT;
    }
}

/* --- timing --------------------------------------------------------------- */
static void tick(VMINT tid)
{
    uint32_t now;
    (void)tid;
    ++g_tick;
    ++g_frames;
    now = (uint32_t)vm_get_tick_count();
    if (now - g_fps_mark >= 1000u) {
        const uint32_t span = now - g_fps_mark;
        g_fps = (int)((uint32_t)g_frames * 1000u / span);
        if (g_fps > 99) g_fps = 99;
        g_frames = 0;
        g_fps_mark = now;
    }
    draw();
}

/* --- input ---------------------------------------------------------------- */
void handle_keyevt(VMINT event, VMINT keycode)
{
    if (event != VM_KEY_EVENT_DOWN) return;
    if (keycode == VM_KEY_CLEAR || keycode == VM_KEY_BACK) {
        vm_exit_app();
        return;
    }
    if (keycode == VM_KEY_OK || keycode == VM_KEY_LEFT_SOFTKEY) {
        g_card = g_card ? 0 : 1;
        return;
    }
    if (keycode == VM_KEY_NUM0) { g_off = 0; return; }
    if (keycode >= VM_KEY_NUM1 && keycode <= VM_KEY_NUM3) {
        g_off ^= 1u << (keycode - VM_KEY_NUM1);
        return;
    }
}

void handle_penevt(VMINT event, VMINT x, VMINT y)
{
    if (event != VM_PEN_EVENT_TAP) return;
    if ((int)x >= POND_X && (int)x < POND_X + POND_W &&
        (int)y >= POND_Y - POND_AMP && (int)y < POND_Y + POND_H) {
        if (g_card) g_off ^= 1u;
        return;
    }
    g_card = g_card ? 0 : 1;
}

/* --- lifecycle ------------------------------------------------------------ */
static void fonts_init(void)
{
    vxpe_font_style_default(&g_st_font);
    g_st_font.font_id = VXPE_FONT_DISPLAY;
    g_st_font.color565 = C_INK;
    g_st_font.shadow565 = RGB565(0, 0, 0);

    vxpe_font_style_default(&g_st_tag);
    g_st_tag.color565 = C_ACCENT;
    g_st_tag.shadow565 = RGB565(0, 0, 0);

    vxpe_font_style_default(&g_st_read);
    g_st_read.color565 = C_DIM;
    g_st_read.shadow565 = RGB565(0, 0, 0);

    vxpe_font_style_default(&g_st_warn);
    g_st_warn.color565 = C_WARN;
    g_st_warn.shadow565 = RGB565(0, 0, 0);
}

static void styles_init(void)
{
    g_water.shallow_color = RGB565(104, 188, 236);
    g_water.mid_color = RGB565(44, 116, 196);
    g_water.deep_color = RGB565(16, 48, 112);
    g_water.glint_color = 0xFFFFu;
    g_water.wavelength_px = POND_WL;
    g_water.amplitude_px = POND_AMP;
    g_water.depth_px = 54;
    g_water.glint_alpha = 170;

    g_heat.outer_color = 0xF800u;
    g_heat.mid_color = 0xFD20u;
    g_heat.core_color = 0xFFE0u;
}

static void start(void)
{
    if (g_layer < 0) {
        g_layer = vm_graphic_create_layer(0, 0,
            vm_graphic_get_screen_width(), vm_graphic_get_screen_height(), -1);
    }
    fonts_init();
    styles_init();
    fx_selfcheck();
    if (g_timer < 0) g_timer = vm_create_timer(DT_MS, tick);
    draw();
}

static void stop(void)
{
    if (g_timer >= 0) { vm_delete_timer(g_timer); g_timer = -1; }
    if (g_layer >= 0) { vm_graphic_delete_layer(g_layer); g_layer = -1; }
}

void handle_sysevt(VMINT message, VMINT param)
{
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

void vm_main(void)
{
    vm_reg_sysevt_callback(handle_sysevt);
    vm_reg_keyboard_callback(handle_keyevt);
    vm_reg_pen_callback(handle_penevt);
}
