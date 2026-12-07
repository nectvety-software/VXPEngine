/* scene3d.c - PrismSpire3D: a 240x320 sample for the VxpSoft3D rasteriser.
 *
 * What the scene is for
 * ---------------------
 * It is a deliberately small world that still makes the rasteriser walk every
 * path it has, so the sample doubles as a smoke test:
 *
 *   cylindrical wall   textured, flat light, texture wrap, distance fog
 *                      -> TexShader   (u/iz, v/iz, fog)
 *   pedestal slab      untextured, flat light
 *                      -> FlatShader  (no per-pixel divide at all)
 *   six pillars        untextured, per-vertex light (top bright, base dark)
 *                      -> GouraudShader (il/iz)
 *   the spire orb      textured, per-vertex light, back-face culled
 *                      -> TexGouraudShader (u/iz, v/iz, il/iz)
 *   eight glow orbs    camera-facing quads with an alpha channel
 *                      -> billboard, depth-tested against the pillars
 *
 * The camera only yaws (VxpeSoft3DCamera has no pitch), so every surface here
 * is vertical or curved: a horizontal floor would project to a single line.
 * The world is therefore a ring of scenery seen from the inside, and the depth
 * test does real work because pillars, orb and billboards all overlap.
 *
 * Budget
 * ------
 * The scene renders at half resolution (120x160) and main.c upscales 2x, which
 * is the documented way to keep a soft rasteriser inside an S30+ frame budget.
 * Colour + depth at that size is 76,800 bytes, and every buffer below is
 * static, so the frame loop allocates nothing.
 */
#include "scene3d.h"
#include "graphics/VxpSoft3D.h"

#include <string.h>

#define RGB565(r, g, b) \
    ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

/* ------------------------------------------------------------------ *
 * Q14 trigonometry
 *
 * The core works in Q14 (16384 == 1.0) and the handset has no FPU, so the
 * scene uses the same representation rather than pulling in libm. The table
 * holds one quadrant in 64 steps; the other three come from symmetry.
 * ------------------------------------------------------------------ */
static const int16_t k_sin_q14[65] = {
        0,   402,   804,  1205,  1606,  2006,  2404,  2801,
     3196,  3590,  3981,  4370,  4756,  5139,  5520,  5897,
     6270,  6639,  7005,  7366,  7723,  8076,  8423,  8765,
     9102,  9434,  9760, 10080, 10394, 10702, 11003, 11297,
    11585, 11866, 12140, 12406, 12665, 12916, 13160, 13395,
    13623, 13842, 14053, 14256, 14449, 14635, 14811, 14978,
    15137, 15286, 15426, 15557, 15679, 15791, 15893, 15986,
    16069, 16143, 16207, 16261, 16305, 16340, 16364, 16379,
    16384,
};

/* turn is a full circle in 65536 units, matching the core's angle type. */
static int32_t sin_q14(uint32_t turn) {
    uint32_t quad = turn >> 14;              /* 0..3 */
    uint32_t rest = turn & 16383u;           /* position inside the quadrant */
    uint32_t idx = (rest * 64u + 8192u) >> 14; /* nearest of 65 entries */
    int32_t v;
    if (idx > 64u) idx = 64u;
    switch (quad & 3u) {
    case 0:  v =  k_sin_q14[idx];         break;
    case 1:  v =  k_sin_q14[64u - idx];   break;
    case 2:  v = -k_sin_q14[idx];         break;
    default: v = -k_sin_q14[64u - idx];   break;
    }
    return v;
}

static int32_t cos_q14(uint32_t turn) {
    return sin_q14(turn + 16384u);
}

/* ------------------------------------------------------------------ *
 * Procedural textures
 *
 * The project is created from the blank template, which ships no images, so
 * every texel is generated here. Keeping them procedural also means the
 * sample has no asset pipeline to explain.
 * ------------------------------------------------------------------ */
#define TEX 16

