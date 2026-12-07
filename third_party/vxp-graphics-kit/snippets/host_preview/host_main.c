/* Chạy main.c trên PC với stub MRE: gọi handler/timer như máy thật, lưu layer ra PPM.
 * Dùng: sh host/build_host.sh /đường/dẫn/VXPEngine && ./host_test [số_khung]            */
#include "vmsys.h"
#include "vmio.h"
#include "vmgraph.h"
#include "vmtimer.h"
#include <stdio.h>
#include <stdlib.h>

#define SW 240
#define SH 320
static unsigned short g_fb[SW * SH];
static void (*g_sys)(VMINT, VMINT); static void (*g_key)(VMINT, VMINT);
static void (*g_timer_cb)(VMINT); static unsigned g_now;

void vm_exit_app(void) {}
void vm_reg_sysevt_callback(void (*f)(VMINT, VMINT)) { g_sys = f; }
void vm_reg_keyboard_callback(void (*f)(VMINT, VMINT)) { g_key = f; }
void vm_reg_pen_callback(void (*f)(VMINT, VMINT, VMINT)) { (void)f; }
VMINT vm_graphic_create_layer(int x, int y, int w, int h, int k) { (void)x;(void)y;(void)w;(void)h;(void)k; return 1; }
void *vm_graphic_get_layer_buffer(VMINT h) { (void)h; return g_fb; }
void vm_graphic_flush_layer(VMINT *l, int n) { (void)l; (void)n; }
void vm_graphic_delete_layer(VMINT h) { (void)h; }
VMINT vm_create_timer(unsigned ms, void (*cb)(VMINT)) { (void)ms; g_timer_cb = cb; return 1; }
void vm_delete_timer(VMINT id) { (void)id; }
unsigned vm_get_tick_count(void) { return g_now; }
uint16_t vxpe2d_rgb565(uint8_t r, uint8_t g, uint8_t b) { return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)); }

extern void vm_main(void);

static void dump(const char *name) {
    FILE *f = fopen(name, "wb");
    fprintf(f, "P6\n%d %d\n255\n", SW, SH);
    for (int i = 0; i < SW * SH; i++) {
        unsigned p = g_fb[i], r = p >> 11, g = (p >> 5) & 63, b = p & 31;
        fputc(r << 3 | r >> 2, f); fputc(g << 2 | g >> 4, f); fputc(b << 3 | b >> 2, f);
    }
    fclose(f);
}

int main(int argc, char **argv) {
    int frames = argc > 1 ? atoi(argv[1]) : 4;
    vm_main();
    g_sys(VM_MSG_CREATE, 0);
    for (int i = 0; i < frames; i++) {
        g_now += 50;
        g_timer_cb(1);
        if (i % (frames / 4 ? frames / 4 : 1) == 0) { char n[32]; snprintf(n, sizeof n, "earth%d.ppm", i); dump(n); }
    }
    if (argc > 2) {                       /* stress: zoom/den/nghieng toi cuc tri, kiem tra tran bo nho */
        static const int keys[] = { VM_KEY_NUM1, VM_KEY_NUM3, VM_KEY_NUM4, VM_KEY_NUM6, VM_KEY_NUM2,
                                    VM_KEY_NUM8, VM_KEY_UP, VM_KEY_DOWN, VM_KEY_LEFT, VM_KEY_RIGHT };
        for (unsigned k = 0; k < sizeof keys / sizeof *keys; k++) {
            g_key(VM_KEY_EVENT_DOWN, keys[k]);
            for (int i = 0; i < 120; i++) { g_now += 50; g_timer_cb(1); }
            g_key(VM_KEY_EVENT_UP, keys[k]);
            char n[32]; snprintf(n, sizeof n, "stress%u.ppm", k); dump(n);
        }
        puts("stress ok");
    }
    dump("earth_last.ppm");
    puts("ok");
    return 0;
}
