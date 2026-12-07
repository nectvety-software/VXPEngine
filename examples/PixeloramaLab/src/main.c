/* main.c - PixeloramaLab: one 240x320 screen that drives the Pixelorama effect
 * modules of the coremre graphics layer, on device.
 *
 * The lab has two modes, and they answer two different questions.
 *
 *   LIVE   one arm at a time: the arm's composite in panel 0, its whole
 *          parameter space as a grid of cells in panel 1 (the selected cell
 *          framed), and a readout naming the exact core call, every op field,
 *          the identity that replaces it, and the full option table. The tick
 *          counter prints, so live frames always differ from each other.
 *   CARD   all six arms at their canonical settings - no tick, no animation
 *          cursor. Keys 1..6 replace one module's call with its identity (COPY
 *          blend, plain fill, unmapped strip, body blit only, unrecoloured
 *          plane, frozen frame without ghosts), so the fixture carries its own
 *          per-primitive sensitivity proof: when a module stops contributing,
 *          its panel visibly stops changing.
 *
 * Six panels, seven modules: the tone panel runs the gradient map and the
 * posteriser on one rectangle, and the outline, blend, replace and animation
 * panels each run their operation on BOTH sprite storages - RGB565 with a 1-bit
 * mask, and index plane with a palette - because that pair is the reason the
 * indexed paths exist.
 *
 * Everything is static: the framebuffer the VM owns, one 96x32 scratch row for
 * the recolour panel, one 36x32 crop scratch, and two palette copies. No heap,
 * no floating point, no variable divide - ARMv5TE has none of the three.
 *
 * Keys: 1..6 pick an arm (live) or toggle a module's identity (card); LEFT and
 * RIGHT move between arms; UP and DOWN move the option; 0 resets the option, or
 * clears every identity in card mode; OK or the left soft key flips modes;
 * CLEAR and BACK quit. Pen: a TAP in panel 0 steps the arm, a TAP in panel 1
 * steps the option, a TAP anywhere else flips modes - and in card mode a TAP on
 * a panel toggles that panel's module.
 */
#include "vmsys.h"
#include "vmio.h"
#include "vmgraph.h"
#include "vmtimer.h"
#include "graphics/VxpRender2D.h"
#include "graphics/VxpPalette2D.h"
#include "graphics/VxpPixelFont.h"
#include "graphics/VxpBlend2D.h"
#include "graphics/VxpDitherPattern.h"
#include "graphics/VxpToneMap2D.h"
#include "graphics/VxpOutline2D.h"
#include "graphics/VxpReplace2D.h"
#include "graphics/VxpAnim2D.h"
#include "assets_lab.h"
#include <string.h>

#define SW 240
#define SH 320
#define DT_MS 33

#define RGB565(r, g, b) (VMUINT16)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))

/* --- the two grids -------------------------------------------------------- */
#define PANEL_W 116
#define PANEL_H 96
static const int PANEL_X[6] = { 2, 122, 2, 122, 2, 122 };
static const int PANEL_Y[6] = { 16, 16, 114, 114, 212, 212 };
#define HEAD_H 14                    /* title row                        */
#define FOOT_Y 308                   /* legend row                       */
#define STAGE_W 112                  /* panel interior, inside its frame */
#define STAGE_H 82
#define STAGE_DX 2
#define STAGE_DY 12
#define READ_Y 114                   /* live readout block top           */
#define READ_X 6
#define READ_W 236
#define OPT_ROWS 12                  /* preset list window               */

enum { ARM_BLEND, ARM_DITHER, ARM_TONE, ARM_OUTLINE, ARM_REPLACE, ARM_ANIM, ARM_N };

/* --- chrome colours; the art brings its own palette ---------------------- */
#define C_BG       RGB565(6, 8, 14)
#define C_PANEL    RGB565(14, 18, 28)
#define C_EDGE     RGB565(56, 68, 94)
#define C_ACCENT   RGB565(244, 222, 120)
#define C_INK      RGB565(226, 232, 244)
#define C_DIM      RGB565(120, 134, 160)
#define C_WARN     RGB565(232, 88, 84)
#define C_CHIP_DK  RGB565(10, 12, 22)
#define C_CHIP_HI  RGB565(196, 206, 220)
#define C_CHIP_SRC RGB565(206, 140, 40)

/* --- state ---------------------------------------------------------------- */
static VMINT g_layer = -1;
static VMINT g_timer = -1;
static VMINT g_tick = 0;
static int g_card;                   /* 0 = live arms, 1 = static card */
static int g_focus;                  /* live arm index                 */
static int g_opt[ARM_N];             /* per-arm option                 */
static unsigned g_off;               /* card: bit i = identity         */
static unsigned g_check;             /* selfcheck failure bits         */
static int g_replace_hits;           /* palette entries E moved        */

static VxpeAnimState g_state;
static VxpeAnimClip g_clip;
static VxpePalette2D g_pal;
static VxpePalette2D g_pal_work;
static uint16_t g_strip_buf[LAB_STRIP_W * LAB_STRIP_H];
static uint16_t g_crop_buf[36 * LAB_STRIP_H];

static VxpeFontStyle g_st_head, g_st_tag, g_st_read, g_st_warn;

/* Faces: UI is 5x7 (6px advance), DISPLAY is 7x9 (8px advance). Every string
 * below was kept inside the column it draws into at those advances. */

/* --- parameter spaces ----------------------------------------------------- */
static const char* BLEND_NAME[21] = {
    "COPY", "ALPHA", "ADD", "MULTIPLY", "DARKEN", "COLOR BURN", "LINEAR BURN",
    "LIGHTEN", "SCREEN", "COLOR DODGE", "OVERLAY", "SOFT LIGHT", "HARD LIGHT",
    "DIFFERENCE", "EXCLUSION", "SUBTRACT", "DIVIDE", "HUE", "SATURATION",
    "COLOR", "LUMINOSITY"
};
#define BLEND_CANON VXPE_BLEND_SCREEN
#define BLEND_COVERAGE 176
#define BLEND_N 21

static const VxpeDitherPattern* PATS[5] = {
    &vxpe_dither_pattern_bayer2,
    &vxpe_dither_pattern_bayer4,
    &vxpe_dither_pattern_bayer8,
    &vxpe_dither_pattern_bayer16,
    &LAB_PATTERN_LINE8
};
#define DITHER_N 5
#define DITHER_CANON 4               /* the authored line8, not a Bayer matrix */
#define DITHER_COV_HI 176
#define DITHER_COV_LO 88
#define DITHER_CELL 21

struct TonePreset { const VxpeGradientMap2D* map; int levels; };
static const struct TonePreset TONE_P[6] = {
    { &LAB_MAP_DUO, 0 }, { &LAB_MAP_FIRE, 0 }, { &LAB_MAP_ICE, 0 },
    { &LAB_MAP_DUO, 4 }, { &LAB_MAP_FIRE, 3 }, { &LAB_MAP_ICE, 2 }
};
static const char* MAP_NAME[3] = { "duo", "fire", "ice" };
#define TONE_N 6
#define TONE_CANON 3

struct OutlinePreset { int width, brush, inside, border_only, alpha; };
static const struct OutlinePreset OUT_P[6] = {
    { 1, VXPE_OUTLINE_DIAMOND, 0, 0, 255 },
    { 2, VXPE_OUTLINE_CIRCLE,  0, 0, 255 },
    { 3, VXPE_OUTLINE_SQUARE,  0, 0, 255 },
    { 2, VXPE_OUTLINE_CIRCLE,  1, 0, 255 },
    { 3, VXPE_OUTLINE_SQUARE,  0, 1, 255 },
    { 4, VXPE_OUTLINE_CIRCLE,  0, 0, 128 }
};
static const char* BRUSH_NAME[3] = { "DIAMOND", "CIRCLE", "SQUARE" };
static const char BRUSH_LETTER[3] = { 'D', 'C', 'S' };
#define OUTLINE_N 6
#define OUTLINE_CANON 1
#define OUTLINE_FRAME 4              /* a walk frame: the limbs are separated */

