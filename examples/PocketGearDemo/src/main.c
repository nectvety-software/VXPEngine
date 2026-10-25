/* PocketGearDemo - a 240x320 MRE sample that transfers the presentation layer
 * of ESPboy_GameGear, the Game Gear emulator for the ESPboy ESP8266 handheld.
 *
 * What is transferred is the console's *picture path*, not its CPU. The whole
 * game renders into a 160x144 INDEX PLANE - one palette byte per pixel, exactly
 * like render.c:52's `internal_buffer[512]`, the 256-column line the VDP draws
 * before any scaling - and that frame is then presented into a 160x128 LCD
 * window in one of the two modes the reference ships:
 *
 *   Fullscreen Scaled  the reference's LUT subsample: 128 rows picked out of 144,
 *                      with its cheap-AA tap (blend the picked sample with its
 *                      neighbour, only when they differ) applied on that axis,
 *                      plus the same pick table on the horizontal axis, where the
 *                      panel is exactly as wide as the plane so the table
 *                      degenerates to identity (render.c:251-283).
 *   Pixel-Perfect Crop 1:1, no resampling at all: every column kept and 16 rows
 *                      cut in total, anchored by ESPBOY_Y_OFFSET's three values
 *                      0 / 8 / 16 (render.c:20-28, :286-305).
 *
 * The panel is wider than the reference's square 128x128 because the host is
 * 240x320 rather than a 128x128 handheld: at 160 columns the crop mode stops
 * cutting sideways and the two modes differ on one axis only. Everything the
 * presentation path is meant to demonstrate - pick tables, a byte-order blend
 * mask, a sprite-priority byte, a latched side-key combo - still runs.
 *
 * Everything else borrowed from upstream is likewise a presentation technique:
 * the merge_lut sprite-priority table (render.c:70, :120-139), the latched and
 * debounced LFT+RGT combo that switches modes without ever firing a stray
 * Start/Pause (ESPboy_GameGear.ino:114-144), the Game Gear 4-bit-per-channel
 * palette (render.c:446-462) and a four-channel PSG panel that visualises the
 * game's own event blips. The Z80, the VDP, the SN76489 itself, the sigma-delta
 * audio path and the DMA chunk pump are out of scope and stay out; the reasons
 * are recorded in reports/espboy-gg-survey/survey.json.
 *
 * One deliberate correction: upstream's BLEND_50 masks with 0xDEF6, which is
 * only near-correct because the ESPboy panel is driven byte-swapped. This
 * framebuffer is native RGB565, so the mask has to drop each channel's LSB -
 * 0xF7DE. The survey measured 5115 colour pairs: 0xF7DE reproduces the floor
 * mean exactly, 0xDEF6 drifts up to 36 of 64 green steps here. See BLEND_50.
 *
 * Keys: arrows or 2/4/6/8 run and jump; 5 or OK is ACT (jump); 3 is ESC;
 * 1 is LFT and 9 is RGT, and ONLY holding both toggles the display mode, which
 * is the reference's behaviour including the dead LFT-alone path that keeps the
 * Game Gear's PAUSE (an NMI) from resetting the core; 0 cycles the crop anchor
 * through 0/8/16; 7 freezes the console on a static card; CLEAR quits.
 * Pen: the D-pad, ACT and ESC are drawn on the shell and tap-mapped; tapping
 * the mode chip toggles the display mode (the single-pointer equivalent of
 * LFT+RGT) and tapping the PSG panel cycles the crop anchor.
 */
#include "vmsys.h"
#include "vmio.h"
#include "vmgraph.h"
#include "vmtimer.h"
#include "graphics/VxpRender2D.h"
#include "graphics/VxpPalette2D.h"
#include "graphics/VxpPixelFont.h"
#include "graphics/VxpSurface2D.h"
#include "action2d/VxpInputMap2D.h"
#include "vxp_public_cache.h"
#include "assets_gen.h"
#include <string.h>

#define SW 240
#define SH 320
#define DT_MS 33                       /* 30 fps, the engine's own tick */

/* --- the console, in the reference's numbers ----------------------------- */
#define FW 160                         /* visible columns  */
#define FH 144                         /* visible rows     */
#define LCD_W 160                      /* the panel takes the plane's full width */
#define LCD_H 128                      /* ... and 16 fewer rows than the plane */
#define CROP_X ((FW - LCD_W) / 2)      /* 0: nothing to cut sideways */
#define BOOT_TICKS 45                  /* ~1.5 s of boot title */

enum { MODE_SCALED, MODE_CROP };
static const int ANCHORS[3] = { 0, 8, 16 };   /* ESPBOY_Y_OFFSET's three anchors */

/* --- the shell ----------------------------------------------------------- */
/* Vertical budget, top down: title row 6..18, bezel 16..160 with the 160x128
 * panel inside it, PSG 166..192, mode chip 196..210, controls 214..294, key
 * legend 298..314. Widening the panel to 160 columns changes only the horizontal
 * axis, and the panel keeps the same centre (40+80 == 56+64 == 120), so every
 * row below the bezel is untouched. The rounded shell border closes at SH-4. */
#define LCD_X ((SW - LCD_W) / 2)       /* 40 */
#define LCD_Y 24
#define BEZEL_X (LCD_X - 8)
#define BEZEL_Y (LCD_Y - 8)
#define BEZEL_W (LCD_W + 16)
#define BEZEL_H (LCD_H + 16)
/* The two readouts under the screen share one inset column. They used to be as
 * wide as the bezel, which was safe while the panel was 32 px narrower than the
 * shell; at 160 columns the bezel reaches x=208 and the LFT/RGT labels sit on
 * the chip's row band, so the strips stop 2 px short of the panel edge - 3 px
 * clear of "LFT" and 11 px clear of "RGT". */
#define CHIP_X (LCD_X + 2)
#define CHIP_W (LCD_W - 4)
#define PSG_X CHIP_X
#define PSG_Y (BEZEL_Y + BEZEL_H + 6)
#define PSG_W CHIP_W
#define PSG_H 26
#define CHIP_Y (PSG_Y + PSG_H + 4)
#define CHIP_H 14
#define DPAD_CX 66
#define DPAD_CY (CHIP_Y + 58)
#define DPAD_ARM 40
#define BTN_ACT_X 176
#define BTN_ACT_Y (DPAD_CY - 12)
#define BTN_ESC_X 200
#define BTN_ESC_Y (DPAD_CY + 16)
#define SIDE_Y (CHIP_Y + 22)
#define LFT_X 14
#define RGT_X (SW - 14 - 24)
#define SIDE_W 24
#define SIDE_H 14
#define LEGEND_Y (DPAD_CY + DPAD_ARM + 8)