static uint16_t g_panel_px[TEX * TEX];
static uint16_t g_orb_px[TEX * TEX];
static VxpeSpriteA8 g_tex_panel;
static VxpeSpriteA8 g_tex_orb;

#define GLOW 32
static uint16_t g_glow_px[GLOW * GLOW];
static uint8_t g_glow_a[GLOW * GLOW];
static VxpeSpriteA8 g_tex_glow;

/* Wall tile: a dark plate with a lit border and a cross seam, so that tiling
 * reads as a grid instead of an untextured slab. wrap_uv repeats it. */
static void build_panel_texture(void) {
    int x, y;
    for (y = 0; y < TEX; ++y) {
        for (x = 0; x < TEX; ++x) {
            int border = (x == 0 || y == 0 || x == TEX - 1 || y == TEX - 1);
            int seam = (x == TEX / 2 || y == TEX / 2);
            int speck = ((x * 7 + y * 13) & 7) == 0;
            uint16_t c;
            if (border)      c = RGB565(70, 108, 150);
            else if (seam)   c = RGB565(34, 58, 88);
            else if (speck)  c = RGB565(46, 92, 128);
            else             c = RGB565(22, 36, 58);
            g_panel_px[y * TEX + x] = c;
        }
    }
    g_tex_panel.pixels = g_panel_px;
    g_tex_panel.alpha = 0;
    g_tex_panel.width = TEX;
    g_tex_panel.height = TEX;
    g_tex_panel.stride = TEX;
    g_tex_panel.alpha_stride = 0;
    g_tex_panel.opaque = 1;
}

/* Orb skin: a smooth two-axis colour ramp. The sphere is lit per vertex, so
 * the texture must stay low-frequency: at 16x16 any checker or noise pattern
 * lands on the sphere as visible 4-texel blocks, and the Gouraud shading - the
 * thing this object exists to show - gets lost behind it. */
static void build_orb_texture(void) {
    int x, y;
    for (y = 0; y < TEX; ++y) {
        for (x = 0; x < TEX; ++x) {
            int r = 52 + x * 9;
            int g = 118 + y * 7;
            int b = 206 - x * 8;
            /* One soft seam, so the surface is not a perfectly flat ramp. */
            if (x == 8) { r += 22; g += 18; b += 12; }
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b < 0) b = 0;
            g_orb_px[y * TEX + x] = RGB565(r, g, b);
        }
    }
    g_tex_orb.pixels = g_orb_px;
    g_tex_orb.alpha = 0;
    g_tex_orb.width = TEX;
    g_tex_orb.height = TEX;
    g_tex_orb.stride = TEX;
    g_tex_orb.alpha_stride = 0;
    g_tex_orb.opaque = 1;
}

/* Glow disc for the billboards: a soft radial alpha ramp over a hot core.
 * Texels below half alpha are dropped by the rasteriser without writing
 * colour or depth, which is what makes the sprite read as a light. */
static void build_glow_texture(void) {
    const int c = GLOW / 2;
    const int r2max = c * c;
    int x, y;
    for (y = 0; y < GLOW; ++y) {
        for (x = 0; x < GLOW; ++x) {
            int dx = x - c;
            int dy = y - c;
            int d2 = dx * dx + dy * dy;
            int a = 0;
            int hot;
            if (d2 < r2max) a = 255 - (d2 * 255) / r2max;
            hot = a > 200 ? 255 : (a * 6) / 5;
            if (hot > 255) hot = 255;
            g_glow_a[y * GLOW + x] = (uint8_t)a;
            g_glow_px[y * GLOW + x] = RGB565(hot, (hot * 9) / 10, (hot * 7) / 10);
        }
    }
    g_tex_glow.pixels = g_glow_px;
    g_tex_glow.alpha = g_glow_a;
    g_tex_glow.width = GLOW;
    g_tex_glow.height = GLOW;
    g_tex_glow.stride = GLOW;
    g_tex_glow.alpha_stride = GLOW;
    g_tex_glow.opaque = 0;
}

