/* main.c - FixedPointLab: a 240x320 proof that the core's integer Q14 module
 * (graphics/VxpFixedQ14.h) can carry a whole per-pixel lighting pass on
 * ARMv5TE, which has no FPU and no hardware divide.
 *
 * The picture is a gas giant, drawn in two passes:
 *
 *   geometry  a 362-vertex sphere is built at startup with vxpe_q14_sin/cos,
 *             rotated every frame by a matrix composed with vxpe_q14_rot_y,
 *             vxpe_q14_rot_x, vxpe_q14_rot_z and vxpe_q14_mat3_mul, then
 *             rasterised by VxpSoft3D unlit into a 120x160 colour+depth pair
 *             and upscaled 2x (the Soft3DShowcase budget: a per-pixel pass on
 *             76 800 pixels does not fit a 50 ms tick, 19 200 does).
 *
 *   shading   for every pixel the depth buffer says belongs to the globe, the
 *             surface normal is reconstructed from a 1D table of |nz| built
 *             with vxpe_q14_isqrt, rotated into object space by the transpose
 *             of the model matrix (vxpe_q14_mat3_apply), turned into a
 *             latitude-band albedo and lit with integer Lambert + Blinn-Phong.
 *             The half vector is normalised once per frame with
 *             vxpe_q14_isqrt; the pixel loop divides nothing and allocates
 *             nothing.
 *
 * The strip under the globe is the second proof, and it is read rather than
 * hashed: a unit circle plotted from 256 vxpe_q14_sin/cos samples, the same
 * sine as a graph, the model matrix's basis vectors applied to the unit axes
 * (equal length and right angles mean the matrix is orthonormal), and the
 * measured values the on-device selfcheck compares against known answers.
 *
 * Modes:
 *   LIVE  auto-spin, orbiting light, tick and FPS printed: frames differ.
 *   CARD  canonical pose and light, no tick, no FPS - a static fixture. Digits
 *         1..4 replace one stage with its identity (1 identity rotation,
 *         2 flat light, 3 no specular, 4 no per-pixel pass), so each stage is
 *         visibly load-bearing and the five frames are pairwise distinct.
 *
 * Keys: OK/left softkey flips modes; in CARD 1..4 toggle a stage and 0 clears
 * them; in LIVE 4/6 (or LEFT/RIGHT) yaw, 2/8 (or UP/DOWN) pitch, * toggles
 * auto-spin, 0 toggles the light orbit. CLEAR/BACK quits. Pen: a tap on the
 * globe toggles the per-pixel pass in CARD (auto-spin in LIVE); a tap anywhere
 * else flips modes.
 */
#include "vmsys.h"
#include "vmio.h"
#include "vmgraph.h"
#include "vmtimer.h"
#include "graphics/VxpRender2D.h"
#include "graphics/VxpPixelFont.h"
#include "graphics/VxpSoft3D.h"
#include "graphics/VxpFixedQ14.h"
#include <string.h>

#define SW 240
#define SH 320
#define LOW_W 120
#define LOW_H 160
#define DT_MS 50

#define RGB565(r, g, b) (VMUINT16)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))

/* --- the globe, in low-res pixels ---------------------------------------- */
#define SPH_R 500             /* world radius            */
#define SPH_CZ 1400           /* camera distance to centre */
#define SPH_LAT 16            /* rings between the poles */
#define SPH_LON 24            /* meridians               */
#define SPH_VMAX (2 + (SPH_LAT - 1) * SPH_LON)
#define SPH_FMAX (2 * SPH_LON + (SPH_LAT - 2) * SPH_LON * 2)
#define GCX 60                /* low-res centre          */
#define GCY 72
#define NTAB_MAX 4096         /* rs^2 + 1 fits with room */

#define AMBIENT 30
#define DIFFUSE 225           /* AMBIENT + DIFFUSE == 255 */
#define SPEC_T 14746          /* 0.90 in Q14             */
#define SPEC_R 70
#define SPEC_G 95
#define SPEC_B 125

/* --- strip under the globe ------------------------------------------------ */
#define PLATE_Y 236
#define CIRC_X 6
#define CIRC_Y 241
#define CIRC_W 52
#define AXIS_X 64
#define AXIS_Y 241
#define AXIS_W 52
#define SINE_X 122
#define SINE_Y 241
#define SINE_W 112
#define SINE_H 52
#define SINE_N 104
#define SINE_AMP 17
#define ROW1_Y 297
#define ROW2_Y 307

