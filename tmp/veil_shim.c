/* Host shim for the VampireVeilDemo screen harness (tmp/veil_shots.c).
 *
 * The sample only ever touches the MRE runtime through its own callbacks, so a
 * static RGB565 buffer plus a fake tick is enough to run the real main.c on the
 * desktop and look at the output. That is the only practical way to review a
 * parallax stage; the ARM build and an emulator session stay the final gate.
 *
 * Storage is deliberately unavailable: vm_get_removable_driver/_system_driver
 * both fail, so vxp_public_cache_init() gives up and every save/load becomes a
 * no-op. The frames therefore never depend on a file that may or may not exist. */
#include "vmsys.h"
#include "vmio.h"
#include "vmgraph.h"
#include "vmtimer.h"
#include <stdio.h>
#include <string.h>

#define SW 240
#define SH 320

unsigned short g_fb[SW * SH];
unsigned int g_now_ms;
int g_exited;
static VM_TIMERPROC_T g_timer_proc;
static VMINT g_timer_id = -1;
static int g_shot;

/* Frames are dumped as raw RGB565; tmp/veil_sheet.py makes the PNG sheets. The
 * index prefixes the name so the sheet keeps the harness order, not sort order. */
void dump_frame(const char* tag) {
    char path[160];
    FILE* f;
    sprintf(path, "tmp/vshots/%03d_%s.565", g_shot++, tag);
    f = fopen(path, "wb");
    if (!f) return;
    fwrite(g_fb, 2, SW * SH, f);
    fclose(f);
}

VMINT vm_get_tick_count(void) { return (VMINT)g_now_ms; }

VMINT vm_graphic_create_layer(VMINT x, VMINT y, VMINT w, VMINT h, VMINT trans) {
    (void)x; (void)y; (void)w; (void)h; (void)trans;
    return 0;
}
VMINT vm_graphic_delete_layer(VMINT handle) { (void)handle; return 0; }
VMUINT8* vm_graphic_get_layer_buffer(VMINT handle) {
    (void)handle;
    return (VMUINT8*)g_fb;
}
VMINT vm_graphic_flush_layer(VMINT* handles, VMINT count) {
    (void)handles; (void)count;
    return 0;
}
VMINT vm_create_timer(VMUINT32 ms, VM_TIMERPROC_T proc) {
    (void)ms;
    g_timer_proc = proc;
    g_timer_id = 1;
    return 1;
}
VMINT vm_delete_timer(VMINT id) { (void)id; g_timer_id = -1; return 0; }
void vm_exit_app(void) { g_exited = 1; }
void vm_reg_sysevt_callback(void (*f)(VMINT, VMINT)) { (void)f; }
void vm_reg_keyboard_callback(vm_key_handler_t h) { (void)h; }
void vm_reg_pen_callback(vm_pen_handler_t h) { (void)h; }

/* --- storage: present, but always empty ---------------------------------- */
VMINT vm_get_removable_driver(void) { return -1; }
VMINT vm_get_system_driver(void) { return -1; }
VMINT vm_ascii_to_ucs2(VMWSTR dst, VMINT size, VMSTR src) {
    (void)dst; (void)size; (void)src;
    return -1;
}
VMINT vm_file_mkdir(const VMWSTR d) { (void)d; return -1; }
VMFILE vm_file_open(const VMWSTR n, VMUINT m, VMUINT b) { (void)n; (void)m; (void)b; return -1; }
void vm_file_close(VMFILE h) { (void)h; }
VMINT vm_file_read(VMFILE h, void* d, VMUINT l, VMUINT* n) { (void)h; (void)d; (void)l; if (n) *n = 0; return -1; }
VMINT vm_file_write(VMFILE h, void* d, VMUINT l, VMUINT* n) { (void)h; (void)d; if (n) *n = l; return (VMINT)l; }
VMINT vm_file_commit(VMFILE h) { (void)h; return 0; }
VMINT vm_file_delete(const VMWSTR n) { (void)n; return 0; }
VMINT vm_file_rename(const VMWSTR a, const VMWSTR b) { (void)a; (void)b; return 0; }

/* Pump the app timer for `ms` of virtual time at the sim's own 33 ms cadence,
 * so the harness drives the same fixed step the handset gets and a frame dump
 * lands on a whole number of steps. */
void advance(int ms) {
    int i, n = ms / 33;
    if (n < 1) n = 1;
    for (i = 0; i < n; ++i) {
        g_now_ms += 33;
        if (g_timer_id > 0 && g_timer_proc) g_timer_proc(g_timer_id);
    }
}