/* ------------------------------------------------------------------ *
 * World dimensions (world units; the camera is ~240 units from the centre)
 * ------------------------------------------------------------------ */
#define WALL_SEG      20
#define WALL_RADIUS  420
#define WALL_TOP     350
#define WALL_BOTTOM (-350)
#define WALL_TILES_U   8   /* texture repeats around the ring */
#define WALL_TILES_V   4   /* texture repeats from top to bottom */

#define ORB_LAT       10
#define ORB_LON       12
#define ORB_RADIUS    46

#define PED_HALF      30
#define PED_BOTTOM  (-74)
#define PED_TOP     (-46)

#define PILLAR_COUNT    6
#define PILLAR_RADIUS  104
#define PILLAR_HALF    13
#define PILLAR_TOP    120
#define PILLAR_BOTTOM (-80)
#define PILLAR_LIT_TOP    206
#define PILLAR_LIT_BOTTOM  74

#define ORBIT_RADIUS  240
#define EYE_Y        (-14)

#define NEAR_Z   10
#define FAR_Z  1200

#define FOG_NEAR  240
#define FOG_FAR   720

#define GLOW_COUNT 8

/* ------------------------------------------------------------------ *
 * Meshes
 * ------------------------------------------------------------------ */
static VxpeSoft3DVertex g_wall_v[(WALL_SEG + 1) * 2];
static uint16_t g_wall_idx[WALL_SEG * 6];
static VxpeSoft3DMesh16 g_wall;

static VxpeSoft3DVertex g_orb_v[(ORB_LAT + 1) * (ORB_LON + 1)];
static uint16_t g_orb_idx[ORB_LAT * ORB_LON * 6];
static uint8_t g_orb_il[(ORB_LAT + 1) * (ORB_LON + 1)];
static VxpeSoft3DMesh16 g_orb;

static VxpeSoft3DVertex g_ped_v[8];
static uint16_t g_ped_idx[36];
static VxpeSoft3DMesh16 g_ped;

static VxpeSoft3DMaterial g_mat_wall;
static VxpeSoft3DMaterial g_mat_ped;
static VxpeSoft3DMaterial g_mat_pillar;
static VxpeSoft3DMaterial g_mat_orb;
static VxpeSoft3DMaterial g_mat_glow;

/* Light arriving from the upper left and from the camera's side of the scene.
 * The z component must stay positive: the camera orbits on the +z side at
 * orbit 0, so a light coming from -z would leave the visible hemisphere of the
 * orb in shadow and the spire would render almost black. */
#define LIGHT_X (-7000)
#define LIGHT_Y (  9000)
#define LIGHT_Z ( 11000)

/* illum = ambient + diffuse * max(0, N.L), in Q14, clamped to 0..255. */
static uint8_t light_from_normal(int32_t nx, int32_t ny, int32_t nz) {
    int32_t d = (int32_t)(((int64_t)nx * LIGHT_X + (int64_t)ny * LIGHT_Y +
                           (int64_t)nz * LIGHT_Z) >> 14);
    int32_t v;
    if (d < 0) d = 0;
    v = 34 + (int32_t)(((int64_t)d * 221) >> 14);
    if (v > 255) v = 255;
    return (uint8_t)v;
}