#define C_SHELL     vxpe2d_rgb565(40, 42, 54)
#define C_SHELL_HI  vxpe2d_rgb565(70, 74, 92)
#define C_SHELL_LO  vxpe2d_rgb565(18, 19, 26)
#define C_BEZEL     vxpe2d_rgb565(8, 8, 12)
#define C_INK       vxpe2d_rgb565(226, 232, 244)
#define C_DIM       vxpe2d_rgb565(126, 132, 150)
#define C_GOLD      vxpe2d_rgb565(232, 190, 74)
#define C_RED       vxpe2d_rgb565(214, 62, 62)
#define C_CYAN      vxpe2d_rgb565(86, 190, 214)

/* The reference's BLEND_50 (render.c:7) with the mask corrected for native
 * byte order: (a&b) + (((a^b) & m) >> 1) is the per-channel floor mean only
 * when m drops every channel's LSB, i.e. 0xF7DE. Upstream's 0xDEF6 is
 * byteswap(0xF7DE) minus one more bit and belongs to the swapped panel. */
#define BLEND_50(a, b) ((((a) & (b)) + ((((a) ^ (b)) & 0xF7DEu) >> 1)))

enum {
    ACT_LEFT, ACT_RIGHT, ACT_UP, ACT_DOWN, ACT_ACT, ACT_ESC,
    ACT_LFT, ACT_RGT, ACT_MODE, ACT_ANCHOR, ACT_CARD, ACT_N
};

/* Synthetic codes: the pen has none, so the virtual pad feeds the same door a
 * physical key uses and the game never sees coordinates. */
#define PEN_LEFT   200
#define PEN_RIGHT  201
#define PEN_UP     202
#define PEN_DOWN   203
#define PEN_ACT    204
#define PEN_ESC    205
#define PEN_MODE   206
#define PEN_ANCHOR 207

/* --- state --------------------------------------------------------------- */
static VMINT g_layer = -1;
static VMINT g_timer = -1;
static VMINT g_tick = 0;
static VMINT g_cache_checkpoint = 0;

static VxpeInputMap2D g_in;
static VxpePalette2D g_pal;
static VxpePalCache g_palc;
static VxpeFontStyle g_st_hint, g_st_gold, g_st_title;
static int g_pen_code = -1;              /* the synthetic key the finger holds */

static uint8_t g_frame[FW * FH];            /* the index plane: 23,040 bytes */
static uint8_t g_merge[64][32];             /* merge_lut's shape, 5 bits + flag */
static uint8_t g_sx[LCD_W], g_sy[LCD_H];   /* the scaled mode's pick tables */

static int g_mode = MODE_SCALED;
static int g_anchor = 1;                    /* index into ANCHORS */
static int g_card = 0;
static int g_anim = 0;                      /* animation phase, frozen by a card
                                             * so the presented frame - and its
                                             * hash - stops depending on g_tick */

/* the reference's side-button state machine */
static int g_combo_handled = 0;
static int g_side_timer = 0;
static int g_start_flash = 0;

/* --- the level ----------------------------------------------------------- */
#define LVL_W 64
#define LVL_H 18
#define AIR 255
#define HERO_W 16
#define HERO_H 16
#define BOX_L 4                             /* hitbox inside the 16x16 sprite */
#define BOX_R 11
#define BOX_T 2
#define BOX_B 15
#define RUN_Q8 512                          /* 1 px per frame */
#define JUMP_Q8 (-700)
#define GRAV_Q8 48
#define VMAX_Q8 1024
#define IFRAMES 60
#define TIME_START 570                      /* 9:30, in seconds */

#define MAX_SLIME 6
#define MAX_PICK 12

typedef struct Run { uint8_t c0, c1, top; } Run;
typedef struct Plat { uint8_t c0, c1, row; } Plat;

/* Gaps between runs are pits: the frame behind them is sky, and falling out of
 * the world costs a life. Tops vary so the camera has something to climb. */
static const Run RUNS[] = {
    {  0,  9, 14 },   /* the start terrace */
    { 13, 19, 13 },
    { 22, 29, 14 },
    { 31, 34, 12 },   /* a high shelf, ladder up from the floor */
    { 37, 44, 14 },
    { 47, 52, 13 },
    { 55, 63, 14 }    /* the door court */
};
#define N_RUN ((int)(sizeof RUNS / sizeof RUNS[0]))

static const Plat SPIKES[] = { { 24, 26, 14 }, { 49, 50, 13 } };
static const Plat LEDGES[] = { { 16, 18, 9 }, { 38, 41, 10 }, { 57, 59, 9 } };
static const Plat WATER[]  = { { 43, 44, 14 } };
static const Plat CRATES[] = { { 6, 6, 13 }, { 28, 28, 13 } };
#define N_SPIKE ((int)(sizeof SPIKES / sizeof SPIKES[0]))
#define N_LEDGE ((int)(sizeof LEDGES / sizeof LEDGES[0]))
#define N_WATER ((int)(sizeof WATER / sizeof WATER[0]))
#define N_CRATE ((int)(sizeof CRATES / sizeof CRATES[0]))

static uint8_t g_lvl[LVL_W * LVL_H];
static uint8_t g_tile_solid[PG_N_TILE];
static uint8_t g_tile_hazard[PG_N_TILE];

typedef struct Ent {
    int16_t x_q8, y_q8;      /* top-left of a 16x12 slime */
    int8_t dir;
    uint8_t alive;
} Ent;
typedef struct Pick {
    int16_t x, y;
    uint8_t kind;            /* PG_SP_GEM or PG_SP_COIN */
    uint8_t taken;
} Pick;

static Ent g_slimes[MAX_SLIME];
static Pick g_picks[MAX_PICK];
static int g_n_slime, g_n_pick;

static int32_t g_px_q8, g_py_q8, g_vx_q8, g_vy_q8;
static int g_cam_x, g_face = 1, g_on_ground = 0;
static int g_iframes = 0, g_lives = 3, g_score = 0, g_time = TIME_START;
static uint16_t g_time_ms = 0;
static uint8_t g_blip[4];               /* T1 T2 T3 N, the PSG panel's bars */

static uint16_t* FB(void) { return (uint16_t*)vm_graphic_get_layer_buffer(g_layer); }

/* The whole screen, as the font clip. A helper rather than a compound literal
 * so the call sites stay in the C89 form the ARM toolchain is given. */
static VxpeRectI screen_clip(void)
{
    VxpeRectI r;
    r.x = 0; r.y = 0; r.w = (int16_t)SW; r.h = (int16_t)SH;
    return r;
}

/* --- tables built once at boot ------------------------------------------ */
static void build_merge_lut(void)
{
    int bg, sp;
    /* The reference's rules (render.c:120-139), minus the palette-line bits it
     * needs for SMS vs GG: colour 0 is a hole, a pixel already carrying a
     * sprite keeps it, so the first sprite drawn wins a collision. */
    for (bg = 0; bg < 64; ++bg) {
        for (sp = 0; sp < 32; ++sp) {
            if (sp == 0) g_merge[bg][sp] = (uint8_t)bg;
            else if (bg & PG_MERGE_SPRITE) g_merge[bg][sp] = (uint8_t)bg;
            else g_merge[bg][sp] = (uint8_t)(sp | PG_MERGE_SPRITE);
        }
    }
}