/* --- chrome --------------------------------------------------------------- */
#define HEAD_H 30
#define C_BG       RGB565(6, 8, 16)
#define C_PLATE    RGB565(10, 14, 26)
#define C_EDGE     RGB565(52, 64, 88)
#define C_INK      RGB565(226, 232, 244)
#define C_ACCENT   RGB565(248, 214, 110)
#define C_DIM      RGB565(128, 142, 168)
#define C_WARN     RGB565(240, 88, 84)
#define C_X        RGB565(236, 96, 92)
#define C_Y        RGB565(120, 230, 140)
#define C_Z        RGB565(110, 170, 250)
#define C_SKY_TOP  RGB565(12, 16, 38)
#define C_SKY_BOT  RGB565(3, 5, 12)

/* --- state ---------------------------------------------------------------- */
static VMINT g_layer = -1;
static VMINT g_timer = -1;
static int g_card;                 /* 0 = live, 1 = static fixture       */
static unsigned g_off;             /* card: bit i = stage i replaced     */
static unsigned g_check;           /* startup selfcheck failure bits     */
static int g_auto = 1;             /* live: auto-spin                    */
static int g_light_orbit = 1;      /* live: light azimuth advances       */
static int g_tick;                 /* live: frames since start           */
static int g_fps;
static int g_frames;
static uint32_t g_fps_mark;
static uint16_t g_yaw;             /* live pose, Q16                     */
static int g_pitch;
static uint16_t g_az;              /* live light azimuth, Q16            */

static uint16_t g_low[LOW_W * LOW_H];
static uint16_t g_depth[LOW_W * LOW_H];
static VxpeSoft3DTarget g_target;
static VxpeSoft3DCamera g_cam;
static VxpeSoft3DMaterial g_mat;

static VxpeSoft3DVertex g_verts[SPH_VMAX];
static VxpeSoft3DVertex g_draw[SPH_VMAX];
static uint16_t g_idx[SPH_FMAX * 3];
static uint16_t g_ntab[NTAB_MAX];
static int g_rs;                   /* globe radius in low-res pixels     */
static int g_rs2;
static int g_inv;                  /* 65536 / rs                         */

static int32_t g_m[9];             /* model matrix, object -> camera     */
static int32_t g_mt[9];            /* transpose, camera -> object        */
static int32_t g_light[3];         /* toward the light, Q14              */
static int32_t g_half[3];          /* Blinn-Phong half vector, Q14       */

static uint8_t g_star_x[40], g_star_y[40], g_star_b[40];
static uint16_t g_sine_angle[SINE_N];

static VxpeFontStyle g_st_font, g_st_tag, g_st_read, g_st_warn;

/* The canonical card: a tilted pose and the kit's default light. */
#define CARD_YAW   VXPE_Q14_DEG(40)
#define CARD_PITCH VXPE_Q14_DEG(18)
#define CARD_TILT  ((uint16_t)(65536u - VXPE_Q14_DEG(12)))
#define CARD_AZ    ((uint16_t)(65536u - VXPE_Q14_DEG(45)))
#define CARD_EL    VXPE_Q14_DEG(16)
#define LIVE_TILT  ((uint16_t)(65536u - VXPE_Q14_DEG(12)))
#define LIVE_EL    VXPE_Q14_DEG(16)

/* --- selfcheck bits ------------------------------------------------------- */
#define CHK_SIN   0x0001u
#define CHK_COS   0x0002u
#define CHK_CARD  0x0004u
#define CHK_ISQRT 0x0008u
#define CHK_MAT   0x0010u
#define CHK_TABLE 0x0020u
#define CHK_TEXT  0x0040u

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

static void fb_fill(uint16_t* fb, int x, int y, int w, int h, uint16_t c)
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

static void plot(uint16_t* fb, int x, int y, uint16_t c)
{
    if ((unsigned)x < (unsigned)SW && (unsigned)y < (unsigned)SH)
        fb[y * SW + x] = c;
}

/* Integer Bresenham; the strip only draws spokes a couple of dozen pixels
 * long, at most three times per frame. */
