/* main.c - PrismSpire3D, an MRE VXP sample for the VxpSoft3D rasteriser.
 *
 * The app shell only: it owns the layer, the frame timer, the 2x upscale and
 * the HUD. The world itself lives in scene3d.c, which has no MRE dependency
 * and can therefore also be rendered on a PC for verification.
 *
 * Why half resolution
 * -------------------
 * The soft rasteriser costs per pixel and an S30+ handset has no FPU. The
 * scene renders at 120x160 (76,800 bytes for colour + depth) and is upscaled
 * 2x, which is the documented budget for this class of device. The HUD is
 * drawn after the upscale, at the native 240x320, so text stays crisp.
 *
 * Controls
 *   RIGHT / 6   speed up           LEFT / 4   slow down
 *   OK / 5      pause the animation
 *   Right softkey / CLEAR / BACK   exit
 */
#include "vmsys.h"
#include "vmio.h"
#include "vmgraph.h"
#include "vmtimer.h"
#include "graphics/VxpRender2D.h"
#include "graphics/VxpPixelFont.h"
#include "scene3d.h"

#define SW 240
#define SH 320
#define LOW_W 120
#define LOW_H 160

#define RGB565(r, g, b) \
    ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

static VMINT g_layer = -1;
static VMINT g_timer = -1;

/* Static: the frame loop must not allocate on a handset this small. */
static uint16_t g_low[LOW_W * LOW_H];
static uint16_t g_depth[LOW_W * LOW_H];

static uint32_t g_time = 0;        /* animation clock handed to the scene */
static uint32_t g_speed = 1;       /* clock ticks advanced per frame */
static int g_paused = 0;

static uint32_t g_fps_mark = 0;
static int g_fps = 0;
static int g_frames = 0;

static VxpeFontStyle g_font_title;
static VxpeFontStyle g_font_small;

static int append_str(char* d, int p, const char* s) {
    while (*s) d[p++] = *s++;
    d[p] = 0;
    return p;
}

static int append_int(char* d, int p, int v) {
    char tmp[12];
    int n = 0;
    if (v < 0) { d[p++] = '-'; v = -v; }
    if (v == 0) tmp[n++] = '0';
    while (v > 0) { tmp[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0) d[p++] = tmp[--n];
    d[p] = 0;
    return p;
}

static void plate(uint16_t* fb, int x, int y, int w, int h, uint16_t c) {
    vxpe2d_fill_rect(fb, SW, SH, x, y, w, h, c);
}

static void draw_hud(uint16_t* fb) {
    const uint16_t accent = RGB565(96, 206, 236);
    VxpeRectI clip;
    char line[56];
    int p;

    clip.x = 0; clip.y = 0; clip.w = SW; clip.h = SH;

    plate(fb, 0, 0, SW, 42, RGB565(10, 14, 26));
    plate(fb, 0, 42, SW, 2, accent);
    vxpe_font_draw(fb, SW, SH, 10, 7, "PRISM SPIRE 3D", &g_font_title, clip);
    vxpe_font_draw(fb, SW, SH, 10, 26, scene_caption(), &g_font_small, clip);

    plate(fb, 0, SH - 32, SW, 32, RGB565(10, 14, 26));
    plate(fb, 0, SH - 32, SW, 2, RGB565(38, 50, 72));

    p = 0;
    p = append_str(line, p, "fps ");
    p = append_int(line, p, g_fps);
    p = append_str(line, p, "   tri ");
    p = append_int(line, p, scene_faces());
    vxpe_font_draw(fb, SW, SH, 8, SH - 27, line, &g_font_small, clip);

    p = 0;
    if (g_paused) p = append_str(line, p, "PAUSED  ");
    p = append_str(line, p, "4/6 speed  OK pause");
    vxpe_font_draw(fb, SW, SH, 8, SH - 14, line, &g_font_small, clip);
}

static void draw(void) {
    VMUINT16* fb = (VMUINT16*)vm_graphic_get_layer_buffer(g_layer);
    if (!fb) return;
    scene_draw(g_low, g_depth, LOW_W, LOW_H, g_time);
    vxpe2d_upscale2x565((uint16_t*)fb, SW, SH, g_low, LOW_W, LOW_H);
    draw_hud((uint16_t*)fb);
    vm_graphic_flush_layer(&g_layer, 1);
}

static void tick(VMINT tid) {
    uint32_t now;
    (void)tid;
    g_frames++;
    if (!g_paused) g_time += g_speed;
    now = (uint32_t)vm_get_tick_count();
    if (now - g_fps_mark >= 1000) {
        uint32_t span = now - g_fps_mark;
        g_fps = (int)((uint32_t)g_frames * 1000u / (span ? span : 1));
        if (g_fps > 99) g_fps = 99;
        g_frames = 0;
        g_fps_mark = now;
    }
    draw();
}

static void start(void) {
    if (g_layer < 0) g_layer = vm_graphic_create_layer(0, 0, SW, SH, -1);
    scene_init();

    vxpe_font_style_default(&g_font_title);
    g_font_title.scale = 2;
    g_font_title.color565 = RGB565(236, 244, 252);
    g_font_title.effects = VXPE_FONT_SHADOW;
    g_font_title.shadow565 = RGB565(6, 8, 16);

    vxpe_font_style_default(&g_font_small);
    g_font_small.scale = 1;
    g_font_small.color565 = RGB565(150, 170, 196);
    g_font_small.effects = 0;

    g_fps_mark = (uint32_t)vm_get_tick_count();
    if (g_timer < 0) g_timer = vm_create_timer(33, tick);
    draw();
}

static void stop(void) {
    if (g_timer >= 0) { vm_delete_timer(g_timer); g_timer = -1; }
    if (g_layer >= 0) { vm_graphic_delete_layer(g_layer); g_layer = -1; }
}

void handle_sysevt(VMINT message, VMINT param) {
    (void)param;
    switch (message) {
    case VM_MSG_CREATE:
    case VM_MSG_ACTIVE: start(); break;
    case VM_MSG_PAINT: draw(); break;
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
    case VM_KEY_RIGHT: case VM_KEY_NUM6:
        if (g_speed < 4) g_speed++;
        break;
    case VM_KEY_LEFT: case VM_KEY_NUM4:
        if (g_speed > 0) g_speed--;
        break;
    case VM_KEY_OK: case VM_KEY_NUM5:
        g_paused = !g_paused;
        break;
    case VM_KEY_RIGHT_SOFTKEY: case VM_KEY_CLEAR: case VM_KEY_BACK:
        vm_exit_app();
        return;
    default:
        break;
    }
    draw();
}

void handle_penevt(VMINT event, VMINT x, VMINT y) {
    (void)event; (void)x; (void)y;
}

void vm_main(void) {
    vm_reg_sysevt_callback(handle_sysevt);
    vm_reg_keyboard_callback(handle_keyevt);
    vm_reg_pen_callback(handle_penevt);
}