static void build_scale_lut(void)
{
    int i;
    /* render.c:143-153 in visible-window form: the reference adds 48 and 24
     * because it indexes the VDP's 256x192 buffer, and this frame already is
     * the 160x144 window inside it.
     *
     * The X table is the identity - 160 columns picked out of 160 - because the
     * panel now spans the plane's whole width, so the reference's horizontal
     * subsample has nothing left to do. The Y table stays a real pick: 128 rows
     * out of 144, i.e. every row advances 1.125 source rows. */
    for (i = 0; i < LCD_W; ++i) {
        g_sx[i] = (uint8_t)i;
    }
    for (i = 0; i < LCD_H; ++i) {
        g_sy[i] = (uint8_t)((i * FH) / LCD_H);
    }
}

static void build_tile_flags(void)
{
    memset(g_tile_solid, 0, sizeof g_tile_solid);
    memset(g_tile_hazard, 0, sizeof g_tile_hazard);
    g_tile_solid[PG_T_STONE_TOP] = 1;
    g_tile_solid[PG_T_STONE] = 1;
    g_tile_solid[PG_T_BRICK] = 1;
    g_tile_solid[PG_T_METAL] = 1;
    g_tile_solid[PG_T_CRATE] = 1;
    g_tile_solid[PG_T_PILLAR] = 1;
    g_tile_hazard[PG_T_SPIKE] = 1;
    g_tile_hazard[PG_T_WATER] = 1;
}

/* --- level --------------------------------------------------------------- */
static void level_build(void)
{
    int i, c, r;
    for (i = 0; i < LVL_W * LVL_H; ++i) g_lvl[i] = AIR;
    for (i = 0; i < N_RUN; ++i) {
        const Run* g = &RUNS[i];
        for (c = g->c0; c <= g->c1; ++c)
            for (r = g->top; r < LVL_H; ++r)
                g_lvl[r * LVL_W + c] = (uint8_t)((r == g->top) ? PG_T_STONE_TOP
                                                        : PG_T_STONE);
    }
    for (i = 0; i < N_SPIKE; ++i)
        for (c = SPIKES[i].c0; c <= SPIKES[i].c1; ++c)
            g_lvl[SPIKES[i].row * LVL_W + c] = PG_T_SPIKE;
    for (i = 0; i < N_WATER; ++i)
        for (c = WATER[i].c0; c <= WATER[i].c1; ++c)
            g_lvl[WATER[i].row * LVL_W + c] = PG_T_WATER;
    for (i = 0; i < N_LEDGE; ++i)
        for (c = LEDGES[i].c0; c <= LEDGES[i].c1; ++c)
            g_lvl[LEDGES[i].row * LVL_W + c] = PG_T_METAL;
    for (i = 0; i < N_CRATE; ++i)
        g_lvl[CRATES[i].row * LVL_W + CRATES[i].c0] = PG_T_CRATE;
    /* ladder up to the high shelf, and the door at the end of the court */
    for (r = 12; r <= 14; ++r) g_lvl[r * LVL_W + 30] = PG_T_LADDER;
    g_lvl[12 * LVL_W + 62] = PG_T_DOOR;
    g_lvl[13 * LVL_W + 62] = PG_T_DOOR;

    g_n_slime = 0;
    for (i = 0; i < N_RUN && g_n_slime < MAX_SLIME; ++i) {
        if (RUNS[i].c1 - RUNS[i].c0 < 4) continue;
        g_slimes[g_n_slime].x_q8 = (int16_t)((RUNS[i].c0 + 3) * 8 * 256);
        g_slimes[g_n_slime].y_q8 = (int16_t)((RUNS[i].top * 8 - 12) * 256);
        g_slimes[g_n_slime].dir = -1;
        g_slimes[g_n_slime].alive = 1;
        ++g_n_slime;
    }
    g_n_pick = 0;
    for (i = 0; i < N_RUN && g_n_pick < MAX_PICK; ++i) {
        g_picks[g_n_pick].x = (int16_t)((RUNS[i].c0 + 2) * 8);
        g_picks[g_n_pick].y = (int16_t)(RUNS[i].top * 8 - 22);
        g_picks[g_n_pick].kind = PG_SP_GEM;
        g_picks[g_n_pick].taken = 0;
        ++g_n_pick;
        g_picks[g_n_pick].x = (int16_t)((RUNS[i].c0 + 5) * 8);
        g_picks[g_n_pick].y = (int16_t)(RUNS[i].top * 8 - 22);
        g_picks[g_n_pick].kind = PG_SP_COIN;
        g_picks[g_n_pick].taken = 0;
        ++g_n_pick;
    }
}

static void put_char(char* s, int* n, int cap, char c)
{
    if (*n < cap - 1) { s[(*n)++] = c; s[*n] = 0; }
}

static void fmt_value(char* s, int cap, int v)
{
    char tmp[8];
    int n = 0, i = 0, k;
    if (v < 0) v = 0;
    if (v == 0) tmp[n++] = '0';
    while (v > 0) { tmp[n++] = (char)('0' + v % 10); v /= 10; }
    for (k = n - 1; k >= 0; --k) put_char(s, &i, cap, tmp[k]);
    put_char(s, &i, cap, 0);
}

/* --- the index plane ---------------------------------------------------- */
static void frame_fill_tile(const uint8_t* tile, int ox, int oy)
{
    int x, y;
    for (y = 0; y < PG_TILE; ++y) {
        int fy = oy + y;
        if (fy < 0 || fy >= FH) continue;
        for (x = 0; x < PG_TILE; ++x) {
            int fx = ox + x;
            if (fx >= 0 && fx < FW) g_frame[fy * FW + fx] = tile[y * PG_TILE + x];
        }
    }
}

static void frame_strip(const VxpeSpritePal* band, int scroll, int oy)
{
    int x, y;
    const int w = band->width;
    for (y = 0; y < band->height; ++y) {
        int fy = oy + y;
        const uint8_t* row;
        if (fy < 0 || fy >= FH) continue;
        row = band->index + (size_t)y * (size_t)w;
        for (x = 0; x < FW; ++x) {
            int src = (x + scroll) % w;
            if (src < 0) src += w;
            g_frame[fy * FW + x] = row[src];
        }
    }
}

static void frame_sprite(const VxpeSpritePal* sp, int ox, int oy, int flipx)
{
    int x, y;
    for (y = 0; y < sp->height; ++y) {
        int fy = oy + y;
        const uint8_t* row;
        if (fy < 0 || fy >= FH) continue;
        row = sp->index + (size_t)y * (size_t)sp->stride;
        for (x = 0; x < sp->width; ++x) {
            int fx = ox + x;
            uint8_t idx, *dst;
            if (fx < 0 || fx >= FW) continue;
            idx = row[flipx ? (sp->width - 1 - x) : x];
            if (idx == 0) continue;              /* colour 0 is the hole */
            dst = &g_frame[fy * FW + fx];
            *dst = g_merge[*dst][idx];
        }
    }
}

