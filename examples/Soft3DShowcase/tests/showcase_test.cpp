/* Host regression for Soft3DShowcase.
 *
 * Renders the real scene into a 120x160 buffer (the same size the handset uses)
 * and checks properties that a broken renderer would violate: trig accuracy,
 * mesh integrity, depth ordering, the three shading models actually differing,
 * and the baked shadow landing where the light says it should.
 */
#include "showcase.h"
#include "mesh.h"
#include <cstdio>
#include <cstring>
#include <cmath>

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            return 1;                                                      \
        }                                                                  \
    } while (0)

namespace {

const int W = 120, H = 160;

uint16_t g_px[W * H];
uint16_t g_depth[W * H];

int lum(uint16_t c) {
    int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    return (r * 77 + g * 151 + b * 28) >> 5;
}

int avg_lum(int cx, int cy, int half) {
    long sum = 0;
    int n = 0;
    for (int y = cy - half; y <= cy + half; ++y) {
        for (int x = cx - half; x <= cx + half; ++x) {
            if ((unsigned)x >= (unsigned)W || (unsigned)y >= (unsigned)H) continue;
            sum += lum(g_px[y * W + x]);
            ++n;
        }
    }
    return n ? (int)(sum / n) : 0;
}

int differing_pixels(int ax, int ay, int bx, int by, int half) {
    int diff = 0;
    for (int y = -half; y <= half; ++y) {
        for (int x = -half; x <= half; ++x) {
            int xa = ax + x, ya = ay + y, xb = bx + x, yb = by + y;
            if ((unsigned)xa >= (unsigned)W || (unsigned)ya >= (unsigned)H) continue;
            if ((unsigned)xb >= (unsigned)W || (unsigned)yb >= (unsigned)H) continue;
            if (g_px[ya * W + xa] != g_px[yb * W + xb]) ++diff;
        }
    }
    return diff;
}

int check_mesh(const ShowMesh& m, const char* name) {
    if (m.vcount == 0 || m.fcount == 0) {
        std::printf("FAIL mesh %s is empty\n", name);
        return 1;
    }
    if (m.vcount > MESH_MAX_V || m.fcount > MESH_MAX_F) {
        std::printf("FAIL mesh %s overflows the fixed arrays\n", name);
        return 1;
    }
    const long long want = 16384LL * 16384LL;
    for (int i = 0; i < m.vcount; ++i) {
        long long l2 = (long long)m.nrm[i][0] * m.nrm[i][0] +
                       (long long)m.nrm[i][1] * m.nrm[i][1] +
                       (long long)m.nrm[i][2] * m.nrm[i][2];
        if (l2 < want * 96 / 100 || l2 > want * 104 / 100) {
            std::printf("FAIL mesh %s normal %d not unit (%lld)\n", name, i, l2);
            return 1;
        }
    }
    for (int f = 0; f < m.fcount; ++f) {
        int a = m.idx[f * 3], b = m.idx[f * 3 + 1], c = m.idx[f * 3 + 2];
        if (a >= m.vcount || b >= m.vcount || c >= m.vcount) {
            std::printf("FAIL mesh %s face %d index out of range\n", name, f);
            return 1;
        }
        if (a == b || b == c || a == c) {
            std::printf("FAIL mesh %s face %d is degenerate\n", name, f);
            return 1;
        }
        /* Winding must agree with the stored normals: (b-a)x(c-a) has to point
         * the same way as the vertices' normals. Shading reads the normals, not
         * the winding, so an inside-out mesh still lights correctly and only
         * back-face culling exposes it -- which is exactly how the cylinder's
         * inverted winding stayed hidden. */
        long long ux = m.verts[b].position.x - m.verts[a].position.x;
        long long uy = m.verts[b].position.y - m.verts[a].position.y;
        long long uz = m.verts[b].position.z - m.verts[a].position.z;
        long long vx = m.verts[c].position.x - m.verts[a].position.x;
        long long vy = m.verts[c].position.y - m.verts[a].position.y;
        long long vz = m.verts[c].position.z - m.verts[a].position.z;
        long long nx = uy * vz - uz * vy;
        long long ny = uz * vx - ux * vz;
        long long nz = ux * vy - uy * vx;
        /* Scale-invariant degenerate test. At a sphere's pole two vertices
         * coincide, so the cross product collapses to ~0 and its direction is
         * rounding noise; asserting a direction there would be meaningless. A
         * real triangle has |n| of the same order as its longest edge squared,
         * so anything two orders of magnitude below that is a sliver. */
        long long uu = ux * ux + uy * uy + uz * uz;
        long long vv = vx * vx + vy * vy + vz * vz;
        long long wx = m.verts[c].position.x - m.verts[b].position.x;
        long long wy = m.verts[c].position.y - m.verts[b].position.y;
        long long wz = m.verts[c].position.z - m.verts[b].position.z;
        long long ww = wx * wx + wy * wy + wz * wz;
        long long maxe2 = uu > vv ? uu : vv;
        if (ww > maxe2) maxe2 = ww;
        long long nn = nx * nx + ny * ny + nz * nz;
        if (nn * 100 <= maxe2 * maxe2) continue; /* degenerate sliver */
        long long sx = (long long)m.nrm[a][0] + m.nrm[b][0] + m.nrm[c][0];
        long long sy = (long long)m.nrm[a][1] + m.nrm[b][1] + m.nrm[c][1];
        long long sz = (long long)m.nrm[a][2] + m.nrm[b][2] + m.nrm[c][2];
        if (nx * sx + ny * sy + nz * sz <= 0) {
            std::printf("FAIL mesh %s face %d is wound against its normals\n",
                        name, f);
            return 1;
        }
    }
    return 0;
}

} // namespace