static void build_wall(void) {
    int i;
    for (i = 0; i <= WALL_SEG; ++i) {
        uint32_t turn = (uint32_t)(((int64_t)i * 65536) / WALL_SEG);
        int32_t sx = sin_q14(turn);
        int32_t cz = cos_q14(turn);
        int32_t x = (int32_t)(((int64_t)sx * WALL_RADIUS) >> 14);
        int32_t z = (int32_t)(((int64_t)cz * WALL_RADIUS) >> 14);
        int32_t u = (int32_t)(((int64_t)i * TEX * 256 * WALL_TILES_U) / WALL_SEG);
        int32_t vmax = TEX * 256 * WALL_TILES_V;
        VxpeSoft3DVertex* top = &g_wall_v[i * 2];
        VxpeSoft3DVertex* bot = &g_wall_v[i * 2 + 1];
        top->position.x = x; top->position.y = WALL_TOP; top->position.z = z;
        top->u_q8 = u; top->v_q8 = 0;
        bot->position.x = x; bot->position.y = WALL_BOTTOM; bot->position.z = z;
        bot->u_q8 = u; bot->v_q8 = vmax;
    }
    for (i = 0; i < WALL_SEG; ++i) {
        uint16_t t0 = (uint16_t)(i * 2);
        uint16_t b0 = (uint16_t)(i * 2 + 1);
        uint16_t t1 = (uint16_t)(i * 2 + 2);
        uint16_t b1 = (uint16_t)(i * 2 + 3);
        g_wall_idx[i * 6 + 0] = t0;
        g_wall_idx[i * 6 + 1] = b0;
        g_wall_idx[i * 6 + 2] = b1;
        g_wall_idx[i * 6 + 3] = t0;
        g_wall_idx[i * 6 + 4] = b1;
        g_wall_idx[i * 6 + 5] = t1;
    }
    g_wall.vertices = g_wall_v;
    g_wall.indices = g_wall_idx;
    g_wall.illumination = 0;
    g_wall.vertex_count = (uint16_t)((WALL_SEG + 1) * 2);
    g_wall.face_count = (uint16_t)(WALL_SEG * 2);
}

/* Sphere swept pole to pole over HALF a turn: a full 360 sweep would trace the
 * surface twice and lay an inside-out copy over the first, which back-face
 * culling then deletes at random. Winding matches the core's own mesh builders
 * so cull_backface can be enabled. */
static void build_orb(void) {
    int i, j;
    for (i = 0; i <= ORB_LAT; ++i) {
        uint32_t theta = (uint32_t)(((int64_t)i * 32768) / ORB_LAT); /* 0..180 deg */
        int32_t cy = cos_q14(theta);
        int32_t sy = sin_q14(theta);
        for (j = 0; j <= ORB_LON; ++j) {
            uint32_t phi = (uint32_t)(((int64_t)j * 65536) / ORB_LON);
            int32_t cx = cos_q14(phi);
            int32_t sx = sin_q14(phi);
            int32_t nx = (int32_t)(((int64_t)sy * cx) >> 14);
            int32_t nz = (int32_t)(((int64_t)sy * sx) >> 14);
            int32_t ny = cy;
            VxpeSoft3DVertex* v = &g_orb_v[i * (ORB_LON + 1) + j];
            v->position.x = (int32_t)(((int64_t)nx * ORB_RADIUS) >> 14);
            v->position.y = (int32_t)(((int64_t)ny * ORB_RADIUS) >> 14);
            v->position.z = (int32_t)(((int64_t)nz * ORB_RADIUS) >> 14);
            v->u_q8 = (int32_t)(((int64_t)j * TEX * 256) / ORB_LON);
            v->v_q8 = (int32_t)(((int64_t)i * TEX * 256) / ORB_LAT);
            g_orb_il[i * (ORB_LON + 1) + j] = light_from_normal(nx, ny, nz);
        }
    }
    for (i = 0; i < ORB_LAT; ++i) {
        for (j = 0; j < ORB_LON; ++j) {
            uint16_t a = (uint16_t)(i * (ORB_LON + 1) + j);
            uint16_t b = (uint16_t)(a + 1);
            uint16_t c = (uint16_t)(a + (ORB_LON + 1));
            uint16_t d = (uint16_t)(c + 1);
            int f = (i * ORB_LON + j) * 6;
            g_orb_idx[f + 0] = a;
            g_orb_idx[f + 1] = b;
            g_orb_idx[f + 2] = d;
            g_orb_idx[f + 3] = a;
            g_orb_idx[f + 4] = d;
            g_orb_idx[f + 5] = c;
        }
    }
    g_orb.vertices = g_orb_v;
    g_orb.indices = g_orb_idx;
    g_orb.illumination = 0;   /* per-vertex array is passed to the gouraud entry */
    g_orb.vertex_count = (uint16_t)((ORB_LAT + 1) * (ORB_LON + 1));
    g_orb.face_count = (uint16_t)(ORB_LAT * ORB_LON * 2);
}