static void hud_text(const char* s, int ox, int oy, uint8_t ink)
{
    while (*s) {
        int slot = PG_DIGIT_SLOT(*s);
        if (slot >= 0) {
            const uint8_t* g = PG_DIGIT_IX + slot * PG_DIGIT_W * PG_DIGIT_H;
            int x, y;
            for (y = 0; y < PG_DIGIT_H; ++y) {
                int fy = oy + y;
                if (fy < 0 || fy >= FH) continue;
                for (x = 0; x < PG_DIGIT_W; ++x) {
                    int fx = ox + x;
                    if (fx < 0 || fx >= FW) continue;
                    if (g[y * PG_DIGIT_W + x])
                        g_frame[fy * FW + fx] = (uint8_t)(ink | PG_MERGE_SPRITE);
                }
            }
            ox += PG_DIGIT_ADV;
        }
        ++s;
    }
}

static void console_build(void)
{
    int col, row, i;
    const int cam = g_cam_x;

    /* the sky tile under everything, so a pit reads as air and not as noise */
    for (row = 0; row < FH / PG_TILE; ++row)
        for (col = 0; col < FW / PG_TILE + 1; ++col)
            frame_fill_tile(PG_TILE_IX + PG_T_SKY * PG_TILE * PG_TILE,
                            col * PG_TILE, row * PG_TILE);

    /* three parallax strips, stacked; each scrolls at its own rate */
    frame_strip(&PG_BAND_FAR_SPR,  cam / 4, 0);
    frame_strip(&PG_BAND_MID_SPR,  cam / 2, PG_BAND_FAR_H);
    frame_strip(&PG_BAND_NEAR_SPR, cam,     PG_BAND_FAR_H + PG_BAND_MID_H);

    /* the level: the 144-row window is exactly LVL_H tile rows tall, so every
     * row maps 1:1 and only the columns move with the camera */
    for (col = 0; col < FW / PG_TILE + 1; ++col) {
        int lc = (cam / PG_TILE) + col;
        if (lc < 0 || lc >= LVL_W) continue;
        for (row = 0; row < LVL_H; ++row) {
            uint8_t t = g_lvl[row * LVL_W + lc];
            if (t == AIR) continue;
            frame_fill_tile(PG_TILE_IX + t * PG_TILE * PG_TILE,
                            lc * PG_TILE - cam, row * PG_TILE);
        }
    }

    for (i = 0; i < g_n_pick; ++i) {
        if (g_picks[i].taken) continue;
        frame_sprite(&PG_SPRITES[g_picks[i].kind],
                     g_picks[i].x - cam, g_picks[i].y, 0);
    }
    for (i = 0; i < g_n_slime; ++i) {
        if (!g_slimes[i].alive) continue;
        frame_sprite(&PG_SPRITES[((g_anim >> 3) & 1) ? PG_SP_SLIME1 : PG_SP_SLIME0],
                     (g_slimes[i].x_q8 >> 8) - cam, (g_slimes[i].y_q8 >> 8),
                     g_slimes[i].dir > 0);
    }
    if (!(g_iframes && ((g_anim >> 2) & 1))) {     /* i-frame blink */
        int pose;
        if (!g_on_ground) pose = PG_SP_HERO_JUMP;
        else if (g_vx_q8 == 0) pose = PG_SP_HERO0;
        else pose = PG_SP_HERO0 + ((g_anim >> 3) & 3);
        frame_sprite(&PG_SPRITES[pose], (g_px_q8 >> 8) - cam, (g_py_q8 >> 8),
                     g_face < 0);
    }

    /* HUD last, and it carries the sprite flag: on a real Game Gear the score
     * is background, so nothing may overwrite it; setting the flag gets the
     * same result through the merge table. */
    for (i = 0; i < g_lives; ++i)
        frame_sprite(&PG_SPRITES[PG_SP_HEART], 2 + i * 10, 2, 0);
    {
        char buf[12];
        int n;
        fmt_value(buf, sizeof buf, g_time / 60);
        n = (int)strlen(buf);
        buf[n++] = ':';
        buf[n++] = (char)('0' + (g_time % 60) / 10);
        buf[n++] = (char)('0' + (g_time % 60) % 10);
        buf[n] = 0;
        hud_text(buf, 62, 2, PG_C_GOLD);
        fmt_value(buf, sizeof buf, g_score);
        hud_text(buf, FW - 6 - (int)strlen(buf) * PG_DIGIT_ADV, 2, PG_C_WHITE);
    }
}

/* --- presentation: index plane -> 160x128 panel -------------------------- */
static void lcd_present(uint16_t* fb)
{
    int i, j;
    if (g_mode == MODE_SCALED) {
        /* The reference blends the sampled pixel with its RIGHT neighbour
         * (render.c:273) because its X axis is the one being subsampled from 160
         * to 128. Here the panel is as wide as the plane, so X is a straight
         * copy and the resample lives on Y instead - the cheap-AA tap moves with
         * it and blends the picked row with the next one. g_sy tops out at 142,
         * so sy+1 can never run off the plane. */
        for (j = 0; j < LCD_H; ++j) {
            const uint8_t* row = g_frame + (size_t)g_sy[j] * FW;
            const uint8_t* nxt = row + FW;
            uint16_t* dst = fb + (size_t)(LCD_Y + j) * SW + LCD_X;
            for (i = 0; i < LCD_W; ++i) {
                int sx = g_sx[i];
                uint16_t a = g_pal.color[row[sx]];
                uint16_t b = g_pal.color[nxt[sx]];
                dst[i] = (a == b) ? a : (uint16_t)BLEND_50(a, b);
            }
        }
    } else {
        const int y0 = ANCHORS[g_anchor];
        for (j = 0; j < LCD_H; ++j) {
            const uint8_t* row = g_frame + (size_t)(y0 + j) * FW;
            uint16_t* dst = fb + (size_t)(LCD_Y + j) * SW + LCD_X;
            for (i = 0; i < LCD_W; ++i)
                dst[i] = g_pal.color[row[CROP_X + i]];
        }
    }
}

/* --- simulation ---------------------------------------------------------- */
static int solid_at_px(int px, int py)
{
    int c = px >> 3, r = py >> 3;
    uint8_t t;
    if (c < 0 || c >= LVL_W || r < 0) return 1;      /* walls and a lid */
    if (r >= LVL_H) return 0;                        /* the pit is open */
    t = g_lvl[r * LVL_W + c];
    return t != AIR && g_tile_solid[t];
}

static int rect_solid(int x0, int y0, int x1, int y1)
{
    int x, y;
    for (y = y0; y <= y1; ++y)
        for (x = x0; x <= x1; ++x)
            if (solid_at_px(x, y)) return 1;
    return 0;
}

