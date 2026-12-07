/* Procedural mesh builders. Integer only: the MRE target has no FPU, and the
 * same code has to run on the host test, so every trig value comes from a
 * Q14 table built once with an integer Taylor series. */
#include "mesh.h"
#include <string.h>

namespace {

int16_t g_sin[1024];
int g_trig_ready = 0;

void build_trig(void) {
    if (g_trig_ready) return;
    /* Quarter wave, 256 steps of 90 degrees, Q16 magnitude. */
    int32_t quarter[257];
    for (int k = 0; k <= 256; ++k) {
        int32_t x = (int32_t)(((int64_t)k * 102944) / 256); /* Q16 radians */
        int32_t x2 = (int32_t)(((int64_t)x * x) >> 16);
        int32_t x3 = (int32_t)(((int64_t)x2 * x) >> 16);
        int32_t x5 = (int32_t)(((int64_t)x2 * x3) >> 16);
        int32_t x7 = (int32_t)(((int64_t)x2 * x5) >> 16);
        int32_t x9 = (int32_t)(((int64_t)x2 * x7) >> 16);
        /* Five terms, not three: the series converges slowly near 90 degrees and
         * a truncated one leaves cos(0) at 16382, which tilts every rotation. */
        int32_t s = x - x3 / 6 + x5 / 120 - x7 / 5040 + x9 / 362880;
        if (s < 0) s = 0;
        if (s > 65536) s = 65536;
        quarter[k] = s;
    }
    for (int i = 0; i < 1024; ++i) {
        int q = i >> 8;        /* quadrant 0..3 */
        int o = i & 255;       /* offset inside the quadrant */
        int32_t s = (q & 1) ? quarter[256 - o] : quarter[o];
        int32_t v = (s * 16384 + 32768) >> 16; /* Q14 */
        g_sin[i] = (int16_t)((q >= 2) ? -v : v);
    }
    g_trig_ready = 1;
}

inline int push_v(ShowMesh* m, int32_t x, int32_t y, int32_t z, int32_t nx,
                  int32_t ny, int32_t nz, int32_t u_q8, int32_t v_q8) {
    if (m->vcount >= MESH_MAX_V) return -1;
    int i = m->vcount++;
    m->verts[i].position.x = x;
    m->verts[i].position.y = y;
    m->verts[i].position.z = z;
    m->verts[i].u_q8 = u_q8;
    m->verts[i].v_q8 = v_q8;
    m->nrm[i][0] = nx;
    m->nrm[i][1] = ny;
    m->nrm[i][2] = nz;
    m->illum[i] = 255;
    return i;
}

inline int push_t(ShowMesh* m, int a, int b, int c) {
    if (a < 0 || b < 0 || c < 0) return -1;
    if (m->fcount >= MESH_MAX_F) return -1;
    int f = m->fcount++;
    m->idx[f * 3] = (uint16_t)a;
    m->idx[f * 3 + 1] = (uint16_t)b;
    m->idx[f * 3 + 2] = (uint16_t)c;
    return f;
}

inline int32_t tex_u(int step, int steps, int tiles) {
    return (int32_t)(((int64_t)step * tiles * MESH_TEX_SIZE * 256) / steps);
}

void reset(ShowMesh* m) {
    memset(m, 0, sizeof(*m));
}

} // namespace

int32_t mesh_sin_q14(uint32_t turn_q16) {
    build_trig();
    return g_sin[(turn_q16 >> 6) & 1023];
}

int32_t mesh_cos_q14(uint32_t turn_q16) {
    return mesh_sin_q14(turn_q16 + 16384u);
}

