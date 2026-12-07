/* main.c - ứng dụng MRE VXP do VXPEngine sinh ra.
 *
 * Chế độ thiết kế: nếu màn Camera 2D có component (VXP_DESIGN_ACTIVE_COUNT > 0),
 * game nạp sprite .raw do IDE xuất từ màn thiết kế và vẽ đúng vị trí/kích thước
 * đã thiết kế — đồ họa build = Camera 2D = giả lập.
 * Nếu màn thiết kế trống, game chạy nội dung mặc định bên dưới ("chạy theo code").
 */
#include "vmsys.h"
#include "vmio.h"
#include "vmgraph.h"
#include "vmtimer.h"
#include "vmres.h"
#include "vmmm.h"
#include "graphics/VxpRender2D.h"
#include "platforms/VxpPower.h"
#include "vxp_public_cache.h"
#include <string.h>

#if defined(__has_include)
#  if __has_include("vxp_power_config.h")
#    include "vxp_power_config.h"
#  endif
#endif
#ifndef VXP_POWER_KEEP_ON_DEFAULT
#  define VXP_POWER_KEEP_ON_DEFAULT 1
#endif
#ifndef VXP_POWER_IDLE_LIMIT_MS
#  define VXP_POWER_IDLE_LIMIT_MS 0u
#endif

#if defined(__has_include)
#  if __has_include("scene_bindings.h")
#    include "scene_bindings.h"
#  endif
#endif
#ifndef VXP_DESIGN_ACTIVE_COUNT
#  define VXP_DESIGN_ACTIVE_COUNT 0
#endif
#ifndef VXP_DESIGN_ACTIVE_HAS_DESIGN
#  define VXP_DESIGN_ACTIVE_HAS_DESIGN 0
#endif

static VMINT g_layer = -1;
static VMINT g_timer = -1;
static VMINT g_tick = 0;
static VMINT g_cache_checkpoint = 0;

/* Keep-screen setting and the small progress record. The blob is longer than the
 * old 4-byte tick, so an existing save simply fails the payload-size check in
 * vxpe_cache_load() and the project starts from its configured defaults. */
typedef struct {
    VMINT tick;
    VMINT keep_on;
} VxpSavedState;

static VMINT g_keep_on = VXP_POWER_KEEP_ON_DEFAULT;

static void save_state(void) {
    VxpSavedState saved;
    saved.tick = g_tick;
    saved.keep_on = g_keep_on;
    if (vxpe_cache_save(&saved, (uint32_t)sizeof(saved))) g_cache_checkpoint = g_tick;
}

/* Reported once per player decision; persisted immediately so an exit from the
 * handset's own menu keeps the choice. */
static void power_pref_changed(void* user, int keep_on) {
    (void)user;
    g_keep_on = keep_on ? 1 : 0;
    save_state();
}

#define RGB565(r, g, b) (VMUINT16)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))

static VMUINT16* layer_fb(void) {
    return (VMUINT16*)vm_graphic_get_layer_buffer(g_layer);
}

static void fb_fill(VMUINT16* fb, int sw, int sh, int x, int y, int w, int h, VMUINT16 c) {
    vxpe2d_fill_rect((uint16_t*)fb, sw, sh, x, y, w, h, (uint16_t)c);
}

static void fb_frame(VMUINT16* fb, int sw, int sh, int x, int y, int w, int h, VMUINT16 c) {
    fb_fill(fb, sw, sh, x, y, w, 1, c);
    fb_fill(fb, sw, sh, x, y + h - 1, w, 1, c);
    fb_fill(fb, sw, sh, x, y, 1, h, c);
    fb_fill(fb, sw, sh, x + w - 1, y, 1, h, c);
}

static void backdrop(VMUINT16* fb, int sw, int sh) {
    vxpe2d_gradient_vertical((uint16_t*)fb, sw, sh, 0, 0, sw, sh,
        RGB565(10, 18, 32), RGB565(30, 56, 72));
}

/* Status pip for the keep-screen setting: green while the platform is actually
 * holding the backlight, grey while it is released. Drawn in both the design
 * and the code path so the setting stays visible in every project. */
static void power_pip(VMUINT16* fb, int sw, int sh) {
    int x = sw - 16;
    fb_fill(fb, sw, sh, x, 6, 9, 9, RGB565(10, 12, 18));
    fb_fill(fb, sw, sh, x + 1, 7, 7, 7,
            vxpe_power_is_keeping_on() ? RGB565(80, 220, 120) : RGB565(90, 96, 110));
}

