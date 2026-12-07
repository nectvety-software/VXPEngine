/* Soft3DShowcase - 240x320 MRE S30+ sample for the VxpSoft3D rasteriser.
 *
 * The scene renders at 120x160 and is upscaled 2x, because the soft rasteriser
 * costs per pixel and an S30+ handset has no FPU. The HUD stays at native
 * 240x320 so text is not doubled.
 *
 * 4/6 or LEFT/RIGHT  change stage      2/8  spin nudge
 * 2/8 or UP/DOWN     nudge rotation    OK/5   toggle auto-spin
 * *                  wireframe overlay #      depth buffer view
 * Right softkey      exit
 */
#include "vmsys.h"
#include "vmio.h"
#include "vmgraph.h"
#include "vmtimer.h"
#include "graphics/VxpRender2D.h"
#include "graphics/VxpPixelFont.h"
#include "showcase.h"
#include <string.h>

#define SW 240
#define SH 320
#define LOW_W 120
#define LOW_H 160

static VMINT g_layer = -1;
static VMINT g_timer = -1;

static uint16_t g_low[LOW_W * LOW_H];
static uint16_t g_depth[LOW_W * LOW_H];

static ShowState g_state;
static uint32_t g_tick = 0;
static uint32_t g_fps_mark = 0;
static int g_fps = 0;
static int g_frames = 0;

static VxpeFontStyle g_font_big;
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

static void bar(uint16_t* fb, int x, int y, int w, int h, uint16_t c) {
    vxpe2d_fill_rect(fb, SW, SH, x, y, w, h, c);
}

static void draw_hud(uint16_t* fb) {
    const uint16_t accent = vxpe2d_rgb565(96, 206, 236);
    char line[48];
    int p;

    /* Top plate. */
    bar(fb, 0, 0, SW, 44, vxpe2d_rgb565(10, 14, 26));
    bar(fb, 0, 44, SW, 2, accent);

    vxpe_font_draw(fb, SW, SH, 10, 8, show_stage_name(g_state.stage),
                   &g_font_big, (VxpeRectI){0, 0, SW, SH});
    vxpe_font_draw(fb, SW, SH, 10, 28, show_stage_caption(g_state.stage),
                   &g_font_small, (VxpeRectI){0, 0, SW, SH});

    /* Stage dots, right aligned in the top plate. */
    for (int i = 0; i < SHOW_STAGE_COUNT; ++i) {
        int on = (i == g_state.stage);
        bar(fb, SW - 14 - i * 14, 12, 8, 8,
            on ? accent : vxpe2d_rgb565(44, 54, 74));
    }

    /* Bottom plate. */
    bar(fb, 0, SH - 34, SW, 34, vxpe2d_rgb565(10, 14, 26));
    bar(fb, 0, SH - 34, SW, 2, vxpe2d_rgb565(38, 50, 72));

    p = 0;
    p = append_str(line, p, "fps ");
    p = append_int(line, p, g_fps);
    p = append_str(line, p, "  tri ");
    p = append_int(line, p, show_faces_submitted());
    vxpe_font_draw(fb, SW, SH, 8, SH - 28, line, &g_font_small,
                   (VxpeRectI){0, 0, SW, SH});

    p = 0;
    if (g_state.depth_view) p = append_str(line, p, "DEPTH ");
    if (g_state.wireframe) p = append_str(line, p, "WIRE ");
    if (!g_state.auto_spin) p = append_str(line, p, "HOLD ");
    p = append_str(line, p, "4/6 stage  * wire  # depth");
    vxpe_font_draw(fb, SW, SH, 8, SH - 16, line, &g_font_small,
                   (VxpeRectI){0, 0, SW, SH});
}

static VMUINT16* framebuffer(void) {
    return (VMUINT16*)vm_graphic_get_layer_buffer(g_layer);
}

static void draw(void) {
    VMUINT16* fb = framebuffer();
    if (!fb) return;
    show_draw(g_low, g_depth, LOW_W, LOW_H, &g_state);
    vxpe2d_upscale2x565((uint16_t*)fb, SW, SH, g_low, LOW_W, LOW_H);
    draw_hud((uint16_t*)fb);
    vm_graphic_flush_layer(&g_layer, 1);
}

static void tick(VMINT tid) {
    uint32_t now;
    (void)tid;
    g_tick++;
    g_frames++;
    if (g_state.auto_spin) g_state.spin++;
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
    show_init();
    show_reset_state(&g_state);

    vxpe_font_style_default(&g_font_big);
    g_font_big.scale = 2;
    g_font_big.color565 = vxpe2d_rgb565(236, 244, 252);
    g_font_big.effects = VXPE_FONT_SHADOW;
    g_font_big.shadow565 = vxpe2d_rgb565(6, 8, 16);

    vxpe_font_style_default(&g_font_small);
    g_font_small.scale = 1;
    g_font_small.color565 = vxpe2d_rgb565(150, 170, 196);
    g_font_small.effects = 0;

    g_fps_mark = (uint32_t)vm_get_tick_count();
    if (g_timer < 0) g_timer = vm_create_timer(50, tick);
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

static void next_stage(int delta) {
    int s = (int)g_state.stage + delta;
    while (s < 0) s += SHOW_STAGE_COUNT;
    g_state.stage = (uint8_t)(s % SHOW_STAGE_COUNT);
}

void handle_keyevt(VMINT event, VMINT keycode) {
    if (event == VM_KEY_EVENT_DOWN) {
        switch (keycode) {
        case VM_KEY_LEFT: case VM_KEY_NUM4: next_stage(-1); break;
        case VM_KEY_RIGHT: case VM_KEY_NUM6: next_stage(1); break;
        case VM_KEY_UP: case VM_KEY_NUM2: g_state.spin -= 8; break;
        case VM_KEY_DOWN: case VM_KEY_NUM8: g_state.spin += 8; break;
        case VM_KEY_OK: case VM_KEY_NUM5:
            g_state.auto_spin = !g_state.auto_spin;
            break;
        case VM_KEY_STAR: g_state.wireframe = !g_state.wireframe; break;
        case VM_KEY_POUND: g_state.depth_view = !g_state.depth_view; break;
        case VM_KEY_RIGHT_SOFTKEY: case VM_KEY_CLEAR: case VM_KEY_BACK:
            vm_exit_app();
            return;
        default: break;
        }
        draw();
    }
}

void handle_penevt(VMINT event, VMINT x, VMINT y) {
    (void)event; (void)x; (void)y;
}

void vm_main(void) {
    vm_reg_sysevt_callback(handle_sysevt);
    vm_reg_keyboard_callback(handle_keyevt);
    vm_reg_pen_callback(handle_penevt);
}