int mesh_sphere(ShowMesh* m, int lat, int lon, int32_t radius, int uv_tiles) {
    if (!m || lat < 1 || lon < 3) return -1;
    if ((lat + 1) * (lon + 1) > MESH_MAX_V) return -1;
    if (lat * lon * 2 > MESH_MAX_F) return -1;
    build_trig();
    reset(m);
    for (int i = 0; i <= lat; ++i) {
        /* Half a turn, pole to pole. A full turn would trace the sphere twice,
         * laying a second, inside-out copy of the surface on top of the first:
         * twice the triangles for one surface, and every back-face cull would
         * delete half of them at random. */
        uint32_t theta = (uint32_t)(((int64_t)i * 32768) / lat);
        int32_t cy = mesh_cos_q14(theta);
        int32_t sy = mesh_sin_q14(theta);
        for (int j = 0; j <= lon; ++j) {
            uint32_t phi = (uint32_t)(((int64_t)j * 65536) / lon);
            int32_t cx = mesh_cos_q14(phi);
            int32_t sx = mesh_sin_q14(phi);
            int32_t nx = (int32_t)(((int64_t)sy * cx) >> 14);
            int32_t nz = (int32_t)(((int64_t)sy * sx) >> 14);
            push_v(m, (int32_t)(((int64_t)nx * radius) >> 14),
                   (int32_t)(((int64_t)cy * radius) >> 14),
                   (int32_t)(((int64_t)nz * radius) >> 14), nx, cy, nz,
                   tex_u(j, lon, uv_tiles), tex_u(i, lat, uv_tiles));
        }
    }
    for (int i = 0; i < lat; ++i) {
        for (int j = 0; j < lon; ++j) {
            int a = i * (lon + 1) + j;
            int b = a + 1;
            int c = a + (lon + 1);
            int d = c + 1;
            push_t(m, a, b, d);
            push_t(m, a, d, c);
        }
    }
    return 0;
}

int mesh_torus(ShowMesh* m, int major_seg, int minor_seg, int32_t major_r,
               int32_t minor_r, int uv_tiles) {
    if (!m || major_seg < 3 || minor_seg < 3) return -1;
    if ((major_seg + 1) * (minor_seg + 1) > MESH_MAX_V) return -1;
    if (major_seg * minor_seg * 2 > MESH_MAX_F) return -1;
    build_trig();
    reset(m);
    for (int i = 0; i <= major_seg; ++i) {
        uint32_t u = (uint32_t)(((int64_t)i * 65536) / major_seg);
        int32_t cu = mesh_cos_q14(u), su = mesh_sin_q14(u);
        for (int j = 0; j <= minor_seg; ++j) {
            uint32_t v = (uint32_t)(((int64_t)j * 65536) / minor_seg);
            int32_t cv = mesh_cos_q14(v), sv = mesh_sin_q14(v);
            int32_t nx = (int32_t)(((int64_t)cv * cu) >> 14);
            int32_t nz = (int32_t)(((int64_t)cv * su) >> 14);
            int32_t ring = major_r + (int32_t)(((int64_t)minor_r * cv) >> 14);
            push_v(m, (int32_t)(((int64_t)ring * cu) >> 14),
                   (int32_t)(((int64_t)minor_r * sv) >> 14),
                   (int32_t)(((int64_t)ring * su) >> 14), nx, sv, nz,
                   tex_u(i, major_seg, uv_tiles), tex_u(j, minor_seg, 1));
        }
    }
    for (int i = 0; i < major_seg; ++i) {
        for (int j = 0; j < minor_seg; ++j) {
            int a = i * (minor_seg + 1) + j;
            int b = (i + 1) * (minor_seg + 1) + j;
            int c = b + 1;
            int d = a + 1;
            push_t(m, a, c, b);
            push_t(m, a, d, c);
        }
    }
    return 0;
}

