/* main.c - Hello VXP Studio: ứng dụng MRE hello world cho Nokia Series 30+.
 *
 * Chỉ dùng API MRE công khai (vm_graphic_*, vm_*timer, vm_reg_*_callback) để mã nguồn
 * đọc được như tài liệu: một layer RGB565, một timer 30 FPS, khung vẽ lại mỗi tick.
 */
#include "vmsys.h"
#include "vmio.h"
#include "vmgraph.h"
#include "vmtimer.h"

static VMINT g_layer = -1;
static VMINT g_timer = -1;
static VMINT g_tick = 0;

#define RGB565(r, g, b) (VMUINT16)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))

#define COL_SKY_TOP    RGB565(10, 18, 32)
#define COL_SKY_BOTTOM RGB565(30, 56, 72)
#define COL_PANEL      RGB565(8, 12, 20)
#define COL_EDGE       RGB565(120, 160, 220)
#define COL_TITLE      RGB565(255, 214, 102)
#define COL_SUBTITLE   RGB565(122, 198, 255)
#define COL_HUD        RGB565(150, 168, 200)
#define COL_BAR        RGB565(255, 200, 60)

/* VMWCHAR là UTF-16 còn chuỗi trong mã nguồn là ASCII, nên đổi tại chỗ mỗi lần vẽ. */
static VMWCHAR g_ucs2[48];

static VMWCHAR* ucs2(const char* text) {
    int i;
    for (i = 0; text[i] != 0 && i < 46; i++) g_ucs2[i] = (VMWCHAR)text[i];
    g_ucs2[i] = 0;
    return g_ucs2;
}

static int text(VMUINT16* fb, int x, int y, const char* value, VMUINT16 color) {
    int length = 0;
    while (value[length] != 0) length++;
    vm_graphic_textout((VMUINT8*)fb, x, y, ucs2(value), length, color);
    return length;
}

static void fill_rect(VMUINT16* fb, int sw, int sh, int x, int y, int w, int h, VMUINT16 color) {
    int px, py;
    for (py = y; py < y + h; py++) {
        if (py < 0 || py >= sh) continue;
        for (px = x; px < x + w; px++) {
            if (px < 0 || px >= sw) continue;
            fb[py * sw + px] = color;
        }
    }
}

static void stroke_rect(VMUINT16* fb, int sw, int sh, int x, int y, int w, int h, VMUINT16 color) {
    fill_rect(fb, sw, sh, x, y, w, 1, color);
    fill_rect(fb, sw, sh, x, y + h - 1, w, 1, color);
    fill_rect(fb, sw, sh, x, y, 1, h, color);
    fill_rect(fb, sw, sh, x + w - 1, y, 1, h, color);
}

static void sky(VMUINT16* fb, int sw, int sh) {
    int y, x;
    int last = sh > 1 ? sh - 1 : 1;
    for (y = 0; y < sh; y++) {
        VMUINT16 c = RGB565(
            10 + (30 - 10) * y / last,
            18 + (56 - 18) * y / last,
            32 + (72 - 32) * y / last);
        for (x = 0; x < sw; x++) fb[y * sw + x] = c;
    }
}

/* libc sprintf bị --gc-sections cắt mất trong bản dựng MRE, nên tự đổi số ra chữ. */
static void draw_counter(VMUINT16* fb, int x, int y) {
    char line[16];
    int value = g_tick % 1000;
    int n = 0;
    line[n++] = 't'; line[n++] = 'i'; line[n++] = 'c'; line[n++] = 'k';
    line[n++] = ' '; line[n++] = '='; line[n++] = ' ';
    line[n++] = (char)('0' + value / 100);
    line[n++] = (char)('0' + (value / 10) % 10);
    line[n++] = (char)('0' + value % 10);
    line[n] = 0;
    text(fb, x, y, line, COL_HUD);
}

static void draw(void) {
    VMUINT16* fb = (VMUINT16*)vm_graphic_get_layer_buffer(g_layer);
    int sw = vm_graphic_get_screen_width();
    int sh = vm_graphic_get_screen_height();
    int bar_x;
    if (!fb || sw <= 0 || sh <= 0) return;

    sky(fb, sw, sh);

    fill_rect(fb, sw, sh, 14, 56, sw - 28, 96, COL_PANEL);
    stroke_rect(fb, sw, sh, 14, 56, sw - 28, 96, COL_EDGE);

    vm_graphic_set_font(VM_LARGE_FONT);
    text(fb, 24, 70, "Hello VXP Studio", COL_TITLE);
    text(fb, 24, 96, "MRE ARM guest", COL_SUBTITLE);
    draw_counter(fb, 24, 124);

    bar_x = ((g_tick * 3) % (sw + 48)) - 24;
    fill_rect(fb, sw, sh, bar_x, 172, 24, 12, COL_BAR);
    stroke_rect(fb, sw, sh, 14, 170, sw - 28, 16, COL_EDGE);

    text(fb, 14, sh - 34, "CLEAR: exit", COL_HUD);

    vm_graphic_flush_layer(&g_layer, 1);
}

static void tick(VMINT timer_id) {
    (void)timer_id;
    g_tick++;
    draw();
}

static void start(void) {
    if (g_layer < 0) {
        g_layer = vm_graphic_create_layer(0, 0,
            vm_graphic_get_screen_width(), vm_graphic_get_screen_height(), -1);
    }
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
    if (event == VM_KEY_EVENT_DOWN &&
        (keycode == VM_KEY_RIGHT_SOFTKEY || keycode == VM_KEY_CLEAR || keycode == VM_KEY_BACK)) {
        vm_exit_app();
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