static const uint8_t REP_TARGET[2] = { LAB_C_GREEN, LAB_C_BLUE_MI };
static const uint8_t REP_WITH[2] = { LAB_C_GOLD, LAB_C_MAGENTA };
static const int REP_TOL[3] = {
    VXPE_REPLACE_TOLERANCE_SELECT, VXPE_REPLACE_TOLERANCE_SCALE,
    VXPE_REPLACE_TOLERANCE_TOOL
};
static const char* REP_TOL_NAME[3] = { "SELECT 1", "SCALE 50", "TOOL 100" };
static const char* REP_TOL_SHORT[3] = { "sel", "scl", "tool" };
#define REPLACE_N 6
#define REPLACE_CANON 2              /* the foliage mass at the tool stop */
#define CROP_W 36

static const char* ANIM_MODE_NAME[3] = { "ONCE", "CYCLE", "PINGPONG" };
static const char TAG_LETTER[3] = { 'i', 'w', 'a' };
static const uint8_t ANIM_MODE_ID[3] = {
    VXPE_ANIM_MODE_ONCE, VXPE_ANIM_MODE_CYCLE, VXPE_ANIM_MODE_PINGPONG
};
#define ANIM_N 9
#define ANIM_CANON 4                 /* the walk tag, cycling */
#define ANIM_CARD_FRAME 5            /* fixed cursor for the fixture */
#define ANIM_SWEEP_STEPS 205

/* --- tiny helpers --------------------------------------------------------- */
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

static void fb_fill(uint16_t* fb, int x, int y, int w, int h, uint16_t c)
{
    vxpe2d_fill_rect(fb, SW, SH, x, y, w, h, c);
}