int mesh_cylinder(ShowMesh* m, int seg, int32_t radius, int32_t half_h,
                  int uv_tiles) {
    if (!m || seg < 3) return -1;
    if (2 * (seg + 1) + 2 > MESH_MAX_V) return -1;
    if (seg * 4 > MESH_MAX_F) return -1;
    build_trig();
    reset(m);
    for (int j = 0; j <= seg; ++j) {
        uint32_t phi = (uint32_t)(((int64_t)j * 65536) / seg);
        int32_t cx = mesh_cos_q14(phi), sx = mesh_sin_q14(phi);
        int32_t x = (int32_t)(((int64_t)cx * radius) >> 14);
        int32_t z = (int32_t)(((int64_t)sx * radius) >> 14);
        push_v(m, x, -half_h, z, cx, 0, sx, tex_u(j, seg, uv_tiles), 0);
        push_v(m, x, half_h, z, cx, 0, sx, tex_u(j, seg, uv_tiles),
               MESH_TEX_SIZE * 256);
    }
    int bottom_c = push_v(m, 0, -half_h, 0, 0, -16384, 0,
                          MESH_TEX_SIZE * 128, MESH_TEX_SIZE * 128);
    int top_c = push_v(m, 0, half_h, 0, 0, 16384, 0, MESH_TEX_SIZE * 128,
                       MESH_TEX_SIZE * 128);
    for (int j = 0; j < seg; ++j) {
        int a = 2 * j, b = 2 * (j + 1), c = 2 * (j + 1) + 1, d = 2 * j + 1;
        /* Wound so that (b-a) x (c-a) equals the outward vertex normal, the same
         * convention the sphere, torus and cube use. It was the other way round
         * until back-face culling existed to notice: the shading looked right
         * because it reads the stored normals, not the winding, so an inside-out
         * cylinder was invisible until culling deleted its whole side wall. */
        push_t(m, a, c, b);
        push_t(m, a, d, c);
        push_t(m, bottom_c, a, b);
        push_t(m, top_c, c, d);
    }
    return 0;
}

int mesh_cube(ShowMesh* m, int32_t half, int uv_tiles) {
    if (!m) return -1;
    if (24 > MESH_MAX_V || 12 > MESH_MAX_F) return -1;
    reset(m);
    const int32_t n[6][3] = {{0, 0, 16384},  {0, 0, -16384}, {16384, 0, 0},
                             {-16384, 0, 0}, {0, 16384, 0},  {0, -16384, 0}};
    const int32_t quad[6][4][3] = {
        {{-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}},
        {{1, -1, -1}, {-1, -1, -1}, {-1, 1, -1}, {1, 1, -1}},
        {{1, -1, 1}, {1, -1, -1}, {1, 1, -1}, {1, 1, 1}},
        {{-1, -1, -1}, {-1, -1, 1}, {-1, 1, 1}, {-1, 1, -1}},
        {{-1, 1, 1}, {1, 1, 1}, {1, 1, -1}, {-1, 1, -1}},
        {{-1, -1, -1}, {1, -1, -1}, {1, -1, 1}, {-1, -1, 1}}};
    const int32_t uvc[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    int32_t span = MESH_TEX_SIZE * 256 * uv_tiles;
    for (int f = 0; f < 6; ++f) {
        int base = m->vcount;
        for (int k = 0; k < 4; ++k) {
            push_v(m, quad[f][k][0] * half, quad[f][k][1] * half,
                   quad[f][k][2] * half, n[f][0], n[f][1], n[f][2],
                   uvc[k][0] * span, uvc[k][1] * span);
        }
        push_t(m, base, base + 1, base + 2);
        push_t(m, base, base + 2, base + 3);
    }
    return 0;
}

int mesh_plane(ShowMesh* m, int seg, int32_t half, int uv_tiles) {
    if (!m || seg < 1) return -1;
    if ((seg + 1) * (seg + 1) > MESH_MAX_V) return -1;
    if (seg * seg * 2 > MESH_MAX_F) return -1;
    reset(m);
    for (int i = 0; i <= seg; ++i) {
        int32_t z = -half + (int32_t)(((int64_t)2 * half * i) / seg);
        for (int j = 0; j <= seg; ++j) {
            int32_t x = -half + (int32_t)(((int64_t)2 * half * j) / seg);
            push_v(m, x, 0, z, 0, 16384, 0, tex_u(j, seg, uv_tiles),
                   tex_u(i, seg, uv_tiles));
        }
    }
    for (int i = 0; i < seg; ++i) {
        for (int j = 0; j < seg; ++j) {
            int a = i * (seg + 1) + j;
            int b = a + 1;
            int c = a + (seg + 1);
            int d = c + 1;
            /* Split on the b-c diagonal. (a,d,c) would share only vertex a
             * with the first triangle and leave a wedge uncovered along b.
             * Both halves must wind the same way, or the second triangle of
             * every cell faces down while the first faces up -- harmless while
             * nothing culled, fatal the moment back faces were dropped. */
            push_t(m, a, c, b);
            push_t(m, b, c, d);
        }
    }
    return 0;
}