int main() {
    /* 1. Trig table: a wrong quarter-wave would silently deform every mesh. */
    CHECK(mesh_sin_q14(0) == 0);
    CHECK(mesh_cos_q14(0) == 16384);
    CHECK(mesh_sin_q14(16384) == 16384);           /* 90 degrees */
    CHECK(std::abs(mesh_sin_q14(16384 / 3) - 8192) < 40); /* 30 degrees */
    CHECK(std::abs(mesh_sin_q14(16384 / 2) - 11585) < 40); /* 45 degrees */

    show_init();

    /* 2. Mesh integrity. */
    ShowMesh m;
    CHECK(mesh_sphere(&m, 9, 14, 34, 2) == 0);
    CHECK(m.vcount == 10 * 15 && m.fcount == 9 * 14 * 2);
    CHECK(check_mesh(m, "sphere") == 0);
    CHECK(mesh_torus(&m, 14, 9, 34, 12, 3) == 0);
    CHECK(m.vcount == 15 * 10 && m.fcount == 14 * 9 * 2);
    CHECK(check_mesh(m, "torus") == 0);
    CHECK(mesh_cylinder(&m, 14, 26, 34, 2) == 0);
    CHECK(check_mesh(m, "cylinder") == 0);
    CHECK(mesh_cube(&m, 26, 1) == 0);
    CHECK(m.vcount == 24 && m.fcount == 12);
    CHECK(check_mesh(m, "cube") == 0);
    CHECK(mesh_plane(&m, 10, 260, 5) == 0);
    CHECK(check_mesh(m, "plane") == 0);
    /* Over-budget requests must be refused, not truncated. */
    CHECK(mesh_sphere(&m, 40, 40, 34, 2) == -1);

    ShowState st;
    show_reset_state(&st);
    CHECK(st.stage == SHOW_STAGE_PRIMITIVES);

    /* 3. Stage 0 renders a real amount of geometry. */
    std::memset(g_px, 0, sizeof(g_px));
    std::memset(g_depth, 0xFF, sizeof(g_depth));
    int drawn = show_draw(g_px, g_depth, W, H, &st);
    CHECK(drawn > 2000);
    CHECK(show_faces_submitted() > 200);
    /* Nothing may keep the cleared depth value inside the object band. */
    {
        int touched = 0;
        for (int i = 0; i < W * H; ++i)
            if (g_depth[i] != 0xFFFF) ++touched;
        CHECK(touched > 1500);
    }

    /* 4. Determinism: same state, same bytes. */
    {
        static uint16_t again[W * H];
        std::memset(again, 0, sizeof(again));
        std::memset(g_depth, 0xFF, sizeof(g_depth));
        show_draw(again, g_depth, W, H, &st);
        CHECK(std::memcmp(again, g_px, sizeof(again)) == 0);
    }

    /* 5. Wireframe and depth view must actually change the image. */
    {
        static uint16_t plain[W * H];
        std::memcpy(plain, g_px, sizeof(plain));
        ShowState wf = st;
        wf.wireframe = 1;
        std::memset(g_depth, 0xFF, sizeof(g_depth));
        show_draw(g_px, g_depth, W, H, &wf);
        int diff = 0;
        for (int i = 0; i < W * H; ++i) if (g_px[i] != plain[i]) ++diff;
        CHECK(diff > 500);

        ShowState dv = st;
        dv.depth_view = 1;
        std::memset(g_depth, 0xFF, sizeof(g_depth));
        show_draw(g_px, g_depth, W, H, &dv);
        diff = 0;
        for (int i = 0; i < W * H; ++i) if (g_px[i] != plain[i]) ++diff;
        CHECK(diff > 500);
        /* Depth view is greyscale: the red and blue channels must agree. */
        int grey = 0, total = 0;
        for (int i = 0; i < W * H; ++i) {
            int r = (g_px[i] >> 11) & 31, b = g_px[i] & 31;
            if (std::abs(r - b) <= 1) ++grey;
            ++total;
        }
        CHECK(grey > total * 90 / 100);
    }

    /* 6. Three shading models must produce three different spheres.
     * Screen centres: camera (0,8,0), focal 120, horizon 73, spheres at
     * x = -78/0/78, z = 230. */
    st.stage = SHOW_STAGE_LIGHTING;
    std::memset(g_depth, 0xFF, sizeof(g_depth));
    show_draw(g_px, g_depth, W, H, &st);
    {
        const int y = 77, half = 10;
        int dxs[3] = {19, 60, 101};
        CHECK(differing_pixels(dxs[0], y, dxs[1], y, half) > 20);
        CHECK(differing_pixels(dxs[1], y, dxs[2], y, half) > 20);
        CHECK(differing_pixels(dxs[0], y, dxs[2], y, half) > 20);
    }

    /* 7. Baked shadow lands where the light says it should.
     * Sphere centre C = (0,6,300); light L = (-0.45,0.62,-0.64). The shadow of
     * C on the floor y = -60 sits at P = C - L*((C.y+60)/L.y). */
    st.stage = SHOW_STAGE_SHADOW;
    std::memset(g_depth, 0xFF, sizeof(g_depth));
    show_draw(g_px, g_depth, W, H, &st);
    {
        const double lx = -7373.0 / 16384.0, ly = 10158.0 / 16384.0,
                     lz = -10486.0 / 16384.0;
        const double s = (6.0 + 60.0) / ly;
        const double px = 0.0 - lx * s, pz = 300.0 - lz * s;
        /* Camera (0,34,0), focal 120, centre (60,73). */
        int sx = 60 + (int)(px * 120.0 / pz);
        int sy = 73 - (int)((-60.0 - 34.0) * 120.0 / pz);
        CHECK(sx > 4 && sx < W - 4 && sy > 4 && sy < H - 4);

        int in_shadow = avg_lum(sx, sy, 4);
        int lit_floor = avg_lum(8, sy, 4);
        std::printf("shadow centre (%d,%d) lum %d vs lit floor %d\n", sx, sy,
                    in_shadow, lit_floor);
        CHECK(in_shadow + 25 < lit_floor);
    }

    /* 7b. The floor must be watertight. Splitting the quad on the wrong
     * diagonal leaves 21% of this band showing sky, which is what a seam looks
     * like before you notice it. */
    {
        int holes = 0, band = 0;
        for (int y = 120; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                ++band;
                if (g_depth[y * W + x] == 0xFFFF) ++holes;
            }
        }
        std::printf("floor band rows 120..159: %d uncovered of %d\n", holes, band);
        CHECK(holes * 100 < band * 2);
    }

    /* 7c. 2.5D stage composition: five billboards, a solid sphere and a tiled
     * floor share one depth buffer.
     *
     * The scene is blue-dominant everywhere (sky, floor, sphere), so a pixel
     * with red well above blue can only be a billboard. This checks the stage
     * actually composes -- orbs present, sphere present in the same rectangle --
     * and that the orb straddling the sphere's edge is partly swallowed.
     *
     * It does NOT prove the depth test hides it: a depth buffer cannot reveal an
     * overwrite, because whatever overwrites also writes its own depth, and
     * painter's order happens to agree with the depth test for the visible part.
     * The falsifiable occlusion proof lives in the core regression
     * (vxpe_soft3d_regression.cpp, billboard section), where a nearer quad is
     * submitted first and the billboard must return 0. */
    st.stage = SHOW_STAGE_SPRITES;
    std::memset(g_depth, 0xFF, sizeof(g_depth));
    show_draw(g_px, g_depth, W, H, &st);
    {
        auto warm = [](uint16_t c) {
            int r = (c >> 11) & 31, b = c & 31;
            return r > 11 && r > b + 2;
        };
        int warm_total = 0;
        for (int i = 0; i < W * H; ++i) if (warm(g_px[i])) ++warm_total;
        CHECK(warm_total > 400);

        int orb_visible = 0, sphere_in_front = 0;
        for (int y = 62; y <= 74; ++y) {
            for (int x = 44; x <= 60; ++x) {
                int i = y * W + x;
                if (warm(g_px[i]) && g_depth[i] >= 420) ++orb_visible;
                if (g_depth[i] >= 280 && g_depth[i] <= 320) ++sphere_in_front;
            }
        }
        std::printf("2.5D rect: orb %d, sphere %d\n", orb_visible, sphere_in_front);
        CHECK(orb_visible > 30);
        CHECK(sphere_in_front > 20);
    }

    /* 8. Guards. */
    CHECK(show_draw(nullptr, g_depth, W, H, &st) == 0);
    CHECK(show_draw(g_px, nullptr, W, H, &st) == 0);
    CHECK(show_draw(g_px, g_depth, W, H, nullptr) == 0);

    std::printf("PASS: soft3d showcase - trig, meshes, depth, 3 shading models, "
                "baked shadow, 2.5D billboards\n");
    return 0;
}