static int rect_hazard(int x0, int y0, int x1, int y1)
{
    int x, y;
    for (y = y0; y <= y1; ++y)
        for (x = x0; x <= x1; ++x) {
            int c = x >> 3, r = y >> 3;
            uint8_t t;
            if (c < 0 || c >= LVL_W || r < 0 || r >= LVL_H) continue;
            t = g_lvl[r * LVL_W + c];
            if (t != AIR && g_tile_hazard[t]) return 1;
        }
    return 0;
}

static int hero_blocked(int32_t x_q8, int32_t y_q8)
{
    return rect_solid((x_q8 + BOX_L) >> 8, (y_q8 + BOX_T) >> 8,
                      (x_q8 + BOX_R) >> 8, (y_q8 + BOX_B) >> 8);
}

static void respawn(void)
{
    int i;
    g_px_q8 = 2 * 8 * 256;
    g_py_q8 = (14 * 8 - BOX_B - 1) * 256;
    g_vx_q8 = 0;
    g_vy_q8 = 0;
    g_cam_x = 0;
    g_face = 1;
    g_iframes = IFRAMES;
    for (i = 0; i < N_RUN && i < g_n_slime; ++i) {
        g_slimes[i].x_q8 = (int16_t)((RUNS[i].c0 + 3) * 8 * 256);
        g_slimes[i].y_q8 = (int16_t)((RUNS[i].top * 8 - 12) * 256);
        g_slimes[i].dir = -1;
        g_slimes[i].alive = 1;
    }
    for (i = 0; i < g_n_pick; ++i) g_picks[i].taken = 0;
}

static void hurt(void)
{
    if (g_iframes) return;
    if (g_lives > 0) --g_lives;
    g_blip[3] = 16;                          /* the noise channel takes the hit */
    g_iframes = IFRAMES;
    respawn();
}

static void sim_step(void)
{
    int8_t ax = vxpe_input_axis(&g_in, ACT_LEFT, ACT_RIGHT);
    int32_t nx;
    int x0, y0, x1, y1, i;

    g_vx_q8 = (int32_t)ax * RUN_Q8;
    if (ax) g_face = (ax > 0) ? 1 : -1;
    if ((vxpe_input_pressed(&g_in, ACT_ACT) || vxpe_input_pressed(&g_in, ACT_UP))
        && g_on_ground) {
        g_vy_q8 = JUMP_Q8;
        g_on_ground = 0;
        g_blip[0] = 14;                      /* tone 1 fires on the jump */
    }
    g_vy_q8 += GRAV_Q8;
    if (g_vy_q8 > VMAX_Q8) g_vy_q8 = VMAX_Q8;

    nx = g_px_q8 + g_vx_q8;
    if (nx < 0) nx = 0;
    if (nx > (int32_t)((LVL_W * 8 - HERO_W) * 256))
        nx = (int32_t)((LVL_W * 8 - HERO_W) * 256);
    if (!hero_blocked(nx, g_py_q8)) g_px_q8 = nx;

    nx = g_py_q8 + g_vy_q8;
    if (!hero_blocked(g_px_q8, nx)) {
        g_py_q8 = nx;
        g_on_ground = 0;
    } else {
        if (g_vy_q8 > 0) {
            g_on_ground = 1;
            if (g_vy_q8 > 512) g_blip[2] = 6;   /* tone 3: the landing thud */
        }
        g_vy_q8 = 0;
    }

    x0 = (g_px_q8 + BOX_L) >> 8;
    y0 = (g_py_q8 + BOX_T) >> 8;
    x1 = (g_px_q8 + BOX_R) >> 8;
    y1 = (g_py_q8 + BOX_B) >> 8;
    if (rect_hazard(x0, y0, x1, y1) || y0 > LVL_H * 8) hurt();

    /* the door at the end of the court */
    {
        int c = (g_px_q8 >> 8) + 8, r = (g_py_q8 >> 8) + 8;
        if (c < LVL_W && r < LVL_H && g_lvl[r * LVL_W + c] == PG_T_DOOR) {
            g_score += 1000;
            g_blip[1] = 16;
            respawn();
        }
    }

    for (i = 0; i < g_n_slime; ++i) {
        Ent* e = &g_slimes[i];
        int32_t step;
        if (!e->alive) continue;
        step = (int32_t)e->dir * 96;
        if (hero_blocked(e->x_q8 + step, e->y_q8)
            || !solid_at_px((e->x_q8 + step + ((e->dir > 0) ? 15 : 0)) >> 8,
                            (e->y_q8 + 12 + 1) >> 8)) {
            e->dir = (int8_t)-e->dir;
        } else {
            e->x_q8 = (int16_t)(e->x_q8 + step);
        }
        if (x1 >= (e->x_q8 >> 8) + 2 && x0 <= (e->x_q8 >> 8) + 13
            && y1 >= (e->y_q8 >> 8) + 2 && y0 <= (e->y_q8 >> 8) + 11) {
            if (g_vy_q8 > 0 && y1 < (e->y_q8 >> 8) + 7) {
                e->alive = 0;
                g_vy_q8 = JUMP_Q8 / 2;
                g_score += 200;
                g_blip[1] = 12;
            } else {
                hurt();
            }
        }
    }

    for (i = 0; i < g_n_pick; ++i) {
        Pick* p = &g_picks[i];
        if (p->taken) continue;
        if (x1 >= p->x && x0 <= p->x + 7 && y1 >= p->y && y0 <= p->y + 7) {
            p->taken = 1;
            g_score += (p->kind == PG_SP_GEM) ? 500 : 100;
            g_blip[p->kind == PG_SP_GEM ? 1 : 0] = 10;
        }
    }

    /* camera: follow with a dead zone, clamped to the level */
    {
        int want = (g_px_q8 >> 8) + 8 - FW / 2;
        if (want < 0) want = 0;
        if (want > LVL_W * 8 - FW) want = LVL_W * 8 - FW;
        g_cam_x = want;
    }

    if (g_iframes) --g_iframes;
    g_time_ms = (uint16_t)(g_time_ms + DT_MS);
    if (g_time_ms >= 1000) {
        g_time_ms = (uint16_t)(g_time_ms - 1000);
        if (g_time > 0) --g_time;
        else { g_time = TIME_START; hurt(); }
    }
}

/* The static card: one deterministic console frame, so a frame hash can guard
 * the presentation code the same way Surface2DLab's guards its primitives. */
static void card_enter(void)
{
    g_card = 1;
    g_mode = MODE_SCALED;
    g_anchor = 1;
    g_anim = 0;                            /* no tick dependence in the frame */
    g_start_flash = 0;
    respawn();
    g_px_q8 = 3 * 8 * 256;                  /* 24 px into the frame, cam at 0 */
    g_py_q8 = (14 * 8 - BOX_B - 1) * 256;
    g_cam_x = 0;
    g_face = 1;
    g_on_ground = 1;
    g_vx_q8 = 0;
    g_vy_q8 = 0;
    g_iframes = 0;
    g_score = 1240;
    g_time = TIME_START;
    g_lives = 2;
    g_blip[0] = 12;
    g_blip[1] = 7;
    g_blip[2] = 15;
    g_blip[3] = 4;
}