static void line(uint16_t* fb, int x0, int y0, int x1, int y1, uint16_t c)
{
    int dx = x1 - x0, dy = y1 - y0;
    int sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    int err = ax - ay;
    for (;;) {
        int e2;
        plot(fb, x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        e2 = 2 * err;
        if (e2 > -ay) { err -= ay; x0 += sx; }
        if (e2 < ax) { err += ax; y0 += sy; }
    }
}

static void box(uint16_t* fb, int x, int y, int w, int h)
{
    fb_fill(fb, x, y, w, 1, C_EDGE);
    fb_fill(fb, x, y + h - 1, w, 1, C_EDGE);
    fb_fill(fb, x, y, 1, h, C_EDGE);
    fb_fill(fb, x + w - 1, y, 1, h, C_EDGE);
}

/* --- Q14 setup ------------------------------------------------------------ */
static void model_build(uint16_t yaw, uint16_t pitch, uint16_t tilt)
{
    int32_t ry[9], rx[9], rz[9], tmp[9];
    int i;
    if (g_off & 1u) {
        /* Identity rotation: same drawing path, no trig in the model. */
        for (i = 0; i < 9; ++i) g_m[i] = (i % 4 == 0) ? VXPE_Q14_ONE : 0;
    } else {
        vxpe_q14_rot_y(yaw, ry);
        vxpe_q14_rot_x(pitch, rx);
        vxpe_q14_rot_z(tilt, rz);
        vxpe_q14_mat3_mul(ry, rx, tmp);
        vxpe_q14_mat3_mul(tmp, rz, g_m);
    }
    g_mt[0] = g_m[0]; g_mt[1] = g_m[3]; g_mt[2] = g_m[6];
    g_mt[3] = g_m[1]; g_mt[4] = g_m[4]; g_mt[5] = g_m[7];
    g_mt[6] = g_m[2]; g_mt[7] = g_m[5]; g_mt[8] = g_m[8];
}

static int32_t q14_norm3(int32_t x, int32_t y, int32_t z, int32_t* out)
{
    const uint32_t q = (uint32_t)(x * x + y * y + z * z);
    uint32_t n = vxpe_q14_isqrt(q);
    if (n == 0) n = 1;
    /* int32: |component| <= 32768, so * 16384 stays below 2^31 and this is one
     * __aeabi_idiv per call, not the 64-bit divide libgcc would pull in. */
    out[0] = (x * VXPE_Q14_ONE) / (int32_t)n;
    out[1] = (y * VXPE_Q14_ONE) / (int32_t)n;
    out[2] = (z * VXPE_Q14_ONE) / (int32_t)n;
    return (int32_t)n;
}

static void light_build(uint16_t az, uint16_t el)
{
    const int32_t ce = vxpe_q14_cos(el);
    const int32_t se = vxpe_q14_sin(el);
    const int32_t sa = vxpe_q14_sin(az);
    const int32_t ca = vxpe_q14_cos(az);
    int32_t l[3], h[3];
    l[0] = (ce * sa) >> 14;
    l[1] = se;
    l[2] = -((ce * ca) >> 14);
    (void)q14_norm3(l[0], l[1], l[2], g_light);
    /* V = (0, 0, -1): the camera looks along +Z, so the view vector points
     * back at it. H = normalize(L + V), one isqrt and three divides per frame;
     * the pixel loop only uses the result. */
    h[0] = g_light[0];
    h[1] = g_light[1];
    h[2] = g_light[2] - VXPE_Q14_ONE;
    (void)q14_norm3(h[0], h[1], h[2], g_half);
}

static void ntab_build(void)
{
    const int cz2 = SPH_CZ * SPH_CZ - SPH_R * SPH_R;
    const int rim = (int)vxpe_q14_isqrt((uint32_t)cz2);
    const int focal = LOW_W;
    int d2;
    g_rs = (focal * SPH_R + rim / 2) / rim;
    g_rs2 = g_rs * g_rs;
    g_inv = 65536 / g_rs;
    for (d2 = 0; d2 <= g_rs2; ++d2) {
        uint32_t r = (uint32_t)(((g_rs2 - d2) << 16) / g_rs2);
        g_ntab[d2] = (uint16_t)vxpe_q14_isqrt(r);
    }
}

/* --- sphere mesh ---------------------------------------------------------- */
static void mesh_build(void)
{
    const int step_lat = 32768 / SPH_LAT;
    int i, j, f = 0;

    memset(g_verts, 0, sizeof(g_verts));
    g_verts[0].position.y = -SPH_R;               /* south pole */
    g_verts[1].position.y = SPH_R;                /* north pole */

    for (i = 1; i < SPH_LAT; ++i) {
        const uint16_t lat = (uint16_t)(-VXPE_Q14_QUARTER + i * step_lat);
        const int32_t cl = vxpe_q14_cos(lat);
        const int32_t sl = vxpe_q14_sin(lat);
        for (j = 0; j < SPH_LON; ++j) {
            const uint16_t lon = (uint16_t)(((uint32_t)j * 65536u) / SPH_LON);
            const int32_t co = vxpe_q14_cos(lon);
            const int32_t so = vxpe_q14_sin(lon);
            const int32_t nx = (cl * co) >> 14;
            const int32_t nz = (cl * so) >> 14;
            const int v = 2 + (i - 1) * SPH_LON + j;
            g_verts[v].position.x = (nx * SPH_R) >> 14;
            g_verts[v].position.y = (sl * SPH_R) >> 14;
            g_verts[v].position.z = (nz * SPH_R) >> 14;
        }
    }

    for (j = 0; j < SPH_LON; ++j) {
        const int a = 2 + j;
        const int b = 2 + (j + 1) % SPH_LON;
        g_idx[f++] = 0; g_idx[f++] = (uint16_t)a; g_idx[f++] = (uint16_t)b;
    }
    for (i = 1; i < SPH_LAT - 1; ++i) {
        const int base = 2 + (i - 1) * SPH_LON;
        const int next = base + SPH_LON;
        for (j = 0; j < SPH_LON; ++j) {
            const int a = base + j;
            const int b = base + (j + 1) % SPH_LON;
            const int c = next + j;
            const int d = next + (j + 1) % SPH_LON;
            g_idx[f++] = (uint16_t)a; g_idx[f++] = (uint16_t)b; g_idx[f++] = (uint16_t)d;
            g_idx[f++] = (uint16_t)a; g_idx[f++] = (uint16_t)d; g_idx[f++] = (uint16_t)c;
        }
    }
    {
        const int base = 2 + (SPH_LAT - 2) * SPH_LON;
        for (j = 0; j < SPH_LON; ++j) {
            const int a = base + j;
            const int b = base + (j + 1) % SPH_LON;
            g_idx[f++] = 1; g_idx[f++] = (uint16_t)b; g_idx[f++] = (uint16_t)a;
        }
    }
}

/* --- the per-pixel pass --------------------------------------------------- */
static const uint8_t BAND_RGB[6][3] = {
    { 26, 40, 96 }, { 36, 72, 140 }, { 70, 120, 176 },
    { 214, 196, 150 }, { 226, 150, 82 }, { 158, 84, 66 }
};
static const uint8_t BAND_SPEC[6] = { 255, 255, 0, 0, 0, 0 };

static void shade_globe(void)
{
    int y;
    const int spec_on = (g_off & 4u) ? 0 : 1;
    const int light_on = (g_off & 2u) ? 0 : 1;

    if (g_off & 8u) return;          /* stage 4: the pass never runs */

    for (y = GCY - g_rs; y <= GCY + g_rs; ++y) {
        const int dy = y - GCY;
        const int dy2 = dy * dy;
        int x;
        for (x = GCX - g_rs; x <= GCX + g_rs; ++x) {
            const int dx = x - GCX;
            const int d2 = dx * dx + dy2;
            int idx, nx, ny, nz, nz8, ndl, sh, band, cell, br, bg, bb;
            int r, g, b;
            int32_t o[3];

            if (d2 > g_rs2) continue;
            idx = y * LOW_W + x;
            if (g_depth[idx] == 0xFFFF) continue;

            nz8 = (int)g_ntab[d2];
            nx = (dx * g_inv) >> 2;
            ny = (-dy * g_inv) >> 2;
            nz = -(nz8 << 6);
            vxpe_q14_mat3_apply(g_mt, nx, ny, nz, o);

            band = ((o[1] + VXPE_Q14_ONE) * 6) >> 15;
            if (band < 0) band = 0;
            if (band > 5) band = 5;
            cell = (((o[0] + VXPE_Q14_ONE) >> 12) ^
                    ((o[1] + VXPE_Q14_ONE) >> 12) ^
                    ((o[2] + VXPE_Q14_ONE) >> 12)) & 1;
            br = BAND_RGB[band][0] + (cell ? 12 : 0);
            bg = BAND_RGB[band][1] + (cell ? 12 : 0);
            bb = BAND_RGB[band][2] + (cell ? 12 : 0);

            ndl = (nx * g_light[0] + ny * g_light[1] + nz * g_light[2]) >> 14;
            if (ndl < 0) ndl = 0;
            sh = light_on ? (AMBIENT + ((DIFFUSE * ndl) >> 14)) : 240;

            r = (br * (sh + 1)) >> 8;
            g = (bg * (sh + 1)) >> 8;
            b = (bb * (sh + 1)) >> 8;

            if (spec_on && light_on && BAND_SPEC[band]) {
                const int ndh = (nx * g_half[0] + ny * g_half[1] +
                                 nz * g_half[2]) >> 14;
                if (ndh > SPEC_T) {
                    int t8 = ((ndh - SPEC_T) * 273) >> 10;
                    int t2, t4;
                    if (t8 > 255) t8 = 255;
                    t2 = (t8 * t8) >> 8;
                    t4 = (t2 * t2) >> 8;
                    r += (t4 * SPEC_R) >> 8;
                    g += (t4 * SPEC_G) >> 8;
                    b += (t4 * SPEC_B) >> 8;
                }
            }
            if (ndl > 0) {
                const int rim = 256 - nz8;
                const int rim2 = (rim * rim) >> 8;
                r += (rim2 * 10) >> 8;
                g += (rim2 * 24) >> 8;
                b += (rim2 * 40) >> 8;
            }
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b > 255) b = 255;
            g_low[idx] = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
        }
    }
}

