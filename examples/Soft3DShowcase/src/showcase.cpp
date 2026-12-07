/* Soft3DShowcase scene implementation.
 *
 * Four stages, one pipeline. Stage 1 rasterises four procedural primitives,
 * stage 2 puts the same low-poly sphere through the three shading models the
 * soft renderer offers, stage 3 bakes a shadow once at startup and renders it
 * for free, stage 4 shows 2.5D: depth-tested billboards standing in the same
 * world as the solids. Everything below is integer: no float, no heap, no
 * allocation in the frame loop.
 */
#include "showcase.h"
#include "mesh.h"
#include "graphics/VxpRender2D.h"
#include <string.h>

#define DEG(d) ((uint32_t)(((int64_t)(d) * 65536) / 360))

/* One sun, up and to the left, tilted toward the viewer (-Z is toward camera). */
#define LIGHT_X (-7373)
#define LIGHT_Y 10158
#define LIGHT_Z (-10486)

#define PLANE_Y (-60)
#define PLANE_Z 300

namespace {

typedef struct ShowTex {
    uint16_t px[MESH_TEX_SIZE * MESH_TEX_SIZE];
    VxpeSpriteA8 sprite;
} ShowTex;

/* Billboard texture: a glow disc with a real alpha channel, so the corners of
 * the quad vanish instead of showing as a hard square. */
typedef struct ShowAlphaTex {
    uint16_t px[MESH_TEX_SIZE * MESH_TEX_SIZE];
    uint8_t a[MESH_TEX_SIZE * MESH_TEX_SIZE];
    VxpeSpriteA8 sprite;
} ShowAlphaTex;

VxpeSoft3DTarget g_t;
VxpeSoft3DCamera g_cam;
VxpeSoft3DLight g_light;

ShowMesh g_sphere;      /* 9 x 14 */
ShowMesh g_sphere_low;  /* 6 x 9, chunky enough to show faceting */
ShowMesh g_torus;
ShowMesh g_cyl;
ShowMesh g_cube;
ShowMesh g_plane;

ShowTex g_tex_sphere, g_tex_torus, g_tex_cyl, g_tex_cube, g_tex_plane;
ShowAlphaTex g_tex_orb;

VxpeSoft3DMaterial g_mat_sphere, g_mat_torus, g_mat_cyl, g_mat_cube, g_mat_plane;
VxpeSoft3DMaterial g_mat_orb;

VxpeSoft3DVertex g_world[MESH_MAX_V];
uint8_t g_vil[MESH_MAX_V];
uint8_t g_face_il[MESH_MAX_F];

int g_pixels_drawn;
int g_faces;
int g_ready;

uint16_t g_sky_top, g_sky_bottom;

uint32_t isqrt32(uint32_t v) {
    uint32_t r = 0, bit = 1u << 30;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return r;
}

uint8_t shade_from_normal(int32_t nx, int32_t ny, int32_t nz) {
    int64_t d = ((int64_t)nx * LIGHT_X + (int64_t)ny * LIGHT_Y +
                 (int64_t)nz * LIGHT_Z) >> 14;
    if (d < 0) d = 0;
    int32_t il = 44 + (int32_t)(d * 206 / 16384);
    if (il > 250) il = 250;
    return (uint8_t)il;
}

void tex_build(ShowTex* t, int kind, uint16_t base, uint16_t accent,
               uint16_t line) {
    for (int y = 0; y < MESH_TEX_SIZE; ++y) {
        for (int x = 0; x < MESH_TEX_SIZE; ++x) {
            uint16_t c = base;
            switch (kind) {
            case 0: /* grid */
                if ((x & 7) == 0 || (y & 7) == 0) c = line;
                else if ((x & 3) == 0 && (y & 3) == 0) c = accent;
                break;
            case 1: /* checker */
                c = (((x >> 2) + (y >> 2)) & 1) ? accent : base;
                break;
            case 2: /* concentric rings */
            {
                int dx = x - 7, dy = y - 7;
                int r2 = dx * dx + dy * dy;
                if (r2 > 46) c = line;
                else if (r2 > 30) c = accent;
                break;
            }
            case 4: /* fine grid, only usable on a 1:1 mapping: at one texel per
                     * unit it aliases badly once the floor is tiled */
                if ((x & 1) == 0 || (y & 1) == 0) c = line;
                break;
            default: /* diagonal stripes */
                if (((x + y) & 7) < 2) c = accent;
                else if ((y & 7) == 0) c = line;
                break;
            }
            t->px[y * MESH_TEX_SIZE + x] = c;
        }
    }
    memset(&t->sprite, 0, sizeof(t->sprite));
    t->sprite.pixels = t->px;
    t->sprite.alpha = 0;
    t->sprite.width = MESH_TEX_SIZE;
    t->sprite.height = MESH_TEX_SIZE;
    t->sprite.stride = MESH_TEX_SIZE;
    t->sprite.alpha_stride = 0;
    t->sprite.opaque = 1;
}

void tex_orb_build(ShowAlphaTex* t) {
    const uint16_t core = vxpe2d_rgb565(255, 250, 214);
    const uint16_t mid = vxpe2d_rgb565(255, 176, 92);
    const uint16_t rim = vxpe2d_rgb565(176, 78, 48);
    const int c = MESH_TEX_SIZE / 2;
    for (int y = 0; y < MESH_TEX_SIZE; ++y) {
        for (int x = 0; x < MESH_TEX_SIZE; ++x) {
            int dx = x - c + 1, dy = y - c + 1;
            int r2 = dx * dx + dy * dy;
            uint16_t col = rim;
            uint8_t a = 0;
            if (r2 <= 2) col = core;
            else if (r2 <= 9) col = mid;
            else if (r2 <= 22) col = rim;
            if (r2 <= 22) a = 255;
            /* One transparent texel ring so the disc is not a hard square. */
            t->px[y * MESH_TEX_SIZE + x] = col;
            t->a[y * MESH_TEX_SIZE + x] = a;
        }
    }
    memset(&t->sprite, 0, sizeof(t->sprite));
    t->sprite.pixels = t->px;
    t->sprite.alpha = t->a;
    t->sprite.width = MESH_TEX_SIZE;
    t->sprite.height = MESH_TEX_SIZE;
    t->sprite.stride = MESH_TEX_SIZE;
    t->sprite.alpha_stride = MESH_TEX_SIZE;
    t->sprite.opaque = 0;
}

/* `cull` drops the faces that point away from the camera. Every procedural
 * builder winds its triangles so that the cross product of the first two edges
 * equals the outward vertex normal, which is exactly what the culler expects,
 * so a closed solid looks identical with culling on and rasterises about half
 * as many pixels. */
void mat_setup(VxpeSoft3DMaterial* m, uint16_t albedo, int cull) {
    vxpe_soft3d_material_init(m, albedo);
    m->fog565 = g_sky_bottom;
    m->fog_near_z = 430;
    m->fog_far_z = 1250;
    m->cull_backface = (uint8_t)(cull ? 1 : 0);
}

/* Bake the sphere's shadow onto the floor once. The plane and the sphere never
 * move, so a static per-vertex term is exact for every frame; only the sphere's
 * yaw changes, and a sphere's silhouette is rotation-invariant. */
void bake_shadow(ShowMesh* plane, int32_t ox, int32_t oy, int32_t oz,
                 int32_t cx, int32_t cy, int32_t cz, int32_t radius) {
    const uint8_t lit = shade_from_normal(0, 16384, 0);
    const int32_t soft = radius * 3 / 5;
    for (int i = 0; i < plane->vcount; ++i) {
        int64_t vx = (int64_t)cx - (plane->verts[i].position.x + ox);
        int64_t vy = (int64_t)cy - (plane->verts[i].position.y + oy);
        int64_t vz = (int64_t)cz - (plane->verts[i].position.z + oz);
        int64_t t = (vx * LIGHT_X + vy * LIGHT_Y + vz * LIGHT_Z) >> 14;
        uint8_t out = lit;
        if (t > 0) {
            int64_t perp2 = vx * vx + vy * vy + vz * vz - t * t;
            if (perp2 < 0) perp2 = 0;
            if (perp2 > 0x3fffffff) perp2 = 0x3fffffff;
            uint32_t d = isqrt32((uint32_t)perp2);
            if (d < (uint32_t)radius) {
                int32_t k = (int32_t)(((uint32_t)(radius - d) * 255u) /
                                      (uint32_t)(soft > 0 ? soft : 1));
                if (k > 255) k = 255;
                int32_t v = (int32_t)lit - k * 132 / 255;
                if (v < 26) v = 26;
                out = (uint8_t)v;
            }
        }
        plane->illum[i] = out;
    }
}

void draw_wire(const ShowMesh* mesh, uint16_t colour) {
    for (int f = 0; f < mesh->fcount; ++f) {
        int i0 = mesh->idx[f * 3], i1 = mesh->idx[f * 3 + 1],
            i2 = mesh->idx[f * 3 + 2];
        const int e[3][2] = {{i0, i1}, {i1, i2}, {i2, i0}};
        for (int k = 0; k < 3; ++k) {
            VxpeSoft3DPoint a, b;
            if (!vxpe_soft3d_project(&g_cam, g_world[e[k][0]].position, &a)) continue;
            if (!vxpe_soft3d_project(&g_cam, g_world[e[k][1]].position, &b)) continue;
            int x0 = a.x, y0 = a.y, x1 = b.x, y1 = b.y;
            if (x0 < -2000) x0 = -2000; if (x0 > 2000) x0 = 2000;
            if (x1 < -2000) x1 = -2000; if (x1 > 2000) x1 = 2000;
            if (y0 < -2000) y0 = -2000; if (y0 > 2000) y0 = 2000;
            if (y1 < -2000) y1 = -2000; if (y1 > 2000) y1 = 2000;
            int dx = x1 > x0 ? x1 - x0 : x0 - x1;
            int dy = y1 > y0 ? y1 - y0 : y0 - y1;
            int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
            int err = dx - dy;
            for (;;) {
                if ((unsigned)x0 < (unsigned)g_t.width &&
                    (unsigned)y0 < (unsigned)g_t.height)
                    g_t.pixels[(uint32_t)y0 * g_t.width + (uint32_t)x0] = colour;
                if (x0 == x1 && y0 == y1) break;
                int e2 = err * 2;
                if (e2 > -dy) { err -= dy; x0 += sx; }
                if (e2 < dx) { err += dx; y0 += sy; }
            }
        }
    }
}

void draw_object(const ShowMesh* mesh, int32_t ox, int32_t oy, int32_t oz,
                 uint32_t yaw_q16, uint32_t pitch_q16, const ShowTex* tex,
                 const VxpeSoft3DMaterial* mat, int lightmode) {
    int32_t sy = mesh_sin_q14(yaw_q16), cy = mesh_cos_q14(yaw_q16);
    int32_t sp = mesh_sin_q14(pitch_q16), cp = mesh_cos_q14(pitch_q16);
    int has_pitch = (pitch_q16 & 0xffffu) != 0;

    for (int i = 0; i < mesh->vcount; ++i) {
        int32_t x = mesh->verts[i].position.x;
        int32_t y = mesh->verts[i].position.y;
        int32_t z = mesh->verts[i].position.z;
        int32_t rx = (int32_t)(((int64_t)x * cy - (int64_t)z * sy) >> 14);
        int32_t rz = (int32_t)(((int64_t)x * sy + (int64_t)z * cy) >> 14);
        int32_t ry = y;
        if (has_pitch) {
            int32_t y2 = (int32_t)(((int64_t)ry * cp - (int64_t)rz * sp) >> 14);
            int32_t z2 = (int32_t)(((int64_t)ry * sp + (int64_t)rz * cp) >> 14);
            ry = y2;
            rz = z2;
        }
        g_world[i] = mesh->verts[i];
        g_world[i].position.x = rx + ox;
        g_world[i].position.y = ry + oy;
        g_world[i].position.z = rz + oz;

        int32_t nx = mesh->nrm[i][0], ny = mesh->nrm[i][1], nz = mesh->nrm[i][2];
        int32_t mx = (int32_t)(((int64_t)nx * cy - (int64_t)nz * sy) >> 14);
        int32_t mz = (int32_t)(((int64_t)nx * sy + (int64_t)nz * cy) >> 14);
        int32_t my = ny;
        if (has_pitch) {
            int32_t my2 = (int32_t)(((int64_t)my * cp - (int64_t)mz * sp) >> 14);
            int32_t mz2 = (int32_t)(((int64_t)my * sp + (int64_t)mz * cp) >> 14);
            my = my2;
            mz = mz2;
        }
        g_vil[i] = shade_from_normal(mx, my, mz);
    }

    VxpeSoft3DMesh16 sm;
    sm.vertices = g_world;
    sm.indices = mesh->idx;
    sm.vertex_count = mesh->vcount;
    sm.face_count = mesh->fcount;
    sm.illumination = 0;

    switch (lightmode) {
    case SHOW_LIGHT_FLAT:
        for (int f = 0; f < mesh->fcount; ++f) g_face_il[f] = 196;
        sm.illumination = g_face_il;
        g_pixels_drawn += vxpe_soft3d_mesh16(&g_t, &g_cam, &sm, &tex->sprite,
                                             mat, 0);
        break;
    case SHOW_LIGHT_FACE:
        g_pixels_drawn += vxpe_soft3d_mesh16(&g_t, &g_cam, &sm, &tex->sprite,
                                             mat, &g_light);
        break;
    case SHOW_LIGHT_VERTEX:
        g_pixels_drawn += vxpe_soft3d_mesh16_gouraud(&g_t, &g_cam, &sm,
                                                     &tex->sprite, mat, 0, g_vil);
        break;
    default: /* SHOW_LIGHT_BAKED */
        g_pixels_drawn += vxpe_soft3d_mesh16_gouraud(&g_t, &g_cam, &sm,
                                                     &tex->sprite, mat, 0,
                                                     mesh->illum);
        break;
    }
    g_faces += mesh->fcount;
}

void depth_to_grey(uint16_t* px, const uint16_t* depth, int w, int h) {
    for (int i = 0; i < w * h; ++i) {
        uint32_t z = depth[i];
        uint32_t v;
        if (z >= 60000) {
            v = 12;
        } else {
            if (z < 20) z = 20;
            if (z > 780) z = 780;
            v = 255u - (z - 20u) * 240u / 760u;
        }
        px[i] = vxpe2d_rgb565((uint8_t)v, (uint8_t)v, (uint8_t)v);
    }
}

void camera_for_stage(int stage, int w, int h) {
    vxpe_soft3d_camera_init(&g_cam, w, h);
    g_cam.horizon_y = (int16_t)(h * 46 / 100);
    g_cam.near_z = 10;
    g_cam.far_z = 1600;
    if (stage == SHOW_STAGE_SHADOW) g_cam.position.y = 34;
    else if (stage == SHOW_STAGE_SPRITES) g_cam.position.y = 22;
    else g_cam.position.y = 8;
}

void stage_primitives(uint32_t spin, const ShowState* st) {
    draw_object(&g_sphere, -104, 14, 300, spin, 0, &g_tex_sphere, &g_mat_sphere,
                SHOW_LIGHT_VERTEX);
    if (st->wireframe) draw_wire(&g_sphere, 0xFFE0);
    draw_object(&g_torus, -35, -8, 300, spin * 2, DEG(62), &g_tex_torus,
                &g_mat_torus, SHOW_LIGHT_VERTEX);
    if (st->wireframe) draw_wire(&g_torus, 0xFFE0);
    draw_object(&g_cyl, 35, 12, 300, spin, 0, &g_tex_cyl, &g_mat_cyl,
                SHOW_LIGHT_VERTEX);
    if (st->wireframe) draw_wire(&g_cyl, 0xFFE0);
    draw_object(&g_cube, 104, -6, 300, spin, 0, &g_tex_cube, &g_mat_cube,
                SHOW_LIGHT_VERTEX);
    if (st->wireframe) draw_wire(&g_cube, 0xFFE0);
}

void stage_lighting(uint32_t spin, const ShowState* st) {
    static const int32_t X[3] = {-78, 0, 78};
    for (int i = 0; i < 3; ++i) {
        draw_object(&g_sphere_low, X[i], 0, 230, spin, 0, &g_tex_sphere,
                    &g_mat_sphere, i); /* 0 flat, 1 face, 2 vertex */
        if (st->wireframe) draw_wire(&g_sphere_low, 0xFFE0);
    }
}

void stage_shadow(uint32_t spin, const ShowState* st) {
    draw_object(&g_plane, 0, PLANE_Y, PLANE_Z, 0, 0, &g_tex_plane,
                &g_mat_plane, SHOW_LIGHT_BAKED);
    if (st->wireframe) draw_wire(&g_plane, 0x39E7);
    draw_object(&g_sphere, 0, 6, PLANE_Z, spin, 0, &g_tex_sphere,
                &g_mat_sphere, SHOW_LIGHT_VERTEX);
    if (st->wireframe) draw_wire(&g_sphere, 0xFFE0);
}

/* Stage 4: 2.5D. The billboards share the solids' depth buffer, so an orb behind
 * the sphere is cut off by it rather than floating on top. The floor is one
 * texture tiled eight times, which needs the wrapping sampler.
 *
 * Submission order is deliberately wrong: the solid is drawn first and the far
 * orbs after it, so painter's order would put them on top. Only the depth test
 * can hide them. Drawing them first would look identical while proving nothing. */
void stage_sprites(uint32_t spin, const ShowState* st) {
    draw_object(&g_plane, 0, PLANE_Y, PLANE_Z, 0, 0, &g_tex_plane,
                &g_mat_plane, SHOW_LIGHT_BAKED);
    if (st->wireframe) draw_wire(&g_plane, 0x39E7);

    draw_object(&g_sphere, 0, 6, PLANE_Z, spin, 0, &g_tex_sphere,
                &g_mat_sphere, SHOW_LIGHT_VERTEX);
    if (st->wireframe) draw_wire(&g_sphere, 0xFFE0);

    /* Behind the sphere (z 400/430 vs the sphere at 300) but submitted later:
     * the sphere's silhouette must survive. This one straddles the sphere's left
     * edge, so half the disc shows and half is swallowed -- which reads as depth
     * rather than as a sprite that simply failed to draw. */
    g_pixels_drawn += vxpe_soft3d_billboard(&g_t, &g_cam, {-32, 40, 430}, 30, 30,
                                            &g_tex_orb.sprite, &g_mat_orb, 236);
    g_pixels_drawn += vxpe_soft3d_billboard(&g_t, &g_cam, {-62, 6, 400}, 26, 26,
                                            &g_tex_orb.sprite, &g_mat_orb, 200);

    /* In front of everything: these must win despite being drawn last. */
    g_pixels_drawn += vxpe_soft3d_billboard(&g_t, &g_cam, {-60, 16, 190}, 30, 30,
                                            &g_tex_orb.sprite, &g_mat_orb, 255);
    g_pixels_drawn += vxpe_soft3d_billboard(&g_t, &g_cam, {66, 26, 215}, 28, 28,
                                            &g_tex_orb.sprite, &g_mat_orb, 255);
    g_pixels_drawn += vxpe_soft3d_billboard(&g_t, &g_cam, {10, -34, 250}, 24, 24,
                                            &g_tex_orb.sprite, &g_mat_orb, 255);
}

} // namespace

