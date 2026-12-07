// Clean-room soft-3D regression: flat, textured, mesh16/32, ray, bake.
#include "graphics/VxpSoft3D.h"
#include <cassert>
#include <cstdint>
#include <cstdio>

static int count_nonzero(const uint16_t* px, int n, uint16_t bg) {
    int c = 0;
    for (int i = 0; i < n; ++i) if (px[i] != bg) ++c;
    return c;
}

int main() {
    const int W = 64, H = 64;
    static uint16_t pixels[64 * 64], depth[64 * 64];
    VxpeSoft3DTarget tgt = {pixels, depth, W, H};
    VxpeSoft3DCamera cam;
    VxpeSoft3DMaterial mat;
    VxpeSoft3DLight light;
    vxpe_soft3d_camera_init(&cam, W, H);
    vxpe_soft3d_material_init(&mat, 0xF800); // red
    vxpe_soft3d_light_init(&light);

    // 1. flat quad (two tris) covers center
    vxpe_soft3d_clear(&tgt, 0x0000);
    VxpeSoft3DVec q[4] = {{-10, 10, 40}, {10, 10, 40}, {10, -10, 40}, {-10, -10, 40}};
    int n0 = vxpe_soft3d_triangle(&tgt, &cam, q[0], q[1], q[2], &mat, &light, 255);
    int n1 = vxpe_soft3d_triangle(&tgt, &cam, q[0], q[2], q[3], &mat, &light, 255);
    assert(n0 > 0 && n1 > 0);
    assert(count_nonzero(pixels, W * H, 0x0000) > 100);
    // depth nearer wins: far quad behind must not overwrite (depth smaller = nearer)
    uint16_t center_before = pixels[(H / 2) * W + (W / 2)];
    VxpeSoft3DVec far[3] = {{-10, 10, 80}, {10, 10, 80}, {0, -10, 80}};
    vxpe_soft3d_triangle(&tgt, &cam, far[0], far[1], far[2], &mat, nullptr, 255);
    assert(pixels[(H / 2) * W + (W / 2)] == center_before);

    // 2. textured perspective-correct: white 2x2 texture, check center lit
    static uint16_t texpx[4] = {0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF};
    static uint8_t texa[4] = {255, 255, 255, 255};
    VxpeSpriteA8 tex = {texpx, texa, 2, 2, 2, 2, 0};
    vxpe_soft3d_clear(&tgt, 0x0000);
    VxpeSoft3DVertex tv[3] = {{{-10, 10, 40}, 0, 0},
                              {{10, 10, 40}, 1 * 256, 0},
                              {{0, -10, 40}, 0, 1 * 256}};
    int nt = vxpe_soft3d_triangle_textured(&tgt, &cam, tv, &tex, &mat, nullptr, 255);
    assert(nt > 0);
    // UV correctness: 2x1 red|blue texture must show BOTH colors
    // (catches scaling bugs that collapse UVs to one texel).
    static uint16_t texpx2[2] = {0xF800, 0x001F};
    static uint8_t texa2[2] = {255, 255};
    VxpeSpriteA8 tex2 = {texpx2, texa2, 2, 1, 2, 2, 0};
    vxpe_soft3d_clear(&tgt, 0x0000);
    VxpeSoft3DVertex tv2[3] = {{{-10, 10, 40}, 0, 0},
                               {{10, 10, 40}, 1 * 256, 0},
                               {{0, -10, 40}, 0, 0}};
    assert(vxpe_soft3d_triangle_textured(&tgt, &cam, tv2, &tex2, &mat, nullptr, 255) > 0);
    {
        int reds = 0, blues = 0;
        for (int i = 0; i < W * H; ++i) {
            uint16_t shaded_r = (uint16_t)(((0xF800u >> 11) * 255 / 255) << 11);
            if (pixels[i] == shaded_r) ++reds;
            if (pixels[i] == 0x001F) ++blues;
        }
        assert(reds > 0 && blues > 0);
    }
    // transparent texel path: alpha 0 quad of texture must leave bg
    static uint8_t texa0[4] = {0, 0, 0, 0};
    VxpeSpriteA8 tex0 = {texpx, texa0, 2, 2, 2, 2, 0};
    vxpe_soft3d_clear(&tgt, 0x1234);
    int nt0 = vxpe_soft3d_triangle_textured(&tgt, &cam, tv, &tex0, &mat, nullptr, 255);
    assert(nt0 == 0);
    assert(count_nonzero(pixels, W * H, 0x1234) == 0);

    // 3. mesh16 + mesh32 (16/32-bit index switch)
    VxpeSoft3DVertex mv[4] = {{{-10, 10, 40}, 0, 0}, {{10, 10, 40}, 0, 0},
                              {{10, -10, 40}, 0, 0}, {{-10, -10, 40}, 0, 0}};
    static const uint16_t idx16[6] = {0, 1, 2, 0, 2, 3};
    VxpeSoft3DMesh16 m16 = {mv, idx16, nullptr, 4, 2};
    vxpe_soft3d_clear(&tgt, 0x0000);
    int m16n = vxpe_soft3d_mesh16(&tgt, &cam, &m16, nullptr, &mat, nullptr);
    assert(m16n > 0);
    static const uint32_t idx32[6] = {0, 1, 2, 0, 2, 3};
    VxpeSoft3DMesh32 m32 = {mv, idx32, nullptr, 4, 2};
    vxpe_soft3d_clear(&tgt, 0x0000);
    int m32n = vxpe_soft3d_mesh32(&tgt, &cam, &m32, nullptr, &mat, nullptr);
    assert(m32n == m16n);

    // 3b. Gouraud: per-vertex light must gradient where flat stays uniform.
    // A red albedo with illumination 0..255 yields one red level per illum step,
    // so "distinct colours" is a direct proxy for "illumination actually varied".
    {
        const VxpeSoft3DVec g0 = {-10, 10, 40}, g1 = {10, 10, 40}, g2 = {0, -10, 40};
        const uint8_t ramp[3] = {0, 128, 255};

        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_triangle_gouraud(&tgt, &cam, g0, g1, g2, &mat, ramp) > 0);
        int grad_colors = 0;
        {
            uint16_t seen[64];
            for (int i = 0; i < W * H; ++i) {
                if (pixels[i] == 0x0000) continue;
                int found = 0;
                for (int k = 0; k < grad_colors; ++k)
                    if (seen[k] == pixels[i]) { found = 1; break; }
                if (!found && grad_colors < 64) seen[grad_colors++] = pixels[i];
            }
        }
        // Flat reference on the same triangle, same albedo, one illumination.
        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_triangle(&tgt, &cam, g0, g1, g2, &mat, nullptr, 128) > 0);
        int flat_colors = 0;
        {
            uint16_t seen[64];
            for (int i = 0; i < W * H; ++i) {
                if (pixels[i] == 0x0000) continue;
                int found = 0;
                for (int k = 0; k < flat_colors; ++k)
                    if (seen[k] == pixels[i]) { found = 1; break; }
                if (!found && flat_colors < 64) seen[flat_colors++] = pixels[i];
            }
        }
        assert(grad_colors >= 8);
        assert(flat_colors == 1);

        // Interpolated value at the centroid must be the mean of the corners
        // (all three vertices share z, so the 1/z weights cancel). This is what
        // catches a missing or doubled scale factor in the illum channel.
        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_triangle_gouraud(&tgt, &cam, g0, g1, g2, &mat, ramp) > 0);
        {
            uint16_t c = pixels[27 * W + 32]; /* centroid of (16,16)(48,16)(32,48) */
            int red = (c >> 11) & 31;
            int illum = red * 255 / 31;
            assert(illum > 110 && illum < 145);
        }
    }

    // 3c. Mesh Gouraud: 16- and 32-bit index paths must be identical, and a
    // NULL vertex array must fall back to the flat path unchanged.
    {
        static const uint8_t vil[4] = {0, 60, 140, 255};
        vxpe_soft3d_clear(&tgt, 0x0000);
        int g16 = vxpe_soft3d_mesh16_gouraud(&tgt, &cam, &m16, nullptr, &mat,
                                             nullptr, vil);
        static uint16_t g16px[64 * 64];
        for (int i = 0; i < W * H; ++i) g16px[i] = pixels[i];
        assert(g16 > 0);

        vxpe_soft3d_clear(&tgt, 0x0000);
        int g32 = vxpe_soft3d_mesh32_gouraud(&tgt, &cam, &m32, nullptr, &mat,
                                             nullptr, vil);
        assert(g32 == g16);
        for (int i = 0; i < W * H; ++i) assert(pixels[i] == g16px[i]);

        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_mesh16(&tgt, &cam, &m16, nullptr, &mat, nullptr) == m16n);

        // NULL vertex illumination => flat behaviour, not a crash.
        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_mesh16_gouraud(&tgt, &cam, &m16, nullptr, &mat,
                                          nullptr, nullptr) == m16n);
        // Null guards.
        assert(vxpe_soft3d_triangle_gouraud(nullptr, &cam, {-10, 10, 40},
                                            {10, 10, 40}, {0, -10, 40}, &mat,
                                            vil) == 0);
        assert(vxpe_soft3d_triangle_textured_gouraud(&tgt, &cam, tv, &tex, &mat,
                                                     nullptr) == 0);
        assert(vxpe_soft3d_mesh16_gouraud(nullptr, &cam, &m16, nullptr, &mat,
                                          nullptr, vil) == 0);
    }

    // 4. ray/triangle: straight-on ray hits, parallel misses
    {
        int32_t o[3] = {0, 0, 0};
        int32_t d[3] = {0, 0, 16384};
        VxpeSoft3DVec a = {-10, -10, 40}, b = {10, -10, 40}, c = {0, 10, 40};
        int32_t tq = 0;
        assert(vxpe_soft3d_ray_triangle(o, d, a, b, c, &tq) == 1);
        assert(tq > 0);
        int32_t d2[3] = {16384, 0, 0};
        assert(vxpe_soft3d_ray_triangle(o, d2, a, b, c, nullptr) == 0);
    }

    // 5. bake: up normal + overhead light => full, shadow halves
    {
        VxpeSoft3DVec pos[1] = {{0, 0, 0}};
        VxpeSoft3DVec nrm[1] = {{0, 0, 16384}};
        uint8_t out[1] = {0};
        VxpeSoft3DLight bl;
        vxpe_soft3d_light_init(&bl); // ambient 70, diffuse 185, +Z
        vxpe_soft3d_bake_vertex_light(pos, nrm, nullptr, out, 1, &bl);
        assert(out[0] == 255);
        uint8_t sh[1] = {128};
        vxpe_soft3d_bake_vertex_light(pos, nrm, sh, out, 1, &bl);
        assert(out[0] < 255 && out[0] > 0);
    }

    // 6. Near/far clipping. A triangle with ONE vertex behind the near plane
    // used to be discarded whole; the visible remainder must now be drawn, and
    // nothing it writes may claim a depth outside the frustum.
    {
        const VxpeSoft3DVec na = {-10, 10, 40}, nb = {10, 10, 40}, ncx = {0, -10, 0};
        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_triangle(&tgt, &cam, na, nb, ncx, &mat, nullptr, 255) > 0);
        assert(count_nonzero(pixels, W * H, 0x0000) > 500);
        int leaked_near = 0;
        for (int i = 0; i < W * H; ++i)
            if (pixels[i] != 0x0000 && depth[i] < cam.near_z) ++leaked_near;
        assert(leaked_near == 0);

        // Far plane, same story: one vertex past far_z, near part still drawn.
        const VxpeSoft3DVec fa = {-10, 10, 100}, fb = {10, 10, 100}, fc = {0, -10, 70000};
        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_triangle(&tgt, &cam, fa, fb, fc, &mat, nullptr, 255) > 0);
        int leaked_far = 0;
        for (int i = 0; i < W * H; ++i)
            if (pixels[i] != 0x0000 && depth[i] > cam.far_z) ++leaked_far;
        assert(leaked_far == 0);

        // Entirely behind the camera: still nothing.
        const VxpeSoft3DVec ba = {-10, 10, 0}, bb = {10, 10, 0}, bc = {0, -10, 4};
        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_triangle(&tgt, &cam, ba, bb, bc, &mat, nullptr, 255) == 0);
        assert(count_nonzero(pixels, W * H, 0x0000) == 0);

        // Clipping must carry the texture across the cut. A clamped or dropped
        // UV would collapse the straddling triangle to one texel colour.
        static uint16_t cpx[2] = {0xF800, 0x001F};
        static uint8_t ca[2] = {255, 255};
        VxpeSpriteA8 ctex = {cpx, ca, 2, 1, 2, 2, 0};
        VxpeSoft3DVertex cv[3] = {{{-10, 10, 40}, 0, 0},
                                  {{10, 10, 40}, 2 * 256, 0},
                                  {{0, -10, 0}, 1 * 256, 0}};
        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_triangle_textured(&tgt, &cam, cv, &ctex, &mat,
                                             nullptr, 255) > 0);
        {
            int reds = 0, blues = 0;
            for (int i = 0; i < W * H; ++i) {
                if (pixels[i] == 0xF800) ++reds;
                if (pixels[i] == 0x001F) ++blues;
            }
            assert(reds > 0 && blues > 0);
        }
    }

    // 7. Back-face culling. q[0..2] winds with its normal towards the camera;
    // the reversed winding faces away and must be dropped only when asked.
    {
        vxpe_soft3d_clear(&tgt, 0x0000);
        int front_off = vxpe_soft3d_triangle(&tgt, &cam, q[0], q[1], q[2],
                                             &mat, nullptr, 255);

        VxpeSoft3DMaterial matc = mat;
        matc.cull_backface = 1;

        vxpe_soft3d_clear(&tgt, 0x0000);
        int front_on = vxpe_soft3d_triangle(&tgt, &cam, q[0], q[1], q[2],
                                            &matc, nullptr, 255);
        // Culling must be invisible to geometry that already faced the camera.
        assert(front_on == front_off);
        assert(front_off > 0);

        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_triangle(&tgt, &cam, q[0], q[2], q[1], &mat,
                                    nullptr, 255) > 0);

        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_triangle(&tgt, &cam, q[0], q[2], q[1], &matc,
                                    nullptr, 255) == 0);
        assert(count_nonzero(pixels, W * H, 0x0000) == 0);

        // Culling must survive a clip: the fan keeps the winding of the polygon,
        // so a straddling back face is still rejected.
        const VxpeSoft3DVec ca2 = {-10, 10, 40}, cb2 = {10, 10, 40}, cc2 = {0, -10, 0};
        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_triangle(&tgt, &cam, ca2, cc2, cb2, &matc,
                                    nullptr, 255) == 0);
    }

    // 8. Texture wrap. A 2-texel red|blue texture repeated four times across a
    // quad: clamping smears the last texel (blue dominates), wrapping keeps the
    // alternation so the two colours stay balanced.
    {
        static uint16_t wpx[2] = {0xF800, 0x001F};
        static uint8_t wa[2] = {255, 255};
        VxpeSpriteA8 wtex = {wpx, wa, 2, 1, 2, 2, 0};
        VxpeSoft3DVertex wv[3] = {{{-12, 10, 40}, 0, 0},
                                  {{12, 10, 40}, 4 * 2 * 256, 0},
                                  {{12, -10, 40}, 4 * 2 * 256, 0}};
        VxpeSoft3DVertex wv2[3] = {{{-12, 10, 40}, 0, 0},
                                   {{12, -10, 40}, 4 * 2 * 256, 0},
                                   {{-12, -10, 40}, 0, 0}};

        VxpeSoft3DMaterial matw = mat;
        matw.wrap_uv = 1;

        int clamp_red = 0, clamp_blue = 0;
        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_triangle_textured(&tgt, &cam, wv, &wtex, &mat,
                                             nullptr, 255) > 0);
        assert(vxpe_soft3d_triangle_textured(&tgt, &cam, wv2, &wtex, &mat,
                                             nullptr, 255) > 0);
        for (int i = 0; i < W * H; ++i) {
            if (pixels[i] == 0xF800) ++clamp_red;
            if (pixels[i] == 0x001F) ++clamp_blue;
        }
        assert(clamp_blue > clamp_red * 2); // clamped: last texel smears

        int wrap_red = 0, wrap_blue = 0;
        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_triangle_textured(&tgt, &cam, wv, &wtex, &matw,
                                             nullptr, 255) > 0);
        assert(vxpe_soft3d_triangle_textured(&tgt, &cam, wv2, &wtex, &matw,
                                             nullptr, 255) > 0);
        for (int i = 0; i < W * H; ++i) {
            if (pixels[i] == 0xF800) ++wrap_red;
            if (pixels[i] == 0x001F) ++wrap_blue;
        }
        assert(wrap_red >= 10 && wrap_blue >= 10);
        assert(wrap_red * 4 > wrap_blue * 3 && wrap_blue * 4 > wrap_red * 3);

        // Inside 0..width the two modes must agree byte for byte, so enabling
        // wrap cannot perturb a surface that was never tiled. Kept strictly
        // below width: u == width exactly is the boundary where clamp takes the
        // last texel and wrap takes texel 0 (the next tile's first), which is a
        // documented difference, not a regression.
        VxpeSoft3DVertex uv1[3] = {{{-12, 10, 40}, 0, 0},
                                   {{12, 10, 40}, 2 * 256 - 64, 0},
                                   {{0, -10, 40}, 0, 0}};
        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_triangle_textured(&tgt, &cam, uv1, &wtex, &mat,
                                             nullptr, 255) > 0);
        static uint16_t refpx[64 * 64];
        for (int i = 0; i < W * H; ++i) refpx[i] = pixels[i];
        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_triangle_textured(&tgt, &cam, uv1, &wtex, &matw,
                                             nullptr, 255) > 0);
        for (int i = 0; i < W * H; ++i) assert(pixels[i] == refpx[i]);
    }

    // 9. Billboard: a depth-tested, screen-axis-aligned quad in the world.
    {
        static uint16_t bpx[4] = {0x07E0, 0x07E0, 0x07E0, 0x07E0};
        static uint8_t ba[4] = {255, 255, 255, 255};
        VxpeSpriteA8 btex = {bpx, ba, 2, 2, 2, 2, 0};
        const VxpeSoft3DVec bc = {0, 0, 60};

        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_billboard(&tgt, &cam, bc, 10, 10, &btex, &mat, 255) > 0);
        assert(pixels[(H / 2) * W + (W / 2)] == 0x07E0);

        // Axis alignment: every covered row must span the same x range. A quad
        // built from a wrong basis tapers instead of forming a rectangle.
        {
            int first_lo = -1, first_hi = -1, rows = 0, ragged = 0;
            for (int y = 0; y < H; ++y) {
                int lo = -1, hi = -1;
                for (int x = 0; x < W; ++x) {
                    if (pixels[y * W + x] == 0x0000) continue;
                    if (lo < 0) lo = x;
                    hi = x;
                }
                if (lo < 0) continue;
                if (first_lo < 0) { first_lo = lo; first_hi = hi; }
                if (lo != first_lo || hi != first_hi) ++ragged;
                ++rows;
            }
            assert(rows >= 15);
            assert(ragged == 0);
        }

        VxpeSoft3DMaterial matb = mat;
        matb.albedo565 = 0x001F; // blue occluder

        // Nearer geometry hides it completely.
        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_triangle(&tgt, &cam, {-30, 30, 30}, {30, 30, 30},
                                    {30, -30, 30}, &matb, nullptr, 255) > 0);
        assert(vxpe_soft3d_triangle(&tgt, &cam, {-30, 30, 30}, {30, -30, 30},
                                    {-30, -30, 30}, &matb, nullptr, 255) > 0);
        assert(vxpe_soft3d_billboard(&tgt, &cam, bc, 10, 10, &btex, &mat, 255) == 0);
        assert(pixels[(H / 2) * W + (W / 2)] == 0x001F);

        // Farther geometry does not: the billboard wins the depth test.
        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_triangle(&tgt, &cam, {-300, 300, 200}, {300, 300, 200},
                                    {300, -300, 200}, &matb, nullptr, 255) > 0);
        assert(vxpe_soft3d_billboard(&tgt, &cam, bc, 10, 10, &btex, &mat, 255) > 0);
        assert(pixels[(H / 2) * W + (W / 2)] == 0x07E0);

        // Its winding faces the camera, so a culling material keeps it.
        VxpeSoft3DMaterial matbc = mat;
        matbc.cull_backface = 1;
        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_billboard(&tgt, &cam, bc, 10, 10, &btex, &matbc, 255) > 0);

        // Behind the camera: nothing, and no crash.
        const VxpeSoft3DVec behind = {0, 0, -50};
        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_billboard(&tgt, &cam, behind, 10, 10, &btex, &mat, 255) == 0);

        // Null and degenerate guards.
        assert(vxpe_soft3d_billboard(nullptr, &cam, bc, 10, 10, &btex, &mat, 255) == 0);
        assert(vxpe_soft3d_billboard(&tgt, &cam, bc, 0, 10, &btex, &mat, 255) == 0);
        assert(vxpe_soft3d_billboard(&tgt, &cam, bc, 10, 10, nullptr, &mat, 255) == 0);
    }

    // 10. Interpolated depth equals the barycentric definition.
    //     The fill loop advances depth with a quotient/remainder DDA instead of
    //     dividing per pixel. That shortcut is only correct while its remainder
    //     stays in [0, aa): drop the carry and the error grows with the span of
    //     the triangle. Comparing every interior pixel against a floating-point
    //     oracle, and demanding that the overwhelming majority match exactly,
    //     catches both slow drift and a systematic off-by-one.
    {
        VxpeSoft3DCamera c2;
        vxpe_soft3d_camera_init(&c2, W, H);
        const VxpeSoft3DVec tri[][3] = {
            {{-20, 18, 30}, {24, 12, 55}, {2, -22, 40}},
            {{-25, -20, 90}, {28, -16, 12}, {-4, 26, 70}},
            {{-14, 14, 26}, {18, 20, 140}, {22, -18, 48}},
            {{-30, 8, 200}, {30, 6, 12}, {0, -30, 60}},
        };
        long long inside = 0, exact = 0, max_err = 0;
        for (const auto& t3 : tri) {
            vxpe_soft3d_clear(&tgt, 0x0000);
            VxpeSoft3DMaterial m2 = mat;
            assert(vxpe_soft3d_triangle(&tgt, &c2, t3[0], t3[1], t3[2], &m2, nullptr,
                                        255) > 0);
            VxpeSoft3DPoint pt[3];
            for (int k = 0; k < 3; ++k)
                assert(vxpe_soft3d_project(&c2, t3[k], &pt[k]) != 0);

            const double ax = pt[0].x, ay = pt[0].y;
            const double bx = pt[1].x, by = pt[1].y;
            const double cx = pt[2].x, cy = pt[2].y;
            const double det = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy);
            assert(det != 0.0);
            for (int y = 0; y < H; ++y) {
                for (int x = 0; x < W; ++x) {
                    const double px = x, py = y;
                    const double l0 = ((by - cy) * (px - cx) + (cx - bx) * (py - cy)) / det;
                    const double l1 = ((cy - ay) * (px - cx) + (ax - cx) * (py - cy)) / det;
                    const double l2 = 1.0 - l0 - l1;
                    if (l0 <= 0.001 || l1 <= 0.001 || l2 <= 0.001) continue;
                    const long long got = depth[y * W + x];
                    if (got == 65535) continue; /* edge rounding, not covered */
                    const double expect = l0 * pt[0].z + l1 * pt[1].z + l2 * pt[2].z;
                    long long err = got - (long long)expect;
                    if (err < 0) err = -err;
                    ++inside;
                    if (err == 0) ++exact;
                    if (err > max_err) max_err = err;
                }
            }
        }
        assert(inside > 2000);
        assert(max_err <= 1);
        assert(exact * 10 >= inside * 9); /* 90%+ bit-exact, not merely close */
    }

    // 11. Shading identity: full illumination reproduces the albedo exactly and
    //     zero illumination goes black. The channel scale is div255, which is
    //     exact only because of its carry term -- drop that and 255 stops being
    //     a no-op.
    {
        VxpeSoft3DCamera c2;
        vxpe_soft3d_camera_init(&c2, W, H);
        const uint16_t albedo = 0xF81F; /* every channel non-zero */
        VxpeSoft3DMaterial m2;
        vxpe_soft3d_material_init(&m2, albedo);
        const VxpeSoft3DVec a = {-10, 10, 30}, b = {10, 10, 30}, c = {10, -10, 30};

        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_triangle(&tgt, &c2, a, b, c, &m2, nullptr, 255) > 0);
        for (int i = 0; i < W * H; ++i)
            if (depth[i] != 65535) assert(pixels[i] == albedo);

        vxpe_soft3d_clear(&tgt, 0x0000);
        assert(vxpe_soft3d_triangle(&tgt, &c2, a, b, c, &m2, nullptr, 0) > 0);
        for (int i = 0; i < W * H; ++i)
            if (depth[i] != 65535) assert(pixels[i] == 0x0000);
    }

    std::printf("soft3d regression OK\n");
    return 0;
}