#if VXP_DESIGN_ACTIVE_HAS_DESIGN

static VMUINT8* g_comp_data[VXP_DESIGN_ACTIVE_COUNT];
static VMINT g_comp_size[VXP_DESIGN_ACTIVE_COUNT];

static void design_load(void) {
    int i;
    for (i = 0; i < VXP_DESIGN_ACTIVE_COUNT; i++) {
        VMINT size = 0;
        g_comp_data[i] = 0;
        g_comp_size[i] = 0;
        if (VXP_DESIGN_ACTIVE_COMPONENTS[i].res[0] != 0) {
            g_comp_data[i] = vm_load_resource((VMSTR)VXP_DESIGN_ACTIVE_COMPONENTS[i].res, &size);
            if (size <= 8) {
                if (g_comp_data[i]) vm_free(g_comp_data[i]);
                g_comp_data[i] = 0;
            } else {
                g_comp_size[i] = size;
            }
        }
    }
}

static void design_free(void) {
    int i;
    for (i = 0; i < VXP_DESIGN_ACTIVE_COUNT; i++) {
        if (g_comp_data[i]) { vm_free(g_comp_data[i]); g_comp_data[i] = 0; }
        g_comp_size[i] = 0;
    }
}

/* Blit .raw qua lõi RGB565 chung: cùng format nhưng giờ hỗ trợ crop/scale/tint/blend. */
static void design_blit(VMUINT16* fb, int sw, int sh, VMUINT8* data, VMINT size, int cx, int cy) {
    VxpeSprite565 sprite;
    VxpeBlit565 op;
    if (!vxpe2d_sprite_from_raw(data, (uint32_t)size, &sprite)) return;

    memset(&op, 0, sizeof(op));
    op.src.x = 0; op.src.y = 0;
    op.src.w = (int16_t)sprite.width; op.src.h = (int16_t)sprite.height;
    op.dst_x = (int16_t)(cx - sprite.width / 2);
    op.dst_y = (int16_t)(cy - sprite.height / 2);
    op.dst_w = sprite.width;
    op.dst_h = sprite.height;
    op.tint565 = 0xFFFF;
    op.alpha = 255;
    op.blend = VXPE_BLEND_COPY;
    vxpe2d_blit((uint16_t*)fb, sw, sh, &sprite, &op);
}

static VMUINT16 design_type_color(const char* type) {
    if (strstr(type, "Text")) return RGB565(255, 214, 102);
    if (strstr(type, "Circle")) return RGB565(122, 198, 255);
    if (strstr(type, "Rectangle")) return RGB565(150, 168, 200);
    return RGB565(96, 200, 140);
}

static void draw_design(int sw, int sh) {
    VMUINT16* fb = layer_fb();
    int i;
    if (!fb) return;
    backdrop(fb, sw, sh);
    for (i = 0; i < VXP_DESIGN_ACTIVE_COUNT; i++) {
        const VxpDesignComponent* comp = &VXP_DESIGN_ACTIVE_COMPONENTS[i];
        int cx = (int)(comp->x + sw / 2);
        int cy = (int)(comp->y + sh / 2);
        int w = (int)comp->width;
        int h = (int)comp->height;
        if (!comp->visible) continue;
        if (g_comp_data[i]) {
            design_blit(fb, sw, sh, g_comp_data[i], g_comp_size[i], cx, cy);
        } else if (w > 0 && h > 0) {
            VMUINT16 c = design_type_color(comp->type);
            fb_fill(fb, sw, sh, cx - w / 2, cy - h / 2, w, h, c);
            fb_frame(fb, sw, sh, cx - w / 2, cy - h / 2, w, h, RGB565(230, 238, 250));
        }
    }
    power_pip(fb, sw, sh);
}

#endif /* VXP_DESIGN_ACTIVE_HAS_DESIGN */

static void draw_default(int sw, int sh) {
    VMUINT16* fb = layer_fb();
    int x, y, bar;
    if (!fb) return;
    backdrop(fb, sw, sh);
    for (y = 40; y < 120; y++) {
        for (x = 20; x < sw - 20; x++) {
            int edge = (x <= 21 || x >= sw - 22 || y <= 41 || y >= 118);
            fb[y * sw + x] = edge ? RGB565(120, 160, 220) : RGB565(8, 12, 20);
        }
    }
    bar = (g_tick * 2) % (sw + 40) - 20;
    for (y = 150; y < 162; y++) {
        for (x = bar; x < bar + 24; x++) {
            if (x >= 4 && x < sw - 4) fb[y * sw + x] = RGB565(255, 200, 60);
        }
    }
    /* Status pip for the keep-screen setting: green while the platform is
     * actually holding the backlight, grey while it is released. */
    power_pip(fb, sw, sh);
}