static void fb_frame(uint16_t* fb, int x, int y, int w, int h, uint16_t c)
{
    fb_fill(fb, x, y, w, 1, c);
    fb_fill(fb, x, y + h - 1, w, 1, c);
    fb_fill(fb, x, y, 1, h, c);
    fb_fill(fb, x + w - 1, y, 1, h, c);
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

/* The panel box, its title, and the divider under the title. */
static void panel_open(uint16_t* fb, int rx, int ry, const char* title, int hot)
{
    fb_fill(fb, rx, ry, PANEL_W, PANEL_H, C_PANEL);
    fb_frame(fb, rx, ry, PANEL_W, PANEL_H, hot ? C_ACCENT : C_EDGE);
    txt(fb, rx + 3, ry + 2, title, &g_st_tag);
    fb_fill(fb, rx + 2, ry + 11, PANEL_W - 4, 1, C_EDGE);
}

static void blit565(uint16_t* fb, const VxpeSprite565* sp, int x, int y)
{
    VxpeBlit565 op;
    memset(&op, 0, sizeof op);
    op.dst_x = (int16_t)x;
    op.dst_y = (int16_t)y;
    op.tint565 = 0xFFFF;
    op.alpha = 255;
    op.blend = VXPE_BLEND_COPY;
    vxpe2d_blit(fb, SW, SH, sp, &op);
}

/* One atlas frame through the RGB565 path, by index. */
static void blit_frame565(uint16_t* fb, int frame, int x, int y)
{
    VxpeBlit565 op;
    if (frame < 0 || frame >= LAB_NFRAME) return;
    memset(&op, 0, sizeof op);
    op.src = LAB_FRAMES[frame];
    op.dst_x = (int16_t)x;
    op.dst_y = (int16_t)y;
    op.tint565 = 0xFFFF;
    op.alpha = 255;
    op.blend = VXPE_BLEND_COPY;
    vxpe2d_blit(fb, SW, SH, &LAB_ATLAS_SPR565, &op);
}

static void blitpal(uint16_t* fb, const VxpeSpritePal* sp,
                    const VxpePalette2D* pal, int x, int y)
{
    VxpeBlitPal op;
    memset(&op, 0, sizeof op);
    op.dst_x = (int16_t)x;
    op.dst_y = (int16_t)y;
    op.tint565 = 0xFFFF;
    op.alpha = 255;
    op.blend = VXPE_BLEND_COPY;
    vxpe_pal_blit(fb, SW, SH, sp, pal, &op);
}

static void checker(uint16_t* fb, int x, int y, int w, int h)
{
    int by, bx;
    for (by = 0; by < h; by += 8) {
        for (bx = 0; bx < w; bx += 8) {
            const int even = ((x + bx) / 8 + (y + by) / 8) & 1;
            fb_fill(fb, x + bx, y + by,
                    (bx + 8 <= w) ? 8 : (w - bx),
                    (by + 8 <= h) ? 8 : (h - by),
                    even ? LAB_PAL565[LAB_C_GREY_DK] : LAB_PAL565[LAB_C_GREY]);
        }
    }
}

/* --- A: layer blend modes ------------------------------------------------ */
/* The light pool composites over a real picture, not a flat field: a gradient
 * sky with the scene strip along the floor, so multiply and screen have
 * something to act on and a thresholded coverage has edges to keep. */
static void blend_backdrop(uint16_t* fb, int cx, int cy)
{
    vxpe2d_gradient_vertical(fb, SW, SH, cx, cy, STAGE_W, STAGE_H,
                             LAB_PAL565[LAB_C_BLUE_DK], LAB_PAL565[LAB_C_TEAL_LT]);
    blit565(fb, &LAB_STRIP_SPR565, cx + 8, cy + 50);
}

static void arm_blend(uint16_t* fb, int rx, int ry, int opt, int on)
{
    const int cx = rx + STAGE_DX, cy = ry + STAGE_DY;
    VxpeBlendOp op;

    panel_open(fb, rx, ry, "A BLEND 21 MODES", !g_card && g_focus == ARM_BLEND);
    blend_backdrop(fb, cx, cy);
    memset(&op, 0, sizeof op);
    if (on) {
        op.mode = (uint8_t)opt;
        op.coverage = BLEND_COVERAGE;
        op.dither = 1;               /* no off-ramp colour gets invented */
    } else {
        op.mode = VXPE_BLEND_COPY;
        op.coverage = 255;
    }
    op.mask = LAB_LAYER_MASK;        /* the layer's disc is the only hole */
    op.opaque = 0;
    vxpe2d_blend_rect(fb, SW, SH, LAB_LAYER_RGB, LAB_LAYER_W, LAB_LAYER_H,
                      LAB_LAYER_W, cx + 24, cy + 2, &op);
}

static void arm_blend_sweep(uint16_t* fb, int rx, int ry, int sel)
{
    const int cx = rx + STAGE_DX, cy = ry + STAGE_DY;
    char line[40];
    int n, i;

    panel_open(fb, rx, ry, "MODE SWEEP", 0);
    for (i = 0; i < BLEND_N; ++i) {
        const int x = cx + (i % 7) * 16;
        const int y = cy + 2 + (i / 7) * 16;
        int py;
        vxpe2d_gradient_vertical(fb, SW, SH, x, y, 15, 15, C_CHIP_DK, C_CHIP_HI);
        for (py = 0; py < 15; ++py) {
            uint16_t* d = fb + (y + py) * SW + x;
            int px;
            for (px = 0; px < 15; ++px) {
                d[px] = vxpe_blend565(d[px], C_CHIP_SRC, (uint8_t)i);
            }
        }
        if (i == sel) fb_frame(fb, x - 1, y - 1, 17, 17, C_ACCENT);
    }
    n = 0; line[0] = 0;
    s_cat(line, (int)sizeof line, &n, "sel ");
    s_num(line, (int)sizeof line, &n, sel);
    s_cat(line, (int)sizeof line, &n, " ");
    s_cat(line, (int)sizeof line, &n, BLEND_NAME[sel]);
    txt(fb, cx, cy + 52, line, &g_st_tag);
    txt(fb, cx, cy + 62, "chip = dark>light ramp", &g_st_read);
    txt(fb, cx, cy + 71, "blended with one ink", &g_st_read);
}

/* --- B: dither pattern library ------------------------------------------ */
static void arm_dither(uint16_t* fb, int rx, int ry, int opt, int on)
{
    const int cx = rx + STAGE_DX, cy = ry + STAGE_DY;
    const VxpeDitherPattern* p = PATS[opt];

    panel_open(fb, rx, ry, "B DITHER MATRIX", !g_card && g_focus == ARM_DITHER);
    checker(fb, cx, cy, STAGE_W, STAGE_H);
    if (on) {
        vxpe2d_fill_rect_dithered(fb, SW, SH, cx, cy, STAGE_W, 40,
                                  LAB_PAL565[LAB_C_GOLD], DITHER_COV_HI, p);
        vxpe2d_fill_rect_dithered(fb, SW, SH, cx, cy + 42, STAGE_W, 40,
                                  LAB_PAL565[LAB_C_CYAN], DITHER_COV_LO, p);
    } else {
        fb_fill(fb, cx, cy, STAGE_W, 40, LAB_PAL565[LAB_C_GOLD]);
        fb_fill(fb, cx, cy + 42, STAGE_W, 40, LAB_PAL565[LAB_C_CYAN]);
    }
}

static void arm_dither_sweep(uint16_t* fb, int rx, int ry, int sel)
{
    const int cx = rx + STAGE_DX, cy = ry + STAGE_DY;
    char line[40];
    int n, i;

    panel_open(fb, rx, ry, "MATRIX SWEEP", 0);
    for (i = 0; i < DITHER_N; ++i) {
        const int x = cx + i * 22;
        checker(fb, x, cy + 2, DITHER_CELL, DITHER_CELL);
        vxpe2d_fill_rect_dithered(fb, SW, SH, x, cy + 2, DITHER_CELL, DITHER_CELL,
                                  LAB_PAL565[LAB_C_GOLD], 153, PATS[i]);
        fb_frame(fb, x - 1, cy + 1, DITHER_CELL + 2, DITHER_CELL + 2,
                 i == sel ? C_ACCENT : C_EDGE);
        checker(fb, x, cy + 30, DITHER_CELL, DITHER_CELL);
        vxpe2d_fill_rect_dithered(fb, SW, SH, x, cy + 30, DITHER_CELL, DITHER_CELL,
                                  LAB_PAL565[LAB_C_GOLD], 77, PATS[i]);
        fb_frame(fb, x - 1, cy + 29, DITHER_CELL + 2, DITHER_CELL + 2,
                 i == sel ? C_ACCENT : C_EDGE);
    }
    txt(fb, cx, cy + 54, "cov 153 / cov 77", &g_st_read);
    n = 0; line[0] = 0;
    s_cat(line, (int)sizeof line, &n, "owned: ");
    s_cat(line, (int)sizeof line, &n, PATS[sel]->name ? PATS[sel]->name : "(none)");
    s_cat(line, (int)sizeof line, &n, " size ");
    s_num(line, (int)sizeof line, &n, PATS[sel]->size);
    txt(fb, cx, cy + 63, line, &g_st_tag);
    txt(fb, cx, cy + 72, "bayer vs line8 rank", &g_st_read);
}

/* --- C: gradient map + posteriser --------------------------------------- */
/* One law, drawn two ways: the stage maps a picture, the sweep maps the 24-step
 * ladder. A gradient map is a function of luma alone, so the ladder is both its
 * argument and its proof that the ordering survives the fold. */
#define LADDER_N 24

static void ladder(uint16_t* fb, int x, int y, int cw, int ch,
                   const VxpeGradientMap2D* map, int levels)
{
    VxpePosterize2D fx;
    int i;
    if (levels > 0 && !vxpe_posterize_init(&fx, levels, 0)) levels = 0;
    for (i = 0; i < LADDER_N; ++i) {
        uint16_t c = LAB_LADDER24[i];
        if (map != NULL) {
            c = map->ramp[vxpe_gradient_map_index(vxpe_luma709_565(c), map->count)];
        }
        if (levels > 0) c = vxpe_posterize_color(&fx, c, i & 1);
        fb_fill(fb, x + i * cw, y, cw, ch, c);
    }
}

static void arm_tone(uint16_t* fb, int rx, int ry, int opt, int on)
{
    const int cx = rx + STAGE_DX, cy = ry + STAGE_DY;
    const struct TonePreset* t = &TONE_P[opt];
    int i;

    panel_open(fb, rx, ry, "C MAP+POSTERISE", !g_card && g_focus == ARM_TONE);
    fb_fill(fb, cx, cy, STAGE_W, STAGE_H, LAB_PAL565[LAB_C_SHADOW]);
    blit565(fb, &LAB_STRIP_SPR565, cx + 8, cy + 2);
    if (on) {
        vxpe2d_gradient_map_rect(fb, SW, SH, cx + 8, cy + 2, LAB_STRIP_W,
                                 LAB_STRIP_H, t->map);
        if (t->levels > 0) {
            VxpePosterize2D fx;
            if (vxpe_posterize_init(&fx, t->levels, 0)) {
                vxpe_posterize_rect(fb, SW, SH, cx + 8, cy + 2, LAB_STRIP_W,
                                    LAB_STRIP_H, &fx);
            }
        }
    }
    ladder(fb, cx + 8, cy + 38, 4, 10, NULL, 0);
    ladder(fb, cx + 8, cy + 50, 4, 10, on ? t->map : NULL, on ? t->levels : 0);
    fb_frame(fb, cx + 7, cy + 37, 98, 12, C_EDGE);
    for (i = 0; i < t->map->count; ++i) {
        fb_fill(fb, cx + 8 + i * 16, cy + 64, 16, 10, t->map->ramp[i]);
    }
    txt(fb, cx + 8, cy + 75, "raw mapped ramp", &g_st_read);
}

static void arm_tone_sweep(uint16_t* fb, int rx, int ry, int sel)
{
    const int cx = rx + STAGE_DX, cy = ry + STAGE_DY;
    char line[24];
    int n, i;

    panel_open(fb, rx, ry, "TONE SWEEP", 0);
    for (i = 0; i < TONE_N; ++i) {
        const int x = cx + 1 + (i % 3) * 37;
        const int y = cy + 1 + (i / 3) * 33;
        fb_fill(fb, x, y, 36, 26, LAB_PAL565[LAB_C_SHADOW]);
        ladder(fb, x + 6, y + 1, 1, 24, TONE_P[i].map, TONE_P[i].levels);
        fb_frame(fb, x - 1, y - 1, 38, 28, i == sel ? C_ACCENT : C_EDGE);
        n = 0; line[0] = 0;
        s_cat(line, (int)sizeof line, &n, MAP_NAME[i % 3]);
        if (TONE_P[i].levels > 0) {
            s_putc(line, (int)sizeof line, &n, '+');
            s_num(line, (int)sizeof line, &n, TONE_P[i].levels);
        }
        txt(fb, x + 1, y + 28, line, &g_st_read);
    }
    txt(fb, cx, cy + 72, "ladder through maps", &g_st_read);
}

/* --- D: outline + drop shadow ------------------------------------------ */
static void outline_op(VxpeOutlineOp* op, int x, int y,
                       const struct OutlinePreset* p, uint16_t color)
{
    memset(op, 0, sizeof *op);
    op->dst_x = (int16_t)x;
    op->dst_y = (int16_t)y;
    op->color565 = color;
    op->width = (uint8_t)p->width;
    op->brush = (uint8_t)p->brush;
    op->inside = (uint8_t)p->inside;
    op->border_only = (uint8_t)p->border_only;
    op->alpha = (uint8_t)p->alpha;
}

static void shadow_op(VxpeShadowOp* op, int x, int y, uint16_t color, uint8_t alpha)
{
    memset(op, 0, sizeof *op);
    op->dst_x = (int16_t)x;
    op->dst_y = (int16_t)y;
    op->dx = VXPE_SHADOW_DEFAULT_DX;
    op->dy = VXPE_SHADOW_DEFAULT_DY;
    op->color565 = color;
    op->alpha = alpha;
}

/* Both storages, three uses each: ring, shifted shadow under a body, and both.
 * No source crop is taken anywhere on purpose - the outline module refuses one,
 * because a crop edge would grow a ring in the middle of the art. */
static void arm_outline(uint16_t* fb, int rx, int ry, int opt, int on)
{
    const int cx = rx + STAGE_DX, cy = ry + STAGE_DY;
    const struct OutlinePreset* p = &OUT_P[opt];
    const VxpeSprite565* body = &LAB_FRAME_SPR[OUTLINE_FRAME];
    const VxpeSpritePal* index = &LAB_FRAME_SPRPAL[OUTLINE_FRAME];
    VxpeOutlineOp oop;
    VxpeShadowOp sop;
    const int xs[3] = { cx + 6, cx + 42, cx + 78 };
    const int ys[2] = { cy + 4, cy + 46 };
    int r;

    panel_open(fb, rx, ry, "D OUTLINE+SHADOW", !g_card && g_focus == ARM_OUTLINE);
    vxpe2d_gradient_vertical(fb, SW, SH, cx, cy, STAGE_W, STAGE_H,
                             LAB_PAL565[LAB_C_GREY_DK], LAB_PAL565[LAB_C_BLUE_DK]);
    for (r = 0; r < 2; ++r) {
        const int y = ys[r];
        outline_op(&oop, xs[0], y, p, LAB_PAL565[LAB_C_GOLD_LT]);
        shadow_op(&sop, xs[1], y, VXPE_SHADOW_DEFAULT_COLOR565,
                  VXPE_SHADOW_DEFAULT_ALPHA);
        if (r == 0) {
            if (on) {
                vxpe2d_blit_outline565(fb, SW, SH, body, &oop);
                vxpe2d_blit_shadow565(fb, SW, SH, body, &sop);
                blit565(fb, body, xs[1], y);
                shadow_op(&sop, xs[2], y, VXPE_SHADOW_DEFAULT_COLOR565,
                          VXPE_SHADOW_DEFAULT_ALPHA);
                vxpe2d_blit_shadow565(fb, SW, SH, body, &sop);
                outline_op(&oop, xs[2], y, p, LAB_PAL565[LAB_C_GOLD_LT]);
                vxpe2d_blit_outline565(fb, SW, SH, body, &oop);
            } else {
                blit565(fb, body, xs[0], y);
                blit565(fb, body, xs[1], y);
                blit565(fb, body, xs[2], y);
            }
        } else {
            if (on) {
                vxpe2d_blit_outline_pal(fb, SW, SH, index, &g_pal, &oop);
                shadow_op(&sop, xs[1], y, VXPE_SHADOW_DEFAULT_COLOR565,
                          VXPE_SHADOW_DEFAULT_ALPHA);
                vxpe2d_blit_shadow_pal(fb, SW, SH, index, &g_pal, &sop);
                blitpal(fb, index, &g_pal, xs[1], y);
                shadow_op(&sop, xs[2], y, VXPE_SHADOW_DEFAULT_COLOR565,
                          VXPE_SHADOW_DEFAULT_ALPHA);
                vxpe2d_blit_shadow_pal(fb, SW, SH, index, &g_pal, &sop);
                outline_op(&oop, xs[2], y, p, LAB_PAL565[LAB_C_GOLD_LT]);
                vxpe2d_blit_outline_pal(fb, SW, SH, index, &g_pal, &oop);
            } else {
                blitpal(fb, index, &g_pal, xs[0], y);
                blitpal(fb, index, &g_pal, xs[1], y);
                blitpal(fb, index, &g_pal, xs[2], y);
            }
        }
    }
}

static void arm_outline_sweep(uint16_t* fb, int rx, int ry, int sel)
{
    const int cx = rx + STAGE_DX, cy = ry + STAGE_DY;
    VxpeOutlineOp oop;
    char line[12];
    int n, i;

    panel_open(fb, rx, ry, "BRUSH SWEEP", 0);
    for (i = 0; i < OUTLINE_N; ++i) {
        const int x = cx + 1 + (i % 3) * 37;
        const int y = cy + 1 + (i / 3) * 40;
        fb_fill(fb, x, y, 36, 32, LAB_PAL565[LAB_C_GREY_DK]);
        outline_op(&oop, x + 6, y + 4, &OUT_P[i], LAB_PAL565[LAB_C_GOLD_LT]);
        vxpe2d_blit_outline565(fb, SW, SH, &LAB_FRAME_SPR[OUTLINE_FRAME], &oop);
        fb_frame(fb, x - 1, y - 1, 38, 34, i == sel ? C_ACCENT : C_EDGE);
        n = 0; line[0] = 0;
        s_putc(line, (int)sizeof line, &n, (char)('1' + i));
        s_putc(line, (int)sizeof line, &n, ' ');
        s_putc(line, (int)sizeof line, &n, BRUSH_LETTER[OUT_P[i].brush]);
        s_putc(line, (int)sizeof line, &n, ' ');
        s_num(line, (int)sizeof line, &n, OUT_P[i].width);
        txt(fb, x + 1, y + 33, line, &g_st_read);
    }
}

/* --- E: tolerance recolour --------------------------------------------- */
/* The same question twice: the 565 form walks pixels, the indexed form rewrites
 * one palette entry. The strip is the same picture in both storages, so the two
 * rows have to agree - and if either module stops working they visibly differ. */
static void replace_fx(VxpeReplaceColor565* fx, int opt)
{
    (void)vxpe_replace_color_init(fx, LAB_PAL565[REP_TARGET[opt / 3]],
                                  LAB_PAL565[REP_WITH[opt / 3]], REP_TOL[opt % 3]);
}

static void arm_replace(uint16_t* fb, int rx, int ry, int opt, int on)
{
    const int cx = rx + STAGE_DX, cy = ry + STAGE_DY;
    VxpeReplaceColor565 fx;

    panel_open(fb, rx, ry, "E RECOLOUR TOL", !g_card && g_focus == ARM_REPLACE);
    fb_fill(fb, cx, cy, STAGE_W, STAGE_H, LAB_PAL565[LAB_C_SHADOW]);
    replace_fx(&fx, opt);

    memcpy(g_strip_buf, LAB_STRIP_RGB, sizeof g_strip_buf);
    if (on) {
        vxpe2d_replace_color_rect(g_strip_buf, g_strip_buf, LAB_STRIP_W,
                                  LAB_STRIP_H, LAB_STRIP_W, 0, 0,
                                  LAB_STRIP_W, LAB_STRIP_H, &fx);
    }
    {
        VxpeSprite565 out;
        memset(&out, 0, sizeof out);
        out.pixels = g_strip_buf;
        out.width = LAB_STRIP_W;
        out.height = LAB_STRIP_H;
        out.stride = LAB_STRIP_W;
        out.opaque = 1;
        blit565(fb, &out, cx + 8, cy + 2);
    }

    g_pal_work = g_pal;
    g_replace_hits = 0;
    if (on) {
        g_replace_hits = vxpe_pal_replace_color(&g_pal_work, &fx);
    }
    blitpal(fb, &LAB_STRIP_SPR, &g_pal_work, cx + 8, cy + 38);
    txt(fb, cx + 8, cy + 72, "plane / palette", &g_st_read);
}

static void arm_replace_sweep(uint16_t* fb, int rx, int ry, int sel)
{
    const int cx = rx + STAGE_DX, cy = ry + STAGE_DY;
    VxpeReplaceColor565 fx;
    char line[24];
    int n, i;

    panel_open(fb, rx, ry, "TOLERANCE SWEEP", 0);
    for (i = 0; i < REPLACE_N; ++i) {
        const int x = cx + 1 + (i % 3) * 37;
        const int y = cy + 1 + (i / 3) * 41;
        int r;
        replace_fx(&fx, i);
        for (r = 0; r < LAB_STRIP_H; ++r) {
            memcpy(g_crop_buf + r * CROP_W,
                   LAB_STRIP_RGB + r * LAB_STRIP_W + 18,
                   CROP_W * sizeof(uint16_t));
        }
        vxpe2d_replace_color_rect(g_crop_buf, g_crop_buf, CROP_W, LAB_STRIP_H,
                                  CROP_W, 0, 0, CROP_W, LAB_STRIP_H, &fx);
        {
            VxpeSprite565 crop;
            memset(&crop, 0, sizeof crop);
            crop.pixels = g_crop_buf;
            crop.width = CROP_W;
            crop.height = LAB_STRIP_H;
            crop.stride = CROP_W;
            crop.opaque = 1;
            blit565(fb, &crop, x, y);
        }
        fb_frame(fb, x - 1, y - 1, CROP_W + 2, LAB_STRIP_H + 2,
                 i == sel ? C_ACCENT : C_EDGE);
        n = 0; line[0] = 0;
        s_putc(line, (int)sizeof line, &n, i < 3 ? 'g' : 's');
        s_putc(line, (int)sizeof line, &n, ' ');
        s_cat(line, (int)sizeof line, &n, REP_TOL_SHORT[i % 3]);
        txt(fb, x, y + LAB_STRIP_H + 1, line, &g_st_read);
    }
}

/* --- F: animation tags, cursor modes, onion skin ----------------------- */
static const char* anim_tag_name(int tag)
{
    const VxpeAnimTag* t = vxpe_anim_tag_at(&g_clip, (uint16_t)tag);
    return (t != NULL && t->name != NULL) ? t->name : "(none)";
}

static void arm_anim(uint16_t* fb, int rx, int ry, int opt, int on)
{
    const int cx = rx + STAGE_DX, cy = ry + STAGE_DY;
    const int tag = opt / 3;
    const VxpeAnimTag* t = vxpe_anim_tag_at(&g_clip, (uint16_t)tag);
    const VxpeOnionSkin onion = { 2, 2, VXPE_ONION_OPACITY_DEFAULT, 1 };
    VxpeBlit565 bop;
    uint16_t from = 0, to = 0;
    char line[40];
    int n, i, frame;

    panel_open(fb, rx, ry, "F TAGS + ONION", !g_card && g_focus == ARM_ANIM);
    vxpe2d_gradient_vertical(fb, SW, SH, cx, cy, STAGE_W, STAGE_H,
                             LAB_PAL565[LAB_C_BLUE_DK], LAB_PAL565[LAB_C_GREY_DK]);
    frame = on ? (g_card ? ANIM_CARD_FRAME : (int)g_state.frame)
               : (int)(t ? t->from : 0);
    if (frame < 0 || frame >= LAB_NFRAME) frame = 0;

    if (on) {
        for (i = 2; i >= 1; --i) {
            if (vxpe_onion_blit(&g_clip, &onion, frame, i, 0, cx + 8, cy + 4,
                                LAB_FW, LAB_FH, &bop)) {
                vxpe2d_blit(fb, SW, SH, &LAB_ATLAS_SPR565, &bop);
            }
            if (vxpe_onion_blit(&g_clip, &onion, frame, i, 1, cx + 8, cy + 4,
                                LAB_FW, LAB_FH, &bop)) {
                vxpe2d_blit(fb, SW, SH, &LAB_ATLAS_SPR565, &bop);
            }
        }
    }
    blit_frame565(fb, frame, cx + 8, cy + 4);
    txt(fb, cx + 40, cy + 6, "past=red", &g_st_read);
    txt(fb, cx + 40, cy + 16, "future=blue", &g_st_read);
    txt(fb, cx + 40, cy + 26, "alpha/layer", &g_st_read);

    if (vxpe_anim_tag_region(&g_clip, t, &from, &to)) {
        const int count = (int)to - (int)from + 1;
        for (i = 0; i < 4 && i < count; ++i) {
            const int f = on ? (int)from + i : 0;
            blitpal(fb, &LAB_FRAME_SPRPAL[f], &g_pal, cx + 2 + i * 28, cy + 44);
            if (on && f == frame) {
                fb_fill(fb, cx + 2 + i * 28, cy + 68, 24, 2, C_ACCENT);
            }
        }
    }
    n = 0; line[0] = 0;
    s_cat(line, (int)sizeof line, &n, anim_tag_name(tag));
    s_cat(line, (int)sizeof line, &n, " ");
    s_cat(line, (int)sizeof line, &n, ANIM_MODE_NAME[opt % 3]);
    txt(fb, cx + 1, cy + 72, line, &g_st_tag);
}

static void arm_anim_sweep(uint16_t* fb, int rx, int ry, int sel)
{
    const int cx = rx + STAGE_DX, cy = ry + STAGE_DY;
    uint16_t from = 0, to = 0;
    char line[12];
    int n, i;

    panel_open(fb, rx, ry, "TAG x MODE", 0);
    for (i = 0; i < ANIM_N; ++i) {
        const VxpeAnimTag* t = vxpe_anim_tag_at(&LAB_CLIP, (uint16_t)(i / 3));
        const int x = cx + 1 + (i % 3) * 37;
        const int y = cy + 1 + (i / 3) * 23;
        VxpeAnimClip clip = LAB_CLIP;
        VxpeAnimState st;
        int f, ticks = 1, cursor;

        clip.mode = ANIM_MODE_ID[i % 3];
        memset(&st, 0, sizeof st);
        st.frame = t ? t->from : 0;
        cursor = (int)st.frame;
        if (vxpe_anim_tag_region(&clip, t, &from, &to)) {
            ticks = (int)to - (int)from + 1;
            for (f = 0; f < ANIM_SWEEP_STEPS; ++f) {
                vxpe_anim_step(&st, &clip, t, LAB_CLIP.frame_ms);
            }
            cursor = (int)st.frame;
        }
        fb_fill(fb, x, y, 36, 22, LAB_PAL565[LAB_C_SHADOW]);
        for (f = 0; f < ticks && f < 6; ++f) {
            fb_fill(fb, x + 2 + f * 6, y + 11, 5, 9, LAB_PAL565[LAB_C_GREY_DK]);
        }
        f = cursor - (int)from;
        if (f < 0) f = 0;
        if (f > 5) f = 5;
        fb_fill(fb, x + 2 + f * 6, y + 11, 5, 9, C_ACCENT);
        n = 0; line[0] = 0;
        s_putc(line, (int)sizeof line, &n, TAG_LETTER[i / 3]);
        s_num(line, (int)sizeof line, &n, i % 3);
        txt(fb, x + 1, y + 2, line, &g_st_read);
        fb_frame(fb, x - 1, y - 1, 38, 24, i == sel ? C_ACCENT : C_EDGE);
    }
    txt(fb, cx, cy + 73, "i idle w walk a atk", &g_st_read);
}

/* --- arm table ------------------------------------------------------------ */
typedef void (*ArmFn)(uint16_t*, int, int, int, int);
typedef void (*SweepFn)(uint16_t*, int, int, int);

static const ArmFn ARM_DRAW[ARM_N] = {
    arm_blend, arm_dither, arm_tone, arm_outline, arm_replace, arm_anim
};
static const SweepFn ARM_SWEEP[ARM_N] = {
    arm_blend_sweep, arm_dither_sweep, arm_tone_sweep,
    arm_outline_sweep, arm_replace_sweep, arm_anim_sweep
};
static const int ARM_CANON[ARM_N] = {
    BLEND_CANON, DITHER_CANON, TONE_CANON, OUTLINE_CANON, REPLACE_CANON, ANIM_CANON
};
static const int ARM_MAXOPT[ARM_N] = { BLEND_N - 1, DITHER_N - 1, TONE_N - 1,
                                       OUTLINE_N - 1, REPLACE_N - 1, ANIM_N - 1 };
static const char* ARM_HEAD[ARM_N] = {
    "A  VxpBlend2D: 21 modes",
    "B  VxpDitherPattern: set",
    "C  VxpToneMap2D: map+post",
    "D  VxpOutline2D: ring+drop",
    "E  VxpReplace2D: tolerance",
    "F  VxpAnim2D: tag+onion"
};
static const char* ARM_CALL[ARM_N] = {
    "vxpe2d_blend_rect(fb,src 64x48,dst,&op)",
    "vxpe2d_fill_rect_dithered(fb,col,cov,&pat)",
    "vxpe2d_gradient_map_rect + posterize_rect",
    "vxpe2d_blit_outline565 / _pal / _shadow565",
    "vxpe2d_replace_color_rect / pal_replace",
    "vxpe_anim_step + onion_blit + pal_blit"
};
static const char* ARM_IDENTITY[ARM_N] = {
    "identity: op.mode COPY, coverage 255",
    "identity: vxpe2d_fill_rect, matrix unread",
    "identity: strip blitted raw, neither pass",
    "identity: vxpe2d_blit body, no ring, no drop",
    "identity: plane and palette copied through",
    "identity: one frozen frame, no step, no ghost"
};

/* Each module's law, in the numbers the core really uses. Every line has to fit
 * the readout column: vxpe_font_draw clips silently, so an over-long line reads
 * as a typo in a screenshot. CHK_TEXT re-measures them at boot. */
#define LAW_N 4
#define READ_TEXT_W 232
static const char* const LAW[ARM_N][LAW_N] = {
    { "hsl modes reuse VxpPalette2D's model:",
      "hue Q10 turns, sat/val 0..255.",
      "ERASE, INTERSECTION, MATCH_COLORS",
      "need dst alpha an opaque 565 fb lacks." },
    { "init() refuses a size that is not",
      "2, 4, 8 or 16: no divide in the loop.",
      "line8 rank = ((x+2y)%8)*8+((x-y)%8)",
      "*4: a bijection, 64 distinct steps." },
    { "index = floor(luma/255*count), the",
      "way repeat_disable clamps a texel.",
      "luma = 55R+183G+18B>>8, not the HLS",
      "lightness arm A uses: one model only." },
    { "mask_visible() indexes y*width+x, so",
      "a mask's row pitch is the sprite w",
      "while pixels honour stride: the atlas",
      "is 288 wide, the 12 views are 24." },
    { "565 form: one pass per pixel.",
      "indexed form: one per palette entry,",
      "so an asset recolours in O(count).",
      "Two rows, one picture: differ = dead." },
    { "A cursor outside the region snaps to",
      "its first frame: walk -> attack lands",
      "on attack. Durations are per frame:",
      "idle 140ms, attack 60ms, ghosts /layer" }
};

/* --- readout -------------------------------------------------------------- */
static void opt_summary(int arm, char* s, int cap)
{
    static const char* NONE = "(none)";
    int n = 0;
    const int o = g_opt[arm];
    s[0] = 0;
    switch (arm) {
    case ARM_BLEND:
        s_cat(s, cap, &n, "mode "); s_num(s, cap, &n, o);
        s_cat(s, cap, &n, " "); s_cat(s, cap, &n, BLEND_NAME[o]);
        s_cat(s, cap, &n, " cov "); s_num(s, cap, &n, BLEND_COVERAGE);
        s_cat(s, cap, &n, " dither 1");
        break;
    case ARM_DITHER:
        s_cat(s, cap, &n, "pattern ");
        s_cat(s, cap, &n, PATS[o]->name ? PATS[o]->name : NONE);
        s_cat(s, cap, &n, " size "); s_num(s, cap, &n, PATS[o]->size);
        s_cat(s, cap, &n, " mask "); s_num(s, cap, &n, PATS[o]->mask);
        s_cat(s, cap, &n, " shift "); s_num(s, cap, &n, PATS[o]->level_shift);
        break;
    case ARM_TONE:
        s_cat(s, cap, &n, "map "); s_cat(s, cap, &n, MAP_NAME[o / 2]);
        s_cat(s, cap, &n, " count "); s_num(s, cap, &n, TONE_P[o].map->count);
        s_cat(s, cap, &n, " posterise ");
        if (TONE_P[o].levels == 0) s_cat(s, cap, &n, "off");
        else { s_num(s, cap, &n, TONE_P[o].levels); s_cat(s, cap, &n, " levels"); }
        break;
    case ARM_OUTLINE:
        s_cat(s, cap, &n, "w "); s_num(s, cap, &n, OUT_P[o].width);
        s_cat(s, cap, &n, " "); s_cat(s, cap, &n, BRUSH_NAME[OUT_P[o].brush]);
        s_cat(s, cap, &n, " inside "); s_num(s, cap, &n, OUT_P[o].inside);
        s_cat(s, cap, &n, " border "); s_num(s, cap, &n, OUT_P[o].border_only);
        s_cat(s, cap, &n, " alpha "); s_num(s, cap, &n, OUT_P[o].alpha);
        break;
    case ARM_REPLACE:
        s_cat(s, cap, &n, "target idx "); s_num(s, cap, &n, REP_TARGET[o / 3]);
        s_cat(s, cap, &n, " tol "); s_num(s, cap, &n, REP_TOL[o % 3]);
        s_cat(s, cap, &n, " entries moved "); s_num(s, cap, &n, g_replace_hits);
        break;
    default:
        s_cat(s, cap, &n, "tag "); s_cat(s, cap, &n, anim_tag_name(o / 3));
        s_cat(s, cap, &n, " "); s_cat(s, cap, &n, ANIM_MODE_NAME[o % 3]);
        s_cat(s, cap, &n, " frame "); s_num(s, cap, &n, (int)g_state.frame);
        s_cat(s, cap, &n, "/12 dur ");
        s_num(s, cap, &n, (int)vxpe_anim_frame_duration_ms(&g_clip, g_state.frame));
        s_cat(s, cap, &n, "ms scale 256");
        break;
    }
}

static void preset_summary(int arm, int i, char* s, int cap)
{
    int n = 0;
    s[0] = 0;
    s_putc(s, cap, &n, i == g_opt[arm] ? '>' : ' ');
    s_putc(s, cap, &n, '[');
    s_num(s, cap, &n, i);
    s_putc(s, cap, &n, ']');
    s_putc(s, cap, &n, ' ');
    switch (arm) {
    case ARM_BLEND: s_cat(s, cap, &n, BLEND_NAME[i]); break;
    case ARM_DITHER:
        s_cat(s, cap, &n, PATS[i]->name ? PATS[i]->name : "(none)");
        s_cat(s, cap, &n, " size "); s_num(s, cap, &n, PATS[i]->size);
        break;
    case ARM_TONE:
        s_cat(s, cap, &n, MAP_NAME[i / 2]);
        s_cat(s, cap, &n, i % 2 ? " +posterise " : " plain");
        if (i % 2) s_num(s, cap, &n, TONE_P[i].levels);
        break;
    case ARM_OUTLINE:
        s_cat(s, cap, &n, BRUSH_NAME[OUT_P[i].brush]);
        s_cat(s, cap, &n, " w"); s_num(s, cap, &n, OUT_P[i].width);
        s_cat(s, cap, &n, " in"); s_num(s, cap, &n, OUT_P[i].inside);
        s_cat(s, cap, &n, " b"); s_num(s, cap, &n, OUT_P[i].border_only);
        s_cat(s, cap, &n, " a"); s_num(s, cap, &n, OUT_P[i].alpha);
        break;
    case ARM_REPLACE:
        s_cat(s, cap, &n, i < 3 ? "foliage" : "sky");
        s_cat(s, cap, &n, " "); s_cat(s, cap, &n, REP_TOL_NAME[i % 3]);
        break;
    default:
        s_cat(s, cap, &n, anim_tag_name(i / 3));
        s_cat(s, cap, &n, " "); s_cat(s, cap, &n, ANIM_MODE_NAME[i % 3]);
        break;
    }
}

static void readout_draw(uint16_t* fb)
{
    static const int PRESET_N[ARM_N] = { 21, 5, 6, 6, 6, 9 };
    char line[64];
    int y, i, shown;

    fb_fill(fb, 2, READ_Y, READ_W, 306 - READ_Y, C_PANEL);
    fb_frame(fb, 2, READ_Y, READ_W, 306 - READ_Y, C_EDGE);
    y = READ_Y + 4;
    txt(fb, READ_X, y, ARM_HEAD[g_focus], &g_st_head);
    y += 12;
    txt(fb, READ_X, y, ARM_CALL[g_focus], &g_st_tag); y += 10;
    opt_summary(g_focus, line, (int)sizeof line);
    txt(fb, READ_X, y, line, &g_st_read); y += 10;
    txt(fb, READ_X, y, ARM_IDENTITY[g_focus], &g_st_read); y += 12;

    /* The module's own law, in the numbers the core uses. */
    for (i = 0; i < LAW_N; ++i) {
        txt(fb, READ_X, y, LAW[g_focus][i], &g_st_read);
        y += 8;
    }
    y += 6;

    shown = PRESET_N[g_focus];
    {
        /* A 12-row window that follows the selection: arm A has 21 presets and
         * the list would otherwise never reach the last nine. */
        const int rows = shown > OPT_ROWS ? OPT_ROWS : shown;
        int top = 0;
        if (shown > rows) {
            top = g_opt[g_focus] - (rows - 1);
            if (top < 0) top = 0;
            if (top > shown - rows) top = shown - rows;
        }
        for (i = 0; i < rows; ++i) {
            preset_summary(g_focus, top + i, line, (int)sizeof line);
            txt(fb, READ_X, y, line,
                top + i == g_opt[g_focus] ? &g_st_tag : &g_st_read);
            y += 8;
        }
    }

    {
        int n = 0;
        line[0] = 0;
        s_cat(line, (int)sizeof line, &n, "selfcheck ");
        s_hex(line, (int)sizeof line, &n, g_check);
        s_cat(line, (int)sizeof line, &n, g_check ? " FAIL" : " OK");
        s_cat(line, (int)sizeof line, &n, "  tick ");
        s_num(line, (int)sizeof line, &n, (int)g_tick);
        txt(fb, READ_X, 296, line, g_check ? &g_st_warn : &g_st_read);
    }
}

/* --- frame ---------------------------------------------------------------- */
static void card_draw(uint16_t* fb)
{
    int i;
    for (i = 0; i < ARM_N; ++i) {
        ARM_DRAW[i](fb, PANEL_X[i], PANEL_Y[i], ARM_CANON[i],
                    (g_off & (1u << i)) ? 0 : 1);
    }
}

static void live_draw(uint16_t* fb)
{
    ARM_DRAW[g_focus](fb, PANEL_X[0], PANEL_Y[0], g_opt[g_focus], 1);
    ARM_SWEEP[g_focus](fb, PANEL_X[1], PANEL_Y[1], g_opt[g_focus]);
    readout_draw(fb);
}

static void chrome_draw(uint16_t* fb)
{
    char line[40];
    int n;

    fb_fill(fb, 0, 0, SW, HEAD_H, C_BG);
    fb_fill(fb, 0, FOOT_Y, SW, SH - FOOT_Y, C_BG);
    fb_fill(fb, 0, HEAD_H - 1, SW, 1, C_EDGE);
    fb_fill(fb, 0, FOOT_Y, SW, 1, C_EDGE);

    txt(fb, 3, 3, "PIXELORAMA LAB", &g_st_tag);
    n = 0; line[0] = 0;
    if (g_card) {
        int i;
        s_cat(line, (int)sizeof line, &n, "CARD off ");
        for (i = 0; i < ARM_N; ++i) {
            s_putc(line, (int)sizeof line, &n,
                   (g_off & (1u << i)) ? (char)('1' + i) : '.');
        }
    } else {
        s_cat(line, (int)sizeof line, &n, "LIVE ");
        s_num(line, (int)sizeof line, &n, g_focus + 1);
        s_cat(line, (int)sizeof line, &n, "/6 opt ");
        s_num(line, (int)sizeof line, &n, g_opt[g_focus]);
        s_cat(line, (int)sizeof line, &n, "/");
        s_num(line, (int)sizeof line, &n, ARM_MAXOPT[g_focus]);
    }
    txt(fb, 94, 3, line, &g_st_read);
    txt(fb, 3, FOOT_Y + 3,
        g_card ? "1..6 OFF   OK LIVE   CLEAR EXIT"
               : "ARM <>   OPT ^v   OK CARD   CLEAR EXIT", &g_st_read);
}

static void draw(void)
{
    uint16_t* fb = layer_fb();
    if (fb == NULL || g_layer < 0) return;
    fb_fill(fb, 0, 0, SW, SH, C_BG);
    if (g_card) card_draw(fb);
    else live_draw(fb);
    chrome_draw(fb);
    vm_graphic_flush_layer(&g_layer, 1);
}

/* --- on-device self-check ------------------------------------------------- */
/* The generator proves these facts about the bytes it emitted; the app proves
 * them again against the core, once, before a pixel is drawn. A mismatch shows
 * up in the readout's selfcheck word instead of silently drawing art the palette
 * law says cannot exist. */
#define CHK_TAG     0x0001u   /* vxpe_anim_tag_find and the region law */
#define CHK_PATTERN 0x0002u   /* init() on an authored, non-Bayer table */
#define CHK_STORAGE 0x0004u   /* index plane is its own RGB565 expansion */
#define CHK_PALETTE 0x0008u   /* nearest index of a palette colour is itself */
#define CHK_KERNEL  0x0010u   /* every outline brush builds, oversize refuses */
#define CHK_TEXT    0x0020u   /* every readout string fits its column */

static void lab_selfcheck(void)
{
    VxpeDitherPattern pat;
    VxpeOutlineKernel k;
    uint16_t from = 0, to = 0;
    int i;

    g_check = 0;

    if (vxpe_anim_tag_find(&LAB_CLIP, "idle") != 0 ||
        vxpe_anim_tag_find(&LAB_CLIP, "walk") != 1 ||
        vxpe_anim_tag_find(&LAB_CLIP, "attack") != 2 ||
        vxpe_anim_tag_find(&LAB_CLIP, "death") != -1 ||
        !vxpe_anim_tag_region(&LAB_CLIP, vxpe_anim_tag_at(&LAB_CLIP, 1),
                              &from, &to) ||
        from != 4 || to != 9 ||
        vxpe_anim_frame_duration_ms(&LAB_CLIP, 11) != 60) {
        g_check |= CHK_TAG;
    }

    if (!vxpe_dither_pattern_init(&pat, LAB_DITHER_LINE8, 8, "line8") ||
        !vxpe_dither_pattern_ok(&pat) ||
        pat.size != 8 || pat.mask != 7 || pat.level_shift != 2 ||
        vxpe_dither_pattern_cell(&pat, 0, 0) != 0x00u ||
        vxpe_dither_pattern_cell(&pat, 1, 0) != 0x04u ||
        vxpe_dither_pattern_cell(&pat, 7, 7) != 0xFCu ||
        vxpe_dither_pattern_cell(&pat, 8, 8) != 0x00u ||
        vxpe_dither_pattern_init(&pat, LAB_DITHER_LINE8, 3, "bad") != 0) {
        g_check |= CHK_PATTERN;
    }

    for (i = 0; i < LAB_STRIP_W * LAB_STRIP_H; ++i) {
        if (LAB_STRIP_RGB[i] != LAB_PAL565[LAB_STRIP_IX[i]]) {
            g_check |= CHK_STORAGE;
            break;
        }
    }

    if (vxpe_pal_from565(&g_pal, LAB_PAL565, LAB_PALETTE_N) != LAB_PALETTE_N) {
        g_check |= CHK_PALETTE;
    } else {
        for (i = 0; i < LAB_PALETTE_N; ++i) {
            if (vxpe_pal_index(&g_pal, LAB_PAL565[i]) != (uint8_t)i) {
                g_check |= CHK_PALETTE;
                break;
            }
        }
    }

    if (!vxpe_outline_kernel_init(&k, 1, VXPE_OUTLINE_DIAMOND) || k.rows != 3 ||
        !vxpe_outline_kernel_init(&k, 4, VXPE_OUTLINE_CIRCLE) || k.rows != 9 ||
        !vxpe_outline_kernel_init(&k, VXPE_OUTLINE_MAX_WIDTH, VXPE_OUTLINE_SQUARE) ||
        vxpe_outline_kernel_init(&k, VXPE_OUTLINE_MAX_WIDTH + 1, 0) != 0) {
        g_check |= CHK_KERNEL;
    }

    /* Clipping is silent, so measure instead of trusting a screenshot. */
    for (i = 0; i < ARM_N; ++i) {
        int r;
        if (vxpe_font_measure(ARM_HEAD[i], &g_st_head) > READ_TEXT_W ||
            vxpe_font_measure(ARM_CALL[i], &g_st_read) > READ_TEXT_W ||
            vxpe_font_measure(ARM_IDENTITY[i], &g_st_read) > READ_TEXT_W) {
            g_check |= CHK_TEXT;
        }
        for (r = 0; r < LAW_N; ++r) {
            if (vxpe_font_measure(LAW[i][r], &g_st_read) > READ_TEXT_W) {
                g_check |= CHK_TEXT;
            }
        }
    }
}

/* --- timing -------------------------------------------------------------- */
static void anim_prepare(void)
{
    g_clip = LAB_CLIP;
    g_clip.mode = ANIM_MODE_ID[ANIM_CANON % 3];
    memset(&g_state, 0, sizeof g_state);
    (void)vxpe_anim_reset_at(&g_state, &g_clip,
                             vxpe_anim_tag_at(&g_clip, (uint16_t)(ANIM_CANON / 3)));
}

static void tick(VMINT tid)
{
    (void)tid;
    ++g_tick;
    if (!g_card) {
        const int o = g_opt[ARM_ANIM];
        g_clip.mode = ANIM_MODE_ID[o % 3];
        vxpe_anim_step(&g_state, &g_clip,
                       vxpe_anim_tag_at(&g_clip, (uint16_t)(o / 3)), DT_MS);
    }
    draw();
}

/* --- input -------------------------------------------------------------- */
static void opt_set(int arm, int v)
{
    const int max = ARM_MAXOPT[arm];
    if (v < 0) v = max;
    if (v > max) v = 0;
    g_opt[arm] = v;
    if (arm == ARM_ANIM) {
        g_clip.mode = ANIM_MODE_ID[v % 3];
        (void)vxpe_anim_reset_at(&g_state, &g_clip,
                                 vxpe_anim_tag_at(&g_clip, (uint16_t)(v / 3)));
    }
}

static void arm_select(int i)
{
    if (i < 0) i = ARM_N - 1;
    if (i >= ARM_N) i = 0;
    g_focus = i;
}

void handle_keyevt(VMINT event, VMINT keycode)
{
    int i;
    if (event != VM_KEY_EVENT_DOWN) return;
    if (keycode == VM_KEY_CLEAR || keycode == VM_KEY_BACK) {
        vm_exit_app();
        return;
    }
    if (keycode == VM_KEY_OK || keycode == VM_KEY_LEFT_SOFTKEY) {
        g_card = g_card ? 0 : 1;
        return;
    }
    if (keycode == VM_KEY_LEFT) { if (!g_card) arm_select(g_focus - 1); return; }
    if (keycode == VM_KEY_RIGHT) { if (!g_card) arm_select(g_focus + 1); return; }
    if (keycode == VM_KEY_UP) { if (!g_card) opt_set(g_focus, g_opt[g_focus] + 1); return; }
    if (keycode == VM_KEY_DOWN) { if (!g_card) opt_set(g_focus, g_opt[g_focus] - 1); return; }
    if (keycode == VM_KEY_NUM0) {
        if (g_card) g_off = 0;
        else opt_set(g_focus, ARM_CANON[g_focus]);
        return;
    }
    if (keycode >= VM_KEY_NUM1 && keycode <= VM_KEY_NUM6) {
        i = keycode - VM_KEY_NUM1;
        if (g_card) g_off ^= (1u << i);
        else arm_select(i);
    }
}

/* One tap, one state change, and the new state is printed on screen: the harness
 * proves the pen arrived by comparing two frame hashes, not by trusting a
 * callback counter. */
static void pen_tap(int x, int y)
{
    int i;
    if (g_card) {
        for (i = 0; i < ARM_N; ++i) {
            if (x >= PANEL_X[i] && x < PANEL_X[i] + PANEL_W &&
                y >= PANEL_Y[i] && y < PANEL_Y[i] + PANEL_H) {
                g_off ^= (1u << i);
                return;
            }
        }
        g_card = 0;
        return;
    }
    if (y >= PANEL_Y[0] && y < PANEL_Y[0] + PANEL_H) {
        if (x >= PANEL_X[1]) opt_set(g_focus, g_opt[g_focus] + 1);
        else arm_select(g_focus + 1);
        return;
    }
    g_card = 1;
}

void handle_penevt(VMINT event, VMINT x, VMINT y)
{
    if (event == VM_PEN_EVENT_TAP) pen_tap((int)x, (int)y);
}

/* --- lifecycle ---------------------------------------------------------- */
static void fonts_init(void)
{
    vxpe_font_style_default(&g_st_head);
    g_st_head.font_id = VXPE_FONT_DISPLAY;
    g_st_head.color565 = C_INK;
    g_st_head.shadow565 = RGB565(0, 0, 0);

    vxpe_font_style_default(&g_st_tag);
    g_st_tag.font_id = VXPE_FONT_UI;
    g_st_tag.color565 = C_ACCENT;
    g_st_tag.shadow565 = RGB565(0, 0, 0);

    vxpe_font_style_default(&g_st_read);
    g_st_read.font_id = VXPE_FONT_UI;
    g_st_read.color565 = C_DIM;
    g_st_read.shadow565 = RGB565(0, 0, 0);

    vxpe_font_style_default(&g_st_warn);
    g_st_warn.font_id = VXPE_FONT_UI;
    g_st_warn.color565 = C_WARN;
    g_st_warn.shadow565 = RGB565(0, 0, 0);
}

static void start(void)
{
    int i;
    if (g_layer < 0) {
        g_layer = vm_graphic_create_layer(0, 0,
            vm_graphic_get_screen_width(), vm_graphic_get_screen_height(), -1);
    }
    fonts_init();
    lab_selfcheck();
    for (i = 0; i < ARM_N; ++i) g_opt[i] = ARM_CANON[i];
    anim_prepare();
    /* Deliberately no vxpe_cache here: the fixture's frame hashes have to repeat
     * across boots, and a restored counter would print a different header. */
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