/* Six-sided slab under the orb. Winding is not meaningful for the material
 * (cull is off for it), and the depth buffer sorts the twelve triangles of
 * this convex solid correctly whatever order they arrive in. */
static void build_pedestal(void) {
    static const int8_t corner[8][3] = {
        {-1, 0, -1}, {1, 0, -1}, {1, 0, 1}, {-1, 0, 1},
        {-1, 1, -1}, {1, 1, -1}, {1, 1, 1}, {-1, 1, 1},
    };
    static const uint16_t face[12][3] = {
        {0, 1, 2}, {0, 2, 3},   /* bottom */
        {4, 6, 5}, {4, 7, 6},   /* top    */
        {0, 4, 5}, {0, 5, 1},   /* -z     */
        {3, 2, 6}, {3, 6, 7},   /* +z     */
        {0, 3, 7}, {0, 7, 4},   /* -x     */
        {1, 5, 6}, {1, 6, 2},   /* +x     */
    };
    int i;
    for (i = 0; i < 8; ++i) {
        VxpeSoft3DVertex* v = &g_ped_v[i];
        v->position.x = corner[i][0] * PED_HALF;
        v->position.y = corner[i][1] ? PED_TOP : PED_BOTTOM;
        v->position.z = corner[i][2] * PED_HALF;
        v->u_q8 = 0;
        v->v_q8 = 0;
    }
    for (i = 0; i < 36; ++i) g_ped_idx[i] = face[i / 3][i % 3];
    g_ped.vertices = g_ped_v;
    g_ped.indices = g_ped_idx;
    g_ped.illumination = 0;
    g_ped.vertex_count = 8;
    g_ped.face_count = 12;
}

/* Glow positions. Two constraints shape this table, both consequences of a
 * yaw-only camera:
 *
 *  - the ring is offset by half a pillar step, so no pillar sits on the view
 *    axis and hides the orb at orbit 0;
 *  - |y| stays inside +-45. A level camera sees only cam_y within +-d/2, so at
 *    the nearest radius (d ~ 122) a glow above y=47 would be projected off the
 *    top of the frame and silently drawn zero pixels. */
static const int32_t k_glow[GLOW_COUNT][4] = {
    /* angle (65536 = full turn), radius, height, half size */
    {  2048,  96,  38, 11 },
    {  9216, 112, -22,  9 },
    { 17408,  78,  44, 12 },
    { 25600, 104, -38, 10 },
    { 33792,  88,   8, 10 },
    { 41984, 118,  32,  8 },
    { 50176,  70, -28, 13 },
    { 58368,  92,  40, 11 },
};

static int g_faces;
static int g_orb_drawn;