/* --- scene at 120x160 ----------------------------------------------------- */
static void stars_init(void)
{
    uint32_t s = 0x5EED1234u;
    int i;
    for (i = 0; i < 40; ++i) {
        s = s * 1664525u + 1013904223u;
        g_star_x[i] = (uint8_t)((s >> 16) % LOW_W);
        s = s * 1664525u + 1013904223u;
        g_star_y[i] = (uint8_t)((s >> 16) % LOW_H);
        g_star_b[i] = (uint8_t)(70 + ((s >> 8) % 90));
    }
}

static void scene_draw(void)
{
    int i;
    VxpeSoft3DMesh16 mesh;

    vxpe_soft3d_clear_depth(&g_target);
    vxpe2d_gradient_vertical(g_low, LOW_W, LOW_H, 0, 0, LOW_W, LOW_H,
                             C_SKY_TOP, C_SKY_BOT);

    if (g_card) {
        model_build(CARD_YAW, CARD_PITCH, CARD_TILT);
        light_build(CARD_AZ, CARD_EL);
    } else {
        model_build(g_yaw, (uint16_t)g_pitch, LIVE_TILT);
        light_build(g_az, LIVE_EL);
    }

    for (i = 0; i < SPH_VMAX; ++i) {
        int32_t p[3];
        vxpe_q14_mat3_apply(g_m, g_verts[i].position.x,
                            g_verts[i].position.y, g_verts[i].position.z, p);
        g_draw[i].position.x = p[0];
        g_draw[i].position.y = p[1];
        g_draw[i].position.z = p[2] + SPH_CZ;
        g_draw[i].u_q8 = 0;
        g_draw[i].v_q8 = 0;
    }
    mesh.vertices = g_draw;
    mesh.indices = g_idx;
    mesh.illumination = NULL;         /* unlit: the pass below is the light */
    mesh.vertex_count = SPH_VMAX;
    mesh.face_count = SPH_FMAX;
    vxpe_soft3d_mesh16(&g_target, &g_cam, &mesh, NULL, &g_mat, NULL);

    for (i = 0; i < 40; ++i) {
        const int idx = g_star_y[i] * LOW_W + g_star_x[i];
        if (g_depth[idx] == 0xFFFF)
            g_low[idx] = RGB565(g_star_b[i], g_star_b[i],
                                (uint8_t)(g_star_b[i] + 24));
    }

    shade_globe();
}