void show_init(void) {
    if (g_ready) return;
    g_sky_top = vxpe2d_rgb565(9, 13, 30);
    g_sky_bottom = vxpe2d_rgb565(44, 66, 100);

    vxpe_soft3d_light_init(&g_light);
    g_light.x_q14 = LIGHT_X;
    g_light.y_q14 = LIGHT_Y;
    g_light.z_q14 = LIGHT_Z;
    g_light.ambient = 44;
    g_light.diffuse = 206;

    /* UVs are tiled on the floor: the sampler wraps, so eight repeats of the
     * grid land cleanly instead of smearing the last texel column. Every other
     * surface stays inside one repeat, where wrap and clamp agree. */
    mesh_sphere(&g_sphere, 9, 14, 36, 1);
    mesh_sphere(&g_sphere_low, 6, 9, 34, 1);
    mesh_torus(&g_torus, 14, 9, 30, 11, 1);
    mesh_cylinder(&g_cyl, 14, 25, 30, 1);
    mesh_cube(&g_cube, 23, 1);
    /* 20x20 cells over 340 units: a 17-unit cell is well under the shadow
     * radius, so the baked term resolves as a blob instead of a dim smudge. */
    mesh_plane(&g_plane, 20, 170, 8);

    tex_build(&g_tex_sphere, 0, vxpe2d_rgb565(58, 132, 176),
              vxpe2d_rgb565(196, 234, 244), vxpe2d_rgb565(28, 74, 108));
    tex_build(&g_tex_torus, 2, vxpe2d_rgb565(214, 158, 62),
              vxpe2d_rgb565(250, 232, 176), vxpe2d_rgb565(120, 74, 24));
    tex_build(&g_tex_cyl, 3, vxpe2d_rgb565(132, 108, 188),
              vxpe2d_rgb565(220, 210, 246), vxpe2d_rgb565(62, 46, 100));
    tex_build(&g_tex_cube, 1, vxpe2d_rgb565(140, 156, 178),
              vxpe2d_rgb565(232, 238, 248), vxpe2d_rgb565(64, 76, 96));
    tex_build(&g_tex_plane, 0, vxpe2d_rgb565(86, 102, 136),
              vxpe2d_rgb565(132, 152, 190), vxpe2d_rgb565(64, 78, 108));
    tex_orb_build(&g_tex_orb);

    /* Closed solids: cull the faces that point away from the camera. */
    mat_setup(&g_mat_sphere, vxpe2d_rgb565(200, 230, 240), 1);
    mat_setup(&g_mat_torus, vxpe2d_rgb565(230, 190, 120), 1);
    mat_setup(&g_mat_cyl, vxpe2d_rgb565(200, 190, 240), 1);
    mat_setup(&g_mat_cube, vxpe2d_rgb565(220, 228, 240), 1);
    /* The floor is single-sided; leave it unculled so it cannot disappear. */
    mat_setup(&g_mat_plane, vxpe2d_rgb565(120, 140, 180), 0);
    g_mat_plane.wrap_uv = 1;
    /* Culling on the orb too: a billboard wound the wrong way would vanish, so
     * this doubles as a live check that the quad faces the camera. */
    mat_setup(&g_mat_orb, vxpe2d_rgb565(255, 236, 200), 1);

    bake_shadow(&g_plane, 0, PLANE_Y, PLANE_Z, 0, 6, PLANE_Z, 46);

    g_ready = 1;
}