void scene_init(void) {
    build_panel_texture();
    build_orb_texture();
    build_glow_texture();
    build_wall();
    build_orb();
    build_pedestal();

    vxpe_soft3d_material_init(&g_mat_wall, RGB565(150, 190, 230));
    g_mat_wall.fog565 = RGB565(12, 20, 34);
    g_mat_wall.fog_near_z = FOG_NEAR;
    g_mat_wall.fog_far_z = FOG_FAR;
    g_mat_wall.wrap_uv = 1;          /* one 16x16 tile covers the whole ring */

    vxpe_soft3d_material_init(&g_mat_ped, RGB565(64, 78, 104));
    g_mat_ped.fog565 = RGB565(12, 20, 34);
    g_mat_ped.fog_near_z = FOG_NEAR;
    g_mat_ped.fog_far_z = FOG_FAR;

    vxpe_soft3d_material_init(&g_mat_pillar, RGB565(120, 148, 186));
    g_mat_pillar.fog565 = RGB565(12, 20, 34);
    g_mat_pillar.fog_near_z = FOG_NEAR;
    g_mat_pillar.fog_far_z = FOG_FAR;

    vxpe_soft3d_material_init(&g_mat_orb, RGB565(255, 255, 255));
    g_mat_orb.fog565 = RGB565(12, 20, 34);
    g_mat_orb.fog_near_z = FOG_NEAR;
    g_mat_orb.fog_far_z = FOG_FAR;
    g_mat_orb.cull_backface = 1;     /* closed solid: halves the orb's fill */

    vxpe_soft3d_material_init(&g_mat_glow, RGB565(255, 255, 255));
    g_mat_glow.fog565 = RGB565(12, 20, 34);
    g_mat_glow.fog_near_z = FOG_NEAR;
    g_mat_glow.fog_far_z = FOG_FAR;

    g_faces = 0;
    g_orb_drawn = 0;
}

static void draw_pillars(VxpeSoft3DTarget* t, const VxpeSoft3DCamera* cam) {
    int k;
    for (k = 0; k < PILLAR_COUNT; ++k) {
        /* Half-step offset: with a pillar at angle 0 the nearest column would
         * stand exactly on the view axis and hide the orb every orbit. */
        uint32_t turn = (uint32_t)(((int64_t)k * 65536) / PILLAR_COUNT + 32768 / PILLAR_COUNT);
        int32_t sr = sin_q14(turn);
        int32_t cr = cos_q14(turn);
        int32_t cx = (int32_t)(((int64_t)sr * PILLAR_RADIUS) >> 14);
        int32_t cz = (int32_t)(((int64_t)cr * PILLAR_RADIUS) >> 14);
        /* tangent = (cos, 0, -sin), so the slab faces outwards */
        int32_t tx = (int32_t)(((int64_t)cr * PILLAR_HALF) >> 14);
        int32_t tz = (int32_t)(((int64_t)-sr * PILLAR_HALF) >> 14);
        VxpeSoft3DVec a, b, c, d;
        const uint8_t lit1[3] = { PILLAR_LIT_TOP, PILLAR_LIT_TOP, PILLAR_LIT_BOTTOM };
        const uint8_t lit2[3] = { PILLAR_LIT_TOP, PILLAR_LIT_BOTTOM, PILLAR_LIT_BOTTOM };

        a.x = cx + tx; a.y = PILLAR_TOP;    a.z = cz + tz;
        b.x = cx - tx; b.y = PILLAR_TOP;    b.z = cz - tz;
        c.x = cx - tx; c.y = PILLAR_BOTTOM; c.z = cz - tz;
        d.x = cx + tx; d.y = PILLAR_BOTTOM; d.z = cz + tz;

        g_faces += 2;
        vxpe_soft3d_triangle_gouraud(t, cam, a, b, c, &g_mat_pillar, lit1);
        vxpe_soft3d_triangle_gouraud(t, cam, a, c, d, &g_mat_pillar, lit2);
    }
}

static void draw_glows(VxpeSoft3DTarget* t, const VxpeSoft3DCamera* cam,
                       uint32_t tick) {
    int k;
    for (k = 0; k < GLOW_COUNT; ++k) {
        uint32_t turn = (uint32_t)k_glow[k][0];
        int32_t r = k_glow[k][1];
        int32_t sr = sin_q14(turn);
        int32_t cr = cos_q14(turn);
        /* Each mote bobs on its own phase, so the sprite path is visibly
         * animated rather than a static ring. */
        int32_t bob = ((int64_t)sin_q14(tick * 90u + (uint32_t)k * 8192u) * 7) >> 14;
        VxpeSoft3DVec p;
        p.x = (int32_t)(((int64_t)sr * r) >> 14);
        p.y = k_glow[k][2] + bob;
        p.z = (int32_t)(((int64_t)cr * r) >> 14);
        g_faces += 2;
        vxpe_soft3d_billboard(t, cam, p, k_glow[k][3], k_glow[k][3],
                              &g_tex_glow, &g_mat_glow, 255);
    }
}