/* --- the shell ----------------------------------------------------------- */
static void side_keys(VxpeSurface565* s, uint16_t* fb, int x, int held,
                      int flash, const char* label)
{
    uint16_t body = held ? C_GOLD : (flash ? C_CYAN : C_SHELL_LO);
    vxpe2d_surface_fill_round_rect(s, x, SIDE_Y, SIDE_W, SIDE_H, 4, body);
    vxpe2d_surface_round_rect(s, x, SIDE_Y, SIDE_W, SIDE_H, 4, C_SHELL_HI);
    vxpe2d_surface_hline(s, x + 5, SIDE_Y + SIDE_H / 2, SIDE_W - 10,
                         held ? C_SHELL_LO : C_DIM);
    vxpe_font_draw(fb, SW, SH, x + 7, SIDE_Y - 11, label, &g_st_hint,
                   screen_clip());
}

static void shell_draw(uint16_t* fb)
{
    VxpeSurface565 s;
    int i, hl;
    char buf[24];

    vxpe2d_surface_init(&s, fb, SW, SH, 0);

    vxpe2d_surface_fill_round_rect(&s, 4, 4, SW - 8, SH - 8, 14, C_SHELL);
    vxpe2d_surface_round_rect(&s, 4, 4, SW - 8, SH - 8, 14, C_SHELL_HI);
    vxpe2d_surface_round_rect(&s, 6, 6, SW - 12, SH - 12, 12, C_SHELL_LO);

    /* bezel, then the glow that the Game Gear palette has to cover */
    vxpe2d_surface_fill_round_rect(&s, BEZEL_X, BEZEL_Y, BEZEL_W, BEZEL_H, 6,
                                   C_BEZEL);
    vxpe2d_surface_round_rect(&s, BEZEL_X - 1, BEZEL_Y - 1, BEZEL_W + 2,
                              BEZEL_H + 2, 7, C_SHELL_HI);
    vxpe2d_gradient_vertical(fb, SW, SH, BEZEL_X + 4, BEZEL_Y - 5, BEZEL_W - 8, 5,
                             vxpe2d_rgb565(4, 6, 10),
                             vxpe2d_rgb565(150, 170, 210));
    /* Posterising the glow back onto the 32-colour palette with a Bayer
     * threshold is VxpPalette2D's job, and it is the same constraint the
     * console itself lives under - the shell and the picture agree. */
    vxpe_pal_lock_rect_dither(&g_pal, &g_palc, fb, SW, SH, BEZEL_X + 4,
                              BEZEL_Y - 5, BEZEL_W - 8, 5);

    vxpe_font_draw(fb, SW, SH, BEZEL_X + 2, 6, "POCKET GEAR", &g_st_title,
                   screen_clip());

    /* the PSG panel: four channels, fed by the game's own event blips */
    vxpe2d_surface_fill_round_rect(&s, PSG_X, PSG_Y, PSG_W, PSG_H, 3, C_BEZEL);
    vxpe2d_surface_round_rect(&s, PSG_X, PSG_Y, PSG_W, PSG_H, 3, C_SHELL_HI);
    vxpe2d_surface_hline(&s, PSG_X + 2, PSG_Y + PSG_H - 4, PSG_W - 4, C_SHELL_LO);
    for (i = 0; i < 4; ++i) {
        int h = g_blip[i];
        int x = PSG_X + 6 + i * 22;
        vxpe2d_surface_fill_rect(&s, x, PSG_Y + PSG_H - 5 - h, 14, h,
                                 i == 3 ? C_DIM : C_CYAN);
        vxpe2d_surface_hline(&s, x, PSG_Y + PSG_H - 5 - h, 14, C_INK);
    }
    vxpe_font_draw(fb, SW, SH, PSG_X + 96, PSG_Y + 2, "T1 T2 T3 N", &g_st_hint,
                   screen_clip());
    vxpe_font_draw(fb, SW, SH, PSG_X + 96, PSG_Y + 13, "PSG", &g_st_hint,
                   screen_clip());

    /* the mode chip doubles as the pen target for the LFT+RGT combo */
    vxpe2d_surface_fill_round_rect(&s, CHIP_X, CHIP_Y, CHIP_W, CHIP_H, 3,
                                   C_SHELL_LO);
    vxpe2d_surface_round_rect(&s, CHIP_X, CHIP_Y, CHIP_W, CHIP_H, 3,
                              C_SHELL_HI);
    if (g_mode == MODE_SCALED) {
        vxpe_font_draw(fb, SW, SH, CHIP_X + 6, CHIP_Y + 3, "SCALED Y144>128",
                       &g_st_hint, screen_clip());
    } else {
        const char* label = "CROP 1:1 Y=";
        fmt_value(buf, sizeof buf, ANCHORS[g_anchor]);
        vxpe_font_draw(fb, SW, SH, CHIP_X + 6, CHIP_Y + 3, label, &g_st_hint,
                       screen_clip());
        vxpe_font_draw(fb, SW, SH,
                       CHIP_X + 7 + vxpe_font_measure(label, &g_st_hint),
                       CHIP_Y + 3, buf, &g_st_hint, screen_clip());
    }
    if (g_card) {
        vxpe_font_draw(fb, SW, SH, CHIP_X + CHIP_W - 44, CHIP_Y + 3, "CARD",
                       &g_st_gold, screen_clip());
    }

    /* D-pad */
    vxpe2d_surface_fill_round_rect(&s, DPAD_CX - 14, DPAD_CY - DPAD_ARM, 28,
                                   2 * DPAD_ARM, 5, C_SHELL_LO);
    vxpe2d_surface_fill_round_rect(&s, DPAD_CX - DPAD_ARM, DPAD_CY - 14,
                                   2 * DPAD_ARM, 28, 5, C_SHELL_LO);
    vxpe2d_surface_fill_circle(&s, DPAD_CX, DPAD_CY, 7, C_SHELL);
    hl = vxpe_input_held(&g_in, ACT_UP) ? -1
       : (vxpe_input_held(&g_in, ACT_DOWN) ? 1 : 0);
    if (hl) {
        vxpe2d_surface_fill_rect(&s, DPAD_CX - 5,
                                 DPAD_CY + (hl > 0 ? 8 : -20), 10, 12,
                                 C_SHELL_HI);
    }
    hl = vxpe_input_held(&g_in, ACT_LEFT) ? -1
       : (vxpe_input_held(&g_in, ACT_RIGHT) ? 1 : 0);
    if (hl) {
        vxpe2d_surface_fill_rect(&s,
                                 DPAD_CX + (hl > 0 ? 8 : -20), DPAD_CY - 5,
                                 12, 10, C_SHELL_HI);
    }

    /* ACT / ESC */
    vxpe2d_surface_fill_circle(&s, BTN_ACT_X, BTN_ACT_Y, 12,
                               vxpe_input_held(&g_in, ACT_ACT) ? C_RED : C_SHELL_LO);
    vxpe2d_surface_circle(&s, BTN_ACT_X, BTN_ACT_Y, 12, C_SHELL_HI);
    vxpe2d_surface_fill_circle(&s, BTN_ESC_X, BTN_ESC_Y, 11,
                               vxpe_input_held(&g_in, ACT_ESC) ? C_GOLD : C_SHELL_LO);
    vxpe2d_surface_circle(&s, BTN_ESC_X, BTN_ESC_Y, 11, C_SHELL_HI);
    vxpe_font_draw(fb, SW, SH, BTN_ACT_X - 3, BTN_ACT_Y - 5, "A", &g_st_hint,
                   screen_clip());
    vxpe_font_draw(fb, SW, SH, BTN_ESC_X - 3, BTN_ESC_Y - 5, "B", &g_st_hint,
                   screen_clip());

    /* The reference maps the right side key to Start, so the shell lights RGT
     * cyan for the debounced flash and gold while it is actually held; LFT has
     * no single-key action at all (the dead PAUSE path). */
    side_keys(&s, fb, LFT_X, vxpe_input_held(&g_in, ACT_LFT), 0, "LFT");
    side_keys(&s, fb, RGT_X, vxpe_input_held(&g_in, ACT_RGT), g_start_flash,
              "RGT");

    /* the key legend, last so it sits over the shell and not the picture */
    vxpe_font_draw(fb, SW, SH, 14, LEGEND_Y, "7 CARD  0 ANCHOR  1+9 MODE",
                   &g_st_hint, screen_clip());
    /* The console's own geometry, right-aligned on the same row: the title row
     * is too narrow to hold both it and the display-font name without colliding. */
    vxpe_font_draw(fb, SW, SH,
                   SW - 14 - vxpe_font_measure("160x144", &g_st_hint),
                   LEGEND_Y, "160x144", &g_st_hint, screen_clip());

    /* Decay the blips unless the card froze the console: the fixture needs the
     * whole screen, shell included, to stop depending on the tick. */
    if (!g_card) {
        for (i = 0; i < 4; ++i) if (g_blip[i]) --g_blip[i];
    }
}