void show_reset_state(ShowState* st) {
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->stage = SHOW_STAGE_PRIMITIVES;
    st->auto_spin = 1;
}

int show_draw(uint16_t* pixels, uint16_t* depth, int w, int h,
              const ShowState* st) {
    if (!pixels || !depth || !st || w <= 0 || h <= 0) return 0;
    show_init();

    g_t.pixels = pixels;
    g_t.depth = depth;
    g_t.width = (uint16_t)w;
    g_t.height = (uint16_t)h;
    g_pixels_drawn = 0;
    g_faces = 0;

    vxpe2d_gradient_vertical_dithered(pixels, w, h, 0, 0, w, h, g_sky_top,
                                      g_sky_bottom);
    vxpe_soft3d_clear_depth(&g_t);
    camera_for_stage(st->stage, w, h);

    uint32_t spin = (uint32_t)st->spin * 256u;
    switch (st->stage) {
    case SHOW_STAGE_LIGHTING: stage_lighting(spin, st); break;
    case SHOW_STAGE_SHADOW: stage_shadow(spin, st); break;
    case SHOW_STAGE_SPRITES: stage_sprites(spin, st); break;
    default: stage_primitives(spin, st); break;
    }

    if (st->depth_view) depth_to_grey(pixels, depth, w, h);
    return g_pixels_drawn;
}

int show_faces_submitted(void) { return g_faces; }

const char* show_stage_name(int stage) {
    switch (stage) {
    case SHOW_STAGE_LIGHTING: return "LIGHTING";
    case SHOW_STAGE_SHADOW: return "SHADOW";
    case SHOW_STAGE_SPRITES: return "2.5D";
    default: return "PRIMITIVES";
    }
}

const char* show_stage_caption(int stage) {
    switch (stage) {
    case SHOW_STAGE_LIGHTING: return "flat / per-face / per-vertex";
    case SHOW_STAGE_SHADOW: return "baked ray shadow";
    case SHOW_STAGE_SPRITES: return "depth-tested billboards";
    default: return "sphere torus cylinder cube";
    }
}