void scene_draw(uint16_t* fb, uint16_t* depth, int width, int height,
                uint32_t tick) {
    VxpeSoft3DTarget t;
    VxpeSoft3DCamera cam;
    int32_t orbit;
    int32_t bob;
    const uint16_t bg = RGB565(12, 20, 34);

    if (!fb || !depth || width <= 0 || height <= 0) return;

    t.pixels = fb;
    t.depth = depth;
    t.width = (uint16_t)width;
    t.height = (uint16_t)height;
    vxpe_soft3d_clear(&t, bg);

    /* Camera sway, not a full orbit. The pillars ring the orb and the camera
     * sits outside that ring, so any pillar that reaches the view axis stands
     * between the camera and the orb and hides it - which a 360 degree orbit
     * makes happen six times per revolution. Swinging +-7 degrees keeps the
     * composition (orb centred, two columns flanking it) while still producing
     * parallax and depth-sorted overlaps. The amplitude is not free: a pillar
     * starts ~19 degrees off-axis and the orb subtends ~11, so anything much
     * past 8 degrees walks a column over the spire. tests/render_scene.cpp
     * samples the whole cycle and fails if the orb loses too many pixels. */
    orbit = (int32_t)(((int64_t)sin_q14(tick * 60u) * 1274) >> 14);
    bob = (int32_t)(((int64_t)sin_q14(tick * 47u) * 8) >> 14);

    vxpe_soft3d_camera_init(&cam, width, height);
    cam.position.x = (int32_t)(((int64_t)sin_q14((uint32_t)orbit) * ORBIT_RADIUS) >> 14);
    cam.position.y = EYE_Y + bob;
    cam.position.z = (int32_t)(((int64_t)cos_q14((uint32_t)orbit) * ORBIT_RADIUS) >> 14);
    /* Aim the level camera at the origin: the transform in the core maps a
     * world direction d to cam_z = -d.x*sin + d.z*cos, so looking from
     * (R sin a, ., R cos a) towards the centre needs sin_yaw = sin a and
     * cos_yaw = -cos a. */
    cam.sin_yaw_q14 = (int16_t)sin_q14((uint32_t)orbit);
    cam.cos_yaw_q14 = (int16_t)(-cos_q14((uint32_t)orbit));
    cam.focal_px = (uint16_t)((width * 4) / 3);
    cam.near_z = NEAR_Z;
    cam.far_z = FAR_Z;

    g_faces = 0;

    /* Opaque geometry first, back to front is not needed (the depth buffer
     * sorts it), then the alpha billboards. */
    g_faces += g_wall.face_count;
    vxpe_soft3d_mesh16(&t, &cam, &g_wall, &g_tex_panel, &g_mat_wall, 0);

    g_faces += g_ped.face_count;
    vxpe_soft3d_mesh16(&t, &cam, &g_ped, 0, &g_mat_ped, 0);

    draw_pillars(&t, &cam);

    g_faces += g_orb.face_count;
    g_orb_drawn = vxpe_soft3d_mesh16_gouraud(&t, &cam, &g_orb, &g_tex_orb,
                                          &g_mat_orb, 0, g_orb_il);

    draw_glows(&t, &cam, tick);
}

int scene_faces(void) {
    return g_faces;
}

int scene_orb_pixels(void) {
    return g_orb_drawn;
}

const char* scene_caption(void) {
    return "textured wall + gouraud spire + 2.5D orbs";
}