static void boot_title(uint16_t* fb)
{
    VxpeBlitPal op;
    /* Everything on the card is placed from the panel's centre line and measured
     * text, so the splash survives a panel resize without re-tuning numbers. */
    const int cx = LCD_X + LCD_W / 2;
    const int cy = LCD_Y + LCD_H / 2;
    int w;
    vxpe2d_fill_rect(fb, SW, SH, LCD_X, LCD_Y, LCD_W, LCD_H, C_BEZEL);
    /* The splash goes through the core's indexed blit rather than the console's
     * own merge writer, so the sample exercises both palette paths: vxpe_pal_blit
     * for a straight RGB565 sprite, frame_sprite for the index plane. */
    memset(&op, 0, sizeof op);
    op.dst_x = (int16_t)(cx - 30);
    op.dst_y = (int16_t)(LCD_Y + 18);
    op.tint565 = 0xFFFF;
    op.alpha = 255;
    op.blend = VXPE_BLEND_COPY;
    vxpe_pal_blit(fb, SW, SH, &PG_SPRITES[PG_SP_HERO0], &g_pal, &op);
    op.dst_x = (int16_t)(cx - 66);
    op.dst_y = (int16_t)(LCD_Y + 38);
    vxpe_pal_blit(fb, SW, SH, &PG_SPRITES[PG_SP_SLIME0], &g_pal, &op);
    op.dst_x = (int16_t)(cx + 22);
    op.dst_y = (int16_t)(LCD_Y + 42);
    vxpe_pal_blit(fb, SW, SH, &PG_SPRITES[PG_SP_GEM], &g_pal, &op);
    op.dst_x = (int16_t)(cx + 54);
    op.dst_y = (int16_t)(LCD_Y + 30);
    vxpe_pal_blit(fb, SW, SH, &PG_SPRITES[PG_SP_COIN], &g_pal, &op);
    w = vxpe_font_measure("POCKET GEAR", &g_st_title);
    vxpe_font_draw(fb, SW, SH, cx - w / 2, cy + 2, "POCKET GEAR",
                   &g_st_title, screen_clip());
    w = vxpe_font_measure("index 160x144", &g_st_hint);
    vxpe_font_draw(fb, SW, SH, cx - w / 2, cy + 18, "index 160x144",
                   &g_st_hint, screen_clip());
}

static void draw(void)
{
    uint16_t* fb = FB();
    if (!fb || g_layer < 0) return;

    vxpe2d_gradient_vertical(fb, SW, SH, 0, 0, SW, SH,
                             vxpe2d_rgb565(6, 8, 14), vxpe2d_rgb565(22, 26, 38));
    shell_draw(fb);
    if (g_tick < BOOT_TICKS) boot_title(fb);
    else {
        console_build();
        lcd_present(fb);
    }
    vm_graphic_flush_layer(&g_layer, 1);
}

/* --- the reference's side-button state machine --------------------------- */
static void side_buttons(void)
{
    int lft = vxpe_input_held(&g_in, ACT_LFT);
    int rgt = vxpe_input_held(&g_in, ACT_RGT);

    if (lft && rgt) {
        /* Both down: switch exactly once per hold, not once per frame. */
        if (!g_combo_handled) {
            g_mode = (g_mode == MODE_SCALED) ? MODE_CROP : MODE_SCALED;
            g_blip[3] = 16;
            g_combo_handled = 1;
        }
        g_side_timer = 0;
    } else if (!lft && !rgt) {
        g_combo_handled = 0;
        g_side_timer = 0;
    } else if (!g_combo_handled) {
        /* Only one side key: wait two frames first, so the tail of a combo
         * release cannot fire Start. LFT alone stays dead - upstream suppresses
         * PAUSE on Game Gear because the NMI resets the core mid-frame
         * (ESPboy_GameGear.ino:141). */
        if (g_side_timer < 2) ++g_side_timer;
        else if (rgt) { g_start_flash = 24; g_blip[1] = 8; }
    }
    if (g_start_flash) --g_start_flash;
}

static void tick(VMINT tid)
{
    (void)tid;
    ++g_tick;
    vxpe_input_update(&g_in, DT_MS);
    side_buttons();
    if (vxpe_input_pressed(&g_in, ACT_MODE)) {
        g_mode = (g_mode == MODE_SCALED) ? MODE_CROP : MODE_SCALED;
        vxpe_input_consume(&g_in, ACT_MODE);
    }
    if (vxpe_input_pressed(&g_in, ACT_ANCHOR)) {
        g_anchor = (g_anchor + 1) % 3;
        vxpe_input_consume(&g_in, ACT_ANCHOR);
    }
    if (vxpe_input_pressed(&g_in, ACT_CARD)) {
        if (g_card) g_card = 0;
        else card_enter();
        vxpe_input_consume(&g_in, ACT_CARD);
    }
    if (g_tick >= BOOT_TICKS && !g_card) {
        ++g_anim;
        sim_step();
    }
    draw();
    if (g_tick - g_cache_checkpoint >= 300) {
        (void)vxpe_cache_save(&g_tick, (uint32_t)sizeof(g_tick));
        g_cache_checkpoint = g_tick;
    }
}