/* --- strip: circle, basis, sine ------------------------------------------ */
static void circle_draw(uint16_t* fb)
{
    const int cx = CIRC_X + CIRC_W / 2;
    const int cy = CIRC_Y + CIRC_W / 2;
    const int rad = 21;
    int a;
    for (a = 0; a < 256; ++a) {
        const int32_t s = vxpe_q14_sin((uint16_t)(a << 8));
        const int32_t c = vxpe_q14_cos((uint16_t)(a << 8));
        plot(fb, cx + ((c * rad) >> 14), cy - ((s * rad) >> 14), C_ACCENT);
    }
}

static void basis_draw(uint16_t* fb)
{
    const int cx = AXIS_X + AXIS_W / 2;
    const int cy = AXIS_Y + AXIS_W / 2;
    const int sc = 22;
    int32_t v[3];
    vxpe_q14_mat3_apply(g_m, VXPE_Q14_ONE, 0, 0, v);
    line(fb, cx, cy, cx + ((v[0] * sc) >> 14), cy - ((v[1] * sc) >> 14), C_X);
    line(fb, cx, cy + 1, cx + ((v[0] * sc) >> 14), cy - ((v[1] * sc) >> 14) + 1, C_X);
    vxpe_q14_mat3_apply(g_m, 0, VXPE_Q14_ONE, 0, v);
    line(fb, cx, cy, cx + ((v[0] * sc) >> 14), cy - ((v[1] * sc) >> 14), C_Y);
    line(fb, cx, cy + 1, cx + ((v[0] * sc) >> 14), cy - ((v[1] * sc) >> 14) + 1, C_Y);
    vxpe_q14_mat3_apply(g_m, 0, 0, VXPE_Q14_ONE, v);
    line(fb, cx, cy, cx + ((v[0] * sc) >> 14), cy - ((v[1] * sc) >> 14), C_Z);
    line(fb, cx, cy + 1, cx + ((v[0] * sc) >> 14), cy - ((v[1] * sc) >> 14) + 1, C_Z);
    plot(fb, cx, cy, C_INK);
}