static void draw(void) {
    VMINT sw, sh;
    if (g_layer < 0) return;
    sw = vm_graphic_get_screen_width();
    sh = vm_graphic_get_screen_height();
#if VXP_DESIGN_ACTIVE_HAS_DESIGN
    if (VXP_DESIGN_ACTIVE_COUNT > 0) {
        draw_design(sw, sh);
    } else {
        draw_default(sw, sh);
    }
#else
    draw_default(sw, sh);
#endif
    vm_graphic_flush_layer(&g_layer, 1);
}

static void tick(VMINT tid) {
    (void)tid;
    g_tick++;
    if (g_tick - g_cache_checkpoint >= 300) {
        save_state();
    }
    /* One idle check per second; the module sends nothing unless the decision
     * changed, so the 30 Hz frame loop stays free of platform calls. */
    if (VXP_POWER_IDLE_LIMIT_MS > 0u && (g_tick % 30) == 0) {
        vxpe_power_tick((unsigned int)vm_get_tick_count());
    }
    draw();
}

static void start(void) {
    VxpSavedState saved;
    if (g_layer < 0) {
        g_layer = vm_graphic_create_layer(0, 0,
            vm_graphic_get_screen_width(), vm_graphic_get_screen_height(), -1);
    }
#if VXP_DESIGN_ACTIVE_HAS_DESIGN
    design_load();
#endif
    vxpe_cache_init();
    if (vxpe_cache_load(&saved, (uint32_t)sizeof(saved))) {
        g_tick = saved.tick;
        g_keep_on = saved.keep_on ? 1 : 0;
        g_cache_checkpoint = g_tick;
    }
    vxpe_power_set_pref_callback(power_pref_changed, 0);
    vxpe_power_init(g_keep_on, VXP_POWER_IDLE_LIMIT_MS);
    /* 30 FPS target: smoother camera/animation while staying realistic for QVGA MRE. */
    if (g_timer < 0) g_timer = vm_create_timer(33, tick);
    draw();
}

static void stop(void) {
    if (g_timer >= 0) { vm_delete_timer(g_timer); g_timer = -1; }
#if VXP_DESIGN_ACTIVE_HAS_DESIGN
    design_free();
#endif
    save_state();
    if (g_layer >= 0) { vm_graphic_delete_layer(g_layer); g_layer = -1; }
}

void handle_sysevt(VMINT message, VMINT param) {
    (void)param;
    switch (message) {
    case VM_MSG_CREATE:
    case VM_MSG_ACTIVE:
        start();
        vxpe_power_on_sysevt(message);
        break;
    case VM_MSG_PAINT:
        draw();
        break;
    case VM_MSG_INACTIVE:
    case VM_MSG_QUIT:
        /* Restore the platform's display timeout before timers and the layer go
         * away; the call must happen while the app still owns the foreground. */
        vxpe_power_on_sysevt(message);
        stop();
        if (message == VM_MSG_QUIT) vm_exit_app();
        break;
    }
}

void handle_keyevt(VMINT event, VMINT keycode) {
    if (event == VM_KEY_EVENT_DOWN) {
        vxpe_power_notify_input();
        if (keycode == VM_KEY_LEFT_SOFTKEY) {
            vxpe_power_set_keep_on(!vxpe_power_get_keep_on());
            draw();
            return;
        }
    }
    if (event == VM_KEY_EVENT_DOWN &&
        (keycode == VM_KEY_RIGHT_SOFTKEY || keycode == VM_KEY_CLEAR || keycode == VM_KEY_BACK)) {
        vm_exit_app();
    }
}

void handle_penevt(VMINT event, VMINT x, VMINT y) {
    (void)x; (void)y;
    /* TAP, MOVE and RELEASE all count as activity; the module re-arms keep-on
     * even while a tap drags in from outside the app. */
    vxpe_power_notify_input();
    (void)event;
}

void vm_main(void) {
    vm_reg_sysevt_callback(handle_sysevt);
    vm_reg_keyboard_callback(handle_keyevt);
    vm_reg_pen_callback(handle_penevt);
}