static void fonts_init(void)
{
    vxpe_font_style_default(&g_st_hint);
    g_st_hint.font_id = VXPE_FONT_UI;
    g_st_hint.color565 = C_DIM;
    g_st_hint.shadow565 = vxpe2d_rgb565(0, 0, 0);

    vxpe_font_style_default(&g_st_gold);
    g_st_gold.font_id = VXPE_FONT_DISPLAY;
    g_st_gold.color565 = C_GOLD;
    g_st_gold.shadow565 = vxpe2d_rgb565(0, 0, 0);

    vxpe_font_style_default(&g_st_title);
    g_st_title.font_id = VXPE_FONT_DISPLAY;
    g_st_title.color565 = C_INK;
    g_st_title.shadow565 = vxpe2d_rgb565(20, 24, 40);
}

static void input_init(void)
{
    vxpe_input_init(&g_in);
    vxpe_input_bind(&g_in, ACT_LEFT,   VM_KEY_LEFT,  VM_KEY_NUM4, PEN_LEFT);
    vxpe_input_bind(&g_in, ACT_RIGHT,  VM_KEY_RIGHT, VM_KEY_NUM6, PEN_RIGHT);
    vxpe_input_bind(&g_in, ACT_UP,     VM_KEY_UP,    VM_KEY_NUM8, PEN_UP);
    vxpe_input_bind(&g_in, ACT_DOWN,   VM_KEY_DOWN,  VM_KEY_NUM2, PEN_DOWN);
    vxpe_input_bind(&g_in, ACT_ACT,    VM_KEY_OK,    VM_KEY_NUM5, PEN_ACT);
    vxpe_input_bind(&g_in, ACT_ESC,    VM_KEY_RIGHT_SOFTKEY, VM_KEY_NUM3, PEN_ESC);
    vxpe_input_bind(&g_in, ACT_LFT,    VM_KEY_NUM1,  VXPE_IN_KEY_NONE,
                    VXPE_IN_KEY_NONE);
    vxpe_input_bind(&g_in, ACT_RGT,    VM_KEY_NUM9,  VXPE_IN_KEY_NONE,
                    VXPE_IN_KEY_NONE);
    vxpe_input_bind(&g_in, ACT_MODE,   VM_KEY_LEFT_SOFTKEY, PEN_MODE,
                    VXPE_IN_KEY_NONE);
    vxpe_input_bind(&g_in, ACT_ANCHOR, VM_KEY_NUM0, VM_KEY_POUND, PEN_ANCHOR);
    vxpe_input_bind(&g_in, ACT_CARD,   VM_KEY_NUM7, VXPE_IN_KEY_NONE,
                    VXPE_IN_KEY_NONE);
}

static void start(void)
{
    if (g_layer < 0) {
        g_layer = vm_graphic_create_layer(0, 0,
            vm_graphic_get_screen_width(), vm_graphic_get_screen_height(), -1);
    }
    (void)vxpe_pal_from565(&g_pal, PG_PAL565, PG_PALETTE_N);
    vxpe_pal_cache_reset(&g_palc);
    build_merge_lut();
    build_scale_lut();
    build_tile_flags();
    level_build();
    respawn();
    g_card = 0;
    g_anim = 0;
    g_lives = 3;
    g_score = 0;
    fonts_init();
    input_init();
    vxpe_cache_init();
    if (g_timer < 0) g_timer = vm_create_timer(DT_MS, tick);
    draw();
}

static void stop(void)
{
    if (g_timer >= 0) { vm_delete_timer(g_timer); g_timer = -1; }
    (void)vxpe_cache_save(&g_tick, (uint32_t)sizeof(g_tick));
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

void handle_keyevt(VMINT event, VMINT keycode)
{
    if (event == VM_KEY_EVENT_DOWN || event == VM_KEY_EVENT_LONG_PRESS ||
        event == VM_KEY_EVENT_REPEAT) {
        if (keycode == VM_KEY_CLEAR || keycode == VM_KEY_BACK) {
            stop();
            vm_exit_app();
            return;
        }
        (void)vxpe_input_press(&g_in, (int16_t)keycode);
    } else if (event == VM_KEY_EVENT_UP) {
        (void)vxpe_input_release(&g_in, (int16_t)keycode);
    }
}

/* Tap regions, in the same order the shell draws them, so what the harness
 * presses is what the eye sees. */
static int pen_code(int x, int y)
{
    if (y >= LCD_Y && y < LCD_Y + LCD_H && x >= LCD_X && x < LCD_X + LCD_W)
        return -1;
    if (y >= PSG_Y && y < PSG_Y + PSG_H && x >= PSG_X && x < PSG_X + PSG_W)
        return PEN_ANCHOR;
    if (y >= CHIP_Y && y < CHIP_Y + CHIP_H && x >= CHIP_X && x < CHIP_X + CHIP_W)
        return PEN_MODE;
    if ((x - BTN_ACT_X) * (x - BTN_ACT_X) + (y - BTN_ACT_Y) * (y - BTN_ACT_Y) <= 169)
        return PEN_ACT;
    if ((x - BTN_ESC_X) * (x - BTN_ESC_X) + (y - BTN_ESC_Y) * (y - BTN_ESC_Y) <= 144)
        return PEN_ESC;
    if ((x - DPAD_CX) * (x - DPAD_CX) + (y - DPAD_CY) * (y - DPAD_CY) <= 1600) {
        int dx = x - DPAD_CX, dy = y - DPAD_CY;
        if (dx * dx > dy * dy) return dx < 0 ? PEN_LEFT : PEN_RIGHT;
        return dy < 0 ? PEN_UP : PEN_DOWN;
    }
    return -1;
}

static void pen_release(void)
{
    if (g_pen_code >= 0) {
        (void)vxpe_input_release(&g_in, (int16_t)g_pen_code);
        g_pen_code = -1;
    }
}

void handle_penevt(VMINT event, VMINT x, VMINT y)
{
    int code;
    if (event == VM_PEN_EVENT_RELEASE || event == VM_PEN_EVENT_ABORT) {
        pen_release();
        return;
    }
    code = pen_code((int)x, (int)y);
    if (code < 0) { pen_release(); return; }
    if (event == VM_PEN_EVENT_TAP) {
        (void)vxpe_input_press(&g_in, (int16_t)code);
        (void)vxpe_input_release(&g_in, (int16_t)code);
        return;
    }
    if (code != g_pen_code) {
        pen_release();
        g_pen_code = code;
        (void)vxpe_input_press(&g_in, (int16_t)code);
    }
}

void vm_main(void)
{
    vm_reg_sysevt_callback(handle_sysevt);
    vm_reg_keyboard_callback(handle_keyevt);
    vm_reg_pen_callback(handle_penevt);
}