static void sine_draw(uint16_t* fb)
{
    const int x0 = SINE_X + 4;
    const int cy = SINE_Y + SINE_H / 2 - 1;
    int i, prev = cy;
    fb_fill(fb, x0, cy, SINE_N, 1, C_EDGE);
    for (i = 0; i < SINE_N; ++i) {
        const int y = cy - ((vxpe_q14_sin(g_sine_angle[i]) * SINE_AMP) >> 14);
        const int lo = y < prev ? y : prev;
        const int hi = y < prev ? prev : y;
        int yy;
        for (yy = lo; yy <= hi; ++yy) plot(fb, x0 + i, yy, C_ACCENT);
        prev = y;
    }
}

static int mat_ortho_error(void)
{
    int err = 0, i, j;
    for (i = 0; i < 3; ++i) {
        for (j = i; j < 3; ++j) {
            int32_t d = (g_m[i * 3] * g_m[j * 3] +
                         g_m[i * 3 + 1] * g_m[j * 3 + 1] +
                         g_m[i * 3 + 2] * g_m[j * 3 + 2]) >> 14;
            if (i == j) d -= VXPE_Q14_ONE;
            if (d < 0) d = -d;
            if (d > err) err = d;
        }
    }
    return err;
}

/* --- HUD ------------------------------------------------------------------ */
static void header_draw(uint16_t* fb)
{
    char line[48];
    int n = 0;

    fb_fill(fb, 0, 0, SW, HEAD_H, C_PLATE);
    fb_fill(fb, 0, HEAD_H - 1, SW, 1, C_EDGE);
    txt(fb, 6, 3, "FIXED POINT LAB", &g_st_font);
    txt(fb, 176, 6, "Q14 CORE", &g_st_tag);

    line[0] = 0;
    if (g_card) {
        const char* tag = "1234";
        int i;
        s_cat(line, (int)sizeof line, &n, "CARD off ");
        for (i = 0; i < 4; ++i)
            s_putc(line, (int)sizeof line, &n,
                   (g_off & (1u << i)) ? tag[i] : '.');
        s_cat(line, (int)sizeof line, &n, " keys 1-4 = stage off");
    } else {
        s_cat(line, (int)sizeof line, &n, "LIVE yaw ");
        s_num(line, (int)sizeof line, &n, (g_yaw * 360) >> 16);
        s_cat(line, (int)sizeof line, &n, " pitch ");
        s_num(line, (int)sizeof line, &n, (g_pitch * 360) >> 16);
        s_cat(line, (int)sizeof line, &n, " t ");
        s_num(line, (int)sizeof line, &n, g_tick);
        s_cat(line, (int)sizeof line, &n, " fps ");
        s_num(line, (int)sizeof line, &n, g_fps);
    }
    txt(fb, 6, 18, line, &g_st_read);
}

static void strip_draw(uint16_t* fb)
{
    char line[48];
    int n = 0;
    const int sin30 = (int)vxpe_q14_sin(VXPE_Q14_DEG(30));
    const int cos60 = (int)vxpe_q14_cos(VXPE_Q14_DEG(60));
    const int isq = (int)vxpe_q14_isqrt(1000000u);
    const int ortho = mat_ortho_error();

    fb_fill(fb, 0, PLATE_Y, SW, SH - PLATE_Y, C_PLATE);
    fb_fill(fb, 0, PLATE_Y, SW, 1, C_EDGE);
    box(fb, CIRC_X, CIRC_Y, CIRC_W, CIRC_W);
    box(fb, AXIS_X, AXIS_Y, AXIS_W, AXIS_W);
    box(fb, SINE_X, SINE_Y, SINE_W, SINE_H);
    circle_draw(fb);
    basis_draw(fb);
    sine_draw(fb);

    line[0] = 0;
    s_cat(line, (int)sizeof line, &n, "SIN30 ");
    s_num(line, (int)sizeof line, &n, sin30);
    s_cat(line, (int)sizeof line, &n, " COS60 ");
    s_num(line, (int)sizeof line, &n, cos60);
    s_cat(line, (int)sizeof line, &n, " ISQ ");
    s_num(line, (int)sizeof line, &n, isq);
    txt(fb, 6, ROW1_Y, line, g_check ? &g_st_warn : &g_st_read);

    n = 0; line[0] = 0;
    s_cat(line, (int)sizeof line, &n, "ORT ");
    s_num(line, (int)sizeof line, &n, ortho);
    s_cat(line, (int)sizeof line, &n, " CHK ");
    s_hex(line, (int)sizeof line, &n, g_check);
    s_cat(line, (int)sizeof line, &n, g_check ? " FAIL" : " OK");
    s_cat(line, (int)sizeof line, &n, "  XYZ=R/G/B");
    txt(fb, 6, ROW2_Y, line, g_check ? &g_st_warn : &g_st_read);
}

static void draw(void)
{
    uint16_t* fb = layer_fb();
    if (fb == NULL || g_layer < 0) return;
    scene_draw();
    vxpe2d_upscale2x565(fb, SW, SH, g_low, LOW_W, LOW_H);
    header_draw(fb);
    strip_draw(fb);
    vm_graphic_flush_layer(&g_layer, 1);
}

/* --- on-device selfcheck -------------------------------------------------- */
static void lab_selfcheck(void)
{
    int32_t m[9], id[9], mid[9], v[3];
    int i, prev;

    g_check = 0;

    if (vxpe_q14_sin(VXPE_Q14_DEG(30)) < 8188 ||
        vxpe_q14_sin(VXPE_Q14_DEG(30)) > 8196 ||
        vxpe_q14_sin(VXPE_Q14_DEG(150)) < 8188 ||
        vxpe_q14_sin(VXPE_Q14_DEG(150)) > 8196 ||
        vxpe_q14_sin(VXPE_Q14_DEG(210)) < -8196 ||
        vxpe_q14_sin(VXPE_Q14_DEG(210)) > -8188 ||
        vxpe_q14_sin(VXPE_Q14_DEG(330)) < -8196 ||
        vxpe_q14_sin(VXPE_Q14_DEG(330)) > -8188) {
        g_check |= CHK_SIN;
    }

    if (vxpe_q14_cos(0) != VXPE_Q14_ONE ||
        vxpe_q14_cos(VXPE_Q14_QUARTER) != 0 ||
        vxpe_q14_cos(VXPE_Q14_DEG(60)) < 8188 ||
        vxpe_q14_cos(VXPE_Q14_DEG(60)) > 8196 ||
        vxpe_q14_cos(VXPE_Q14_DEG(120)) < -8196 ||
        vxpe_q14_cos(VXPE_Q14_DEG(120)) > -8188) {
        g_check |= CHK_COS;
    }

    if (vxpe_q14_sin(0) != 0 || vxpe_q14_sin(VXPE_Q14_QUARTER) != VXPE_Q14_ONE ||
        vxpe_q14_sin(2 * VXPE_Q14_QUARTER) != 0 ||
        vxpe_q14_sin(3 * VXPE_Q14_QUARTER) != -VXPE_Q14_ONE ||
        vxpe_q14_sin_table[0] != 0 ||
        vxpe_q14_sin_table[64] != VXPE_Q14_ONE ||
        vxpe_q14_sin_table[128] != 0 ||
        vxpe_q14_sin_table[192] != -VXPE_Q14_ONE) {
        g_check |= CHK_CARD;
    }

    if (vxpe_q14_isqrt(0) != 0 || vxpe_q14_isqrt(2) != 1 ||
        vxpe_q14_isqrt(4) != 2 || vxpe_q14_isqrt(1000000u) != 1000 ||
        vxpe_q14_isqrt(1073741824u) != 32768u) {
        g_check |= CHK_ISQRT;
    }

    vxpe_q14_rot_y(VXPE_Q14_QUARTER, m);
    vxpe_q14_mat3_apply(m, 1000, 0, 0, v);
    if (v[0] != 0 || v[1] != 0 || v[2] != -1000) g_check |= CHK_MAT;
    vxpe_q14_rot_x(VXPE_Q14_QUARTER, m);
    vxpe_q14_mat3_apply(m, 0, 1000, 0, v);
    if (v[0] != 0 || v[1] != 0 || v[2] != 1000) g_check |= CHK_MAT;
    vxpe_q14_rot_y(0, m);
    vxpe_q14_rot_x(0, id);
    vxpe_q14_mat3_mul(m, id, mid);
    if (mid[0] != VXPE_Q14_ONE || mid[4] != VXPE_Q14_ONE ||
        mid[8] != VXPE_Q14_ONE || mid[1] != 0 || mid[3] != 0) {
        g_check |= CHK_MAT;
    }

    /* The first quadrant never steps back, and no angle leaves the Q14 range;
     * both follow from the table's five-term series, so a corrupted table
     * shows up here instead of in the picture. */
    prev = -VXPE_Q14_ONE - 1;
    for (i = 0; i <= 16384; i += 32) {
        const int s = (int)vxpe_q14_sin((uint16_t)i);
        if (s < prev) { g_check |= CHK_TABLE; break; }
        prev = s;
    }
    for (i = 0; i < 65536; i += 257) {
        const int s = (int)vxpe_q14_sin((uint16_t)i);
        if (s < -VXPE_Q14_ONE || s > VXPE_Q14_ONE) {
            g_check |= CHK_TABLE;
            break;
        }
    }

    if (vxpe_font_measure("LIVE yaw 355 pitch -60 t 99999 fps 99",
                          &g_st_read) > SW - 12 ||
        vxpe_font_measure("SIN30 8192 COS60 8192 ISQ 1000",
                          &g_st_read) > SW - 12 ||
        vxpe_font_measure("ORT 12 CHK 00FF FAIL  XYZ=R/G/B",
                          &g_st_read) > SW - 12) {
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
    if (!g_card) {
        if (g_auto) g_yaw = (uint16_t)(g_yaw + 219);
        if (g_light_orbit) g_az = (uint16_t)(g_az + 146);
    }
    /* uint32 differences, so the counter wrap is free and no 64-bit divide is
     * linked on a CPU that has neither an FPU nor a hardware divide. */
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
    if (g_card) {
        if (keycode == VM_KEY_NUM0) { g_off = 0; return; }
        if (keycode >= VM_KEY_NUM1 && keycode <= VM_KEY_NUM4) {
            g_off ^= 1u << (keycode - VM_KEY_NUM1);
            return;
        }
        return;
    }
    switch (keycode) {
    case VM_KEY_LEFT:
    case VM_KEY_NUM4: g_yaw = (uint16_t)(g_yaw - 436); break;
    case VM_KEY_RIGHT:
    case VM_KEY_NUM6: g_yaw = (uint16_t)(g_yaw + 436); break;
    case VM_KEY_UP:
    case VM_KEY_NUM2:
        g_pitch += 436;
        if (g_pitch > 10922) g_pitch = 10922;
        break;
    case VM_KEY_DOWN:
    case VM_KEY_NUM8:
        g_pitch -= 436;
        if (g_pitch < -10922) g_pitch = -10922;
        break;
    case VM_KEY_STAR: g_auto = g_auto ? 0 : 1; break;
    case VM_KEY_NUM0: g_light_orbit = g_light_orbit ? 0 : 1; break;
    default: break;
    }
}

void handle_penevt(VMINT event, VMINT x, VMINT y)
{
    if (event != VM_PEN_EVENT_TAP) return;
    {
        const int dx = (int)x - GCX * 2;
        const int dy = (int)y - GCY * 2;
        const int r = g_rs * 2;
        if (dx * dx + dy * dy <= r * r) {
            if (g_card) g_off ^= 8u;         /* same as key 4 */
            else g_auto = g_auto ? 0 : 1;
            return;
        }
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

static void start(void)
{
    int i;
    if (g_layer < 0) {
        g_layer = vm_graphic_create_layer(0, 0,
            vm_graphic_get_screen_width(), vm_graphic_get_screen_height(), -1);
    }
    fonts_init();
    stars_init();
    for (i = 0; i < SINE_N; ++i)
        g_sine_angle[i] = (uint16_t)(((uint32_t)i * 65536u) / SINE_N);

    ntab_build();
    mesh_build();

    memset(&g_target, 0, sizeof g_target);
    g_target.pixels = g_low;
    g_target.depth = g_depth;
    g_target.width = LOW_W;
    g_target.height = LOW_H;
    vxpe_soft3d_camera_init(&g_cam, LOW_W, LOW_H);
    g_cam.center_x = GCX;
    g_cam.horizon_y = GCY;
    g_cam.near_z = 8;
    g_cam.far_z = 60000;
    vxpe_soft3d_material_init(&g_mat, RGB565(40, 48, 64));
    g_mat.fog_near_z = 0;
    g_mat.fog_far_z = 0;
    g_mat.cull_backface = 0;     /* the depth buffer hides the far half */

    g_yaw = 0;
    g_pitch = 0;
    g_az = CARD_AZ;
    lab_selfcheck();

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
